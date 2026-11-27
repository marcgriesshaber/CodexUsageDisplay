from __future__ import annotations

import asyncio
import hashlib
import hmac
import struct
import sys
import unittest
from pathlib import Path
from urllib.error import URLError
from urllib.request import ProxyHandler

BLE_ROOT = Path(__file__).resolve().parents[1]
if str(BLE_ROOT) not in sys.path:
    sys.path.insert(0, str(BLE_ROOT))

from bridge import (  # noqa: E402
    ACK_CHARACTERISTIC_UUID,
    RX_CHARACTERISTIC_UUID,
    AckMailbox,
    BleBridge,
    DeviceAuthenticationError,
    DeviceSnapshot,
    att_payload_for,
    load_pairing_token,
    validate_loopback_base_url,
)


TOKEN = "abcdefghijklmnopqrstuvwxyz_ABCDE-12345"


def device_hello(challenge: bytes, token: str = TOKEN) -> bytes:
    proof = hmac.new(
        token.encode("ascii"),
        b"codex-meter-ble-device-v1\n" + challenge,
        hashlib.sha256,
    ).digest()
    return b"CH\x01\x00" + challenge + proof


class FakeClient:
    def __init__(self, *, acknowledge: bool = True, hello: bytes | None = None) -> None:
        self.mtu_size = 23
        self.is_connected = True
        self.acknowledge = acknowledge
        self.hello = hello or device_hello(bytes(range(16)))
        self.notification = None
        self.reads = 0
        self.writes: list[bytes] = []

    async def start_notify(self, uuid: str, callback) -> None:
        assert uuid == ACK_CHARACTERISTIC_UUID
        self.notification = callback

    async def read_gatt_char(self, uuid: str) -> bytes:
        assert uuid == ACK_CHARACTERISTIC_UUID
        self.reads += 1
        return self.hello

    async def write_gatt_char(self, uuid: str, value: bytes, *, response: bool) -> None:
        assert uuid == RX_CHARACTERISTIC_UUID
        assert response is True
        self.writes.append(bytes(value))
        flags = value[3]
        if self.acknowledge and flags & 0x02:
            sequence = struct.unpack_from("<I", value, 4)[0]
            ack = b"AK\x01\x00" + struct.pack("<I", sequence)
            self.notification(None, bytearray(ack))


class ReconnectClient:
    def __init__(self) -> None:
        self.is_connected = False

    async def connect(self) -> None:
        self.is_connected = True

    async def disconnect(self) -> None:
        self.is_connected = False


def make_bridge(**overrides) -> BleBridge:
    options = {
        "base_url": "http://127.0.0.1:8787",
        "scanner_find": None,
        "client_factory": None,
        "emit": lambda _state, _fields: None,
        "ack_timeout": 0.01,
        "retry_delay": 0.001,
        "initial_sequence": 10,
    }
    options.update(overrides)
    return BleBridge(**options)


class BridgeTests(unittest.IsolatedAsyncioTestCase):
    def test_loopback_reader_explicitly_disables_environment_proxies(self) -> None:
        import bridge

        proxy_handlers = [
            handler
            for handler in bridge._DIRECT_LOOPBACK_OPENER.handlers
            if isinstance(handler, ProxyHandler)
        ]
        # Passing an explicit empty ProxyHandler suppresses urllib's default
        # environment-backed ProxyHandler; build_opener omits the empty one.
        self.assertEqual(proxy_handlers, [])

    async def test_rejects_a_non_ascii_local_pairing_token(self) -> None:
        import bridge

        original_reader = bridge._read_loopback
        bridge._read_loopback = lambda _url: b'{"pairingToken":"not-ascii-\\u2603"}'
        try:
            with self.assertRaisesRegex(RuntimeError, "identity response is invalid"):
                await load_pairing_token("http://127.0.0.1:8787")
        finally:
            bridge._read_loopback = original_reader

    async def test_sends_authenticated_frames_at_safe_mtu_and_waits_for_ack(self) -> None:
        client = FakeClient()
        mailbox = AckMailbox()
        await client.start_notify(ACK_CHARACTERISTIC_UUID, mailbox.notification)
        bridge = make_bridge()
        snapshot = DeviceSnapshot(
            body=(b'{"v":1,"capturedAt":123,"padding":"' + b"x" * 300 + b'"}\n'),
            captured_at=123,
        )

        sequence = await bridge.send_snapshot(client, mailbox, snapshot, TOKEN)

        self.assertEqual(sequence, 10)
        self.assertEqual(client.reads, 1)
        self.assertGreater(len(client.writes), 1)
        self.assertTrue(all(len(frame) <= 20 for frame in client.writes))
        self.assertEqual(client.writes[0][3], 0x01)
        self.assertEqual(client.writes[-1][3], 0x02)

    async def test_authenticates_device_before_writing_quota_json(self) -> None:
        bad_hello = device_hello(bytes(range(16)), "different-token")
        client = FakeClient(hello=bad_hello)
        mailbox = AckMailbox()
        await client.start_notify(ACK_CHARACTERISTIC_UUID, mailbox.notification)

        with self.assertRaises(DeviceAuthenticationError):
            await make_bridge().send_snapshot(
                client,
                mailbox,
                DeviceSnapshot(b'{"v":1,"capturedAt":1}\n', 1),
                TOKEN,
            )
        self.assertEqual(client.writes, [])

    async def test_ack_timeout_retries_only_a_finite_number_of_times(self) -> None:
        client = FakeClient(acknowledge=False)
        mailbox = AckMailbox()
        await client.start_notify(ACK_CHARACTERISTIC_UUID, mailbox.notification)
        bridge = make_bridge(send_attempts=2, ack_timeout=0.001)

        with self.assertRaisesRegex(RuntimeError, "timed out"):
            await bridge.send_snapshot(
                client,
                mailbox,
                DeviceSnapshot(b'{"v":1,"capturedAt":1}\n', 1),
                TOKEN,
            )
        self.assertEqual(client.reads, 2)

    def test_uses_negotiated_mtu_with_a_safe_default(self) -> None:
        self.assertEqual(att_payload_for(object()), 20)
        self.assertEqual(att_payload_for(type("Client", (), {"mtu_size": 23})()), 20)
        self.assertEqual(att_payload_for(type("Client", (), {"mtu_size": 247})()), 244)
        self.assertEqual(att_payload_for(type("Client", (), {"mtu_size": 1000})()), 512)

    def test_accepts_only_loopback_bridge_origins(self) -> None:
        self.assertEqual(
            validate_loopback_base_url("http://127.0.0.1:8787/"),
            "http://127.0.0.1:8787",
        )
        with self.assertRaises(ValueError):
            validate_loopback_base_url("http://192.168.1.20:8787")
        with self.assertRaises(ValueError):
            validate_loopback_base_url("https://127.0.0.1:8787")
        with self.assertRaises(ValueError):
            validate_loopback_base_url("http://localhost:8787")

    def test_snapshot_generation_tracks_status_without_chasing_countdowns(self) -> None:
        live = DeviceSnapshot(b'{"nextPollIn":300}', 123, "ok", 456)
        same_generation = DeviceSnapshot(b'{"nextPollIn":298}', 123, "ok", 456)
        stale = DeviceSnapshot(b'{"nextPollIn":600}', 123, "stale", 756)

        self.assertEqual(live.generation, same_generation.generation)
        self.assertNotEqual(live.generation, stale.generation)

    async def test_reconnect_backoff_is_not_reset_by_unauthenticated_connections(
        self,
    ) -> None:
        async def scanner_find(_filter, *, timeout):
            self.assertGreater(timeout, 0)
            return object()

        bridge = make_bridge(
            scanner_find=scanner_find,
            client_factory=lambda _device: ReconnectClient(),
        )
        delays: list[float] = []

        async def reject_session(_client, _device, on_synced=None):
            self.assertIsNotNone(on_synced)
            raise DeviceAuthenticationError("bad proof")

        async def record_wait(delay: float) -> None:
            delays.append(delay)
            if len(delays) == 3:
                bridge.stop()

        bridge.connected_session = reject_session
        bridge._wait = record_wait
        await bridge.run()

        self.assertEqual(delays, [1.0, 2.0, 4.0])

    async def test_repeated_local_host_failures_end_the_ble_session(self) -> None:
        calls = 0

        async def unavailable(_base_url):
            nonlocal calls
            calls += 1
            raise URLError("offline")

        bridge = make_bridge(
            token_loader=lambda _base_url: asyncio.sleep(0, result=TOKEN),
            snapshot_loader=unavailable,
            host_failure_limit=3,
        )
        client = FakeClient()
        bridge._wait = lambda _delay: asyncio.sleep(0)

        with self.assertRaisesRegex(RuntimeError, "stayed unavailable"):
            await bridge.connected_session(client, object())
        self.assertEqual(calls, 3)

    async def test_a_local_response_resets_the_host_failure_counter(self) -> None:
        outcomes = [URLError("one"), None, URLError("two"), URLError("three"), URLError("four")]
        calls = 0

        async def intermittent(_base_url):
            nonlocal calls
            outcome = outcomes[calls]
            calls += 1
            if isinstance(outcome, Exception):
                raise outcome
            return outcome

        bridge = make_bridge(
            token_loader=lambda _base_url: asyncio.sleep(0, result=TOKEN),
            snapshot_loader=intermittent,
            host_failure_limit=3,
        )
        client = FakeClient()
        bridge._wait = lambda _delay: asyncio.sleep(0)

        with self.assertRaisesRegex(RuntimeError, "stayed unavailable"):
            await bridge.connected_session(client, object())
        self.assertEqual(calls, 5)

    async def test_a_synced_session_resets_reconnect_backoff(self) -> None:
        async def scanner_find(_filter, *, timeout):
            self.assertGreater(timeout, 0)
            return object()

        bridge = make_bridge(
            scanner_find=scanner_find,
            client_factory=lambda _device: ReconnectClient(),
        )
        delays: list[float] = []
        sessions = 0

        async def session(_client, _device, on_synced=None):
            nonlocal sessions
            sessions += 1
            if sessions < 3:
                raise DeviceAuthenticationError("bad proof")
            self.assertIsNotNone(on_synced)
            on_synced()

        async def record_wait(delay: float) -> None:
            delays.append(delay)
            if len(delays) == 3:
                bridge.stop()

        bridge.connected_session = session
        bridge._wait = record_wait
        await bridge.run()

        self.assertEqual(delays, [1.0, 2.0, 1.0])


if __name__ == "__main__":
    unittest.main()
