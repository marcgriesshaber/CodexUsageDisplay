#!/usr/bin/env python3
"""Push the local Codex Meter cache to an authenticated ESP32 BLE service."""

from __future__ import annotations

import argparse
import asyncio
import json
import secrets
import sys
import time
from dataclasses import dataclass
from typing import Any, Awaitable, Callable
from urllib.error import HTTPError, URLError
from urllib.parse import urlparse
from urllib.request import ProxyHandler, Request, build_opener

from protocol import (
    ACK_STATUS,
    DEFAULT_ATT_PAYLOAD,
    MAX_STREAM_SIZE,
    MAX_JSON_SIZE,
    ProtocolError,
    build_stream,
    chunk_stream,
    parse_ack,
    verify_device_hello,
)

SERVICE_UUID = "7c2fcb91-2b88-4d46-8c7a-94f91628d101"
RX_CHARACTERISTIC_UUID = "7c2fcb91-2b88-4d46-8c7a-94f91628d102"
ACK_CHARACTERISTIC_UUID = "7c2fcb91-2b88-4d46-8c7a-94f91628d103"

# The host identity response contains the BLE pairing token. Never allow the
# loopback-only helper to inherit HTTP(S)_PROXY from the Windows environment.
_DIRECT_LOOPBACK_OPENER = build_opener(ProxyHandler({}))


class BridgeError(RuntimeError):
    pass


class DeviceAuthenticationError(BridgeError):
    pass


@dataclass(frozen=True)
class DeviceSnapshot:
    body: bytes
    captured_at: int
    status: str = "ok"
    next_poll_at: int | None = None

    @property
    def generation(self) -> tuple[int, str, int | None]:
        """Stable push key; excludes countdown fields that change every read."""

        return (self.captured_at, self.status, self.next_poll_at)


def validate_loopback_base_url(value: str) -> str:
    parsed = urlparse(value)
    if (
        parsed.scheme != "http"
        or parsed.username is not None
        or parsed.password is not None
        or parsed.hostname not in {"127.0.0.1", "::1"}
        or parsed.path not in {"", "/"}
        or parsed.params
        or parsed.query
        or parsed.fragment
    ):
        raise ValueError("base URL must be an HTTP loopback origin")
    return value.rstrip("/")


def _read_loopback(url: str, timeout: float = 5.0) -> bytes:
    request = Request(url, headers={"Accept": "application/json"}, method="GET")
    with _DIRECT_LOOPBACK_OPENER.open(request, timeout=timeout) as response:
        return response.read(MAX_STREAM_SIZE + 1)


async def load_pairing_token(base_url: str) -> str:
    body = await asyncio.to_thread(_read_loopback, f"{base_url}/api/host")
    try:
        payload = json.loads(body.decode("utf-8"))
        token = payload["pairingToken"]
        token.encode("ascii")
    except (
        UnicodeDecodeError,
        UnicodeEncodeError,
        json.JSONDecodeError,
        KeyError,
        AttributeError,
    ) as error:
        raise BridgeError("local host identity response is invalid") from error
    if not isinstance(token, str) or not token:
        raise BridgeError("local pairing token is invalid")
    return token


async def load_device_snapshot(base_url: str) -> DeviceSnapshot | None:
    try:
        body = await asyncio.to_thread(_read_loopback, f"{base_url}/api/device")
    except HTTPError as error:
        if error.code == 503:
            return None
        raise
    if len(body) > MAX_JSON_SIZE:
        raise BridgeError("local device JSON exceeds the BLE protocol limit")
    try:
        payload = json.loads(body.decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError) as error:
        raise BridgeError("local device response is not valid UTF-8 JSON") from error
    captured_at = payload.get("capturedAt") if isinstance(payload, dict) else None
    if isinstance(captured_at, bool) or not isinstance(captured_at, int):
        return None
    status = payload.get("status")
    next_poll_at = payload.get("nextPollAt")
    if not isinstance(status, str) or not status:
        raise BridgeError("local device response has an invalid status")
    if isinstance(next_poll_at, bool) or (
        next_poll_at is not None and not isinstance(next_poll_at, int)
    ):
        raise BridgeError("local device response has an invalid next poll time")
    return DeviceSnapshot(
        body=body,
        captured_at=captured_at,
        status=status,
        next_poll_at=next_poll_at,
    )


def advertised_service_matches(_device: Any, advertisement: Any) -> bool:
    values = getattr(advertisement, "service_uuids", None) or []
    return any(str(value).lower() == SERVICE_UUID for value in values)


def att_payload_for(client: Any) -> int:
    """Use negotiated MTU when exposed; otherwise remain safe for MTU 23."""

    try:
        mtu = int(client.mtu_size)
    except Exception:
        return DEFAULT_ATT_PAYLOAD
    if mtu < 23:
        return DEFAULT_ATT_PAYLOAD
    return min(512, mtu - 3)


class AckMailbox:
    def __init__(self) -> None:
        self._sequence: int | None = None
        self._status: int | None = None
        self._event = asyncio.Event()

    def prepare(self, sequence: int) -> None:
        self._sequence = sequence
        self._status = None
        self._event.clear()

    def notification(self, _sender: Any, value: bytearray) -> None:
        parsed = parse_ack(bytes(value))
        if parsed is None:
            return
        status, sequence = parsed
        if sequence != self._sequence:
            return
        self._status = status
        self._event.set()

    async def wait(self, timeout: float) -> int:
        await asyncio.wait_for(self._event.wait(), timeout=timeout)
        if self._status is None:
            raise BridgeError("ACK arrived without a status")
        return self._status


StatusEmitter = Callable[[str, dict[str, Any]], None]
AsyncTokenLoader = Callable[[str], Awaitable[str]]
AsyncSnapshotLoader = Callable[[str], Awaitable[DeviceSnapshot | None]]
SyncCallback = Callable[[], None]


class BleBridge:
    def __init__(
        self,
        *,
        base_url: str,
        scanner_find: Callable[..., Awaitable[Any]],
        client_factory: Callable[[Any], Any],
        emit: StatusEmitter,
        token_loader: AsyncTokenLoader = load_pairing_token,
        snapshot_loader: AsyncSnapshotLoader = load_device_snapshot,
        poll_seconds: float = 2.0,
        scan_timeout: float = 8.0,
        ack_timeout: float = 3.0,
        send_attempts: int = 3,
        retry_delay: float = 0.35,
        host_failure_limit: int = 3,
        initial_sequence: int | None = None,
    ) -> None:
        self.base_url = validate_loopback_base_url(base_url)
        self.scanner_find = scanner_find
        self.client_factory = client_factory
        self.emit = emit
        self.token_loader = token_loader
        self.snapshot_loader = snapshot_loader
        self.poll_seconds = poll_seconds
        self.scan_timeout = scan_timeout
        self.ack_timeout = ack_timeout
        self.send_attempts = send_attempts
        self.retry_delay = retry_delay
        if not 1 <= host_failure_limit <= 10:
            raise ValueError("host failure limit must be between 1 and 10")
        self.host_failure_limit = host_failure_limit
        self._sequence = (
            secrets.randbits(32) if initial_sequence is None else initial_sequence
        ) & 0xFFFFFFFF
        self._stop = asyncio.Event()

    def stop(self) -> None:
        self._stop.set()

    def _next_sequence(self) -> int:
        value = self._sequence
        self._sequence = (self._sequence + 1) & 0xFFFFFFFF
        return value

    async def _wait(self, seconds: float) -> None:
        try:
            await asyncio.wait_for(self._stop.wait(), timeout=seconds)
        except asyncio.TimeoutError:
            pass

    async def send_snapshot(
        self,
        client: Any,
        mailbox: AckMailbox,
        snapshot: DeviceSnapshot,
        pairing_token: str,
    ) -> int:
        last_status: int | None = None
        for attempt in range(1, self.send_attempts + 1):
            sequence = self._next_sequence()
            hello = bytes(await client.read_gatt_char(ACK_CHARACTERISTIC_UUID))
            challenge = verify_device_hello(hello, pairing_token)
            if challenge is None:
                raise DeviceAuthenticationError(
                    "device hello proof does not match the host pairing token",
                )

            stream = build_stream(
                snapshot.body,
                pairing_token,
                challenge,
                sequence,
            )
            frames = chunk_stream(
                stream,
                sequence,
                att_payload=att_payload_for(client),
            )
            mailbox.prepare(sequence)
            self.emit(
                "sending",
                {
                    "sequence": sequence,
                    "attempt": attempt,
                    "chunks": len(frames),
                    "bytes": len(stream),
                },
            )
            for frame in frames:
                await client.write_gatt_char(
                    RX_CHARACTERISTIC_UUID,
                    frame,
                    response=True,
                )
            try:
                last_status = await mailbox.wait(self.ack_timeout)
            except asyncio.TimeoutError:
                last_status = None

            if last_status == 0:
                return sequence
            if attempt < self.send_attempts:
                await self._wait(self.retry_delay)

        if last_status is None:
            raise BridgeError("device ACK timed out after finite retries")
        name = ACK_STATUS.get(last_status, f"unknown_{last_status}")
        raise BridgeError(f"device rejected the snapshot: {name}")

    async def connected_session(
        self,
        client: Any,
        device: Any,
        on_synced: SyncCallback | None = None,
    ) -> None:
        token = await self.token_loader(self.base_url)
        mailbox = AckMailbox()
        await client.start_notify(ACK_CHARACTERISTIC_UUID, mailbox.notification)
        self.emit(
            "connected",
            {"device": str(getattr(device, "address", "unknown"))},
        )

        sent_generation: tuple[int, str, int | None] | None = None
        consecutive_host_failures = 0
        while bool(getattr(client, "is_connected", False)) and not self._stop.is_set():
            try:
                snapshot = await self.snapshot_loader(self.base_url)
            except (BridgeError, HTTPError, URLError, OSError) as error:
                consecutive_host_failures += 1
                self.emit(
                    "host_unavailable",
                    {
                        "error": str(error),
                        "consecutiveFailures": consecutive_host_failures,
                    },
                )
                if consecutive_host_failures >= self.host_failure_limit:
                    raise BridgeError(
                        "local host cache stayed unavailable; reconnecting BLE",
                    ) from error
                await self._wait(self.poll_seconds)
                continue

            consecutive_host_failures = 0
            if snapshot is not None and snapshot.generation != sent_generation:
                sequence = await self.send_snapshot(client, mailbox, snapshot, token)
                sent_generation = snapshot.generation
                self.emit(
                    "synced",
                    {
                        "sequence": sequence,
                        "capturedAt": snapshot.captured_at,
                    },
                )
                if on_synced is not None:
                    on_synced()
            await self._wait(self.poll_seconds)

    async def run(self) -> None:
        backoff = 1.0
        while not self._stop.is_set():
            self.emit("scanning", {})
            try:
                device = await self.scanner_find(
                    advertised_service_matches,
                    timeout=self.scan_timeout,
                )
            except Exception as error:
                # Bleak uses backend-specific exception classes; status output is
                # deliberately sanitized to the exception message only.
                self.emit("error", {"error": str(error)})
                await self._wait(backoff)
                backoff = min(backoff * 2, 30.0)
                continue
            if device is None:
                self.emit("not_found", {})
                await self._wait(backoff)
                backoff = min(backoff * 2, 30.0)
                continue

            client = None
            session_synced = False

            def mark_session_synced() -> None:
                nonlocal session_synced
                session_synced = True

            try:
                client = self.client_factory(device)
                self.emit(
                    "connecting",
                    {"device": str(getattr(device, "address", "unknown"))},
                )
                await client.connect()
                if not bool(getattr(client, "is_connected", False)):
                    raise BridgeError("BLE client did not enter the connected state")
                await self.connected_session(
                    client,
                    device,
                    on_synced=mark_session_synced,
                )
            except Exception as error:
                self.emit("error", {"error": str(error)})
            finally:
                if client is not None:
                    try:
                        await client.disconnect()
                    except Exception:
                        pass
            if session_synced:
                backoff = 1.0
            if not self._stop.is_set():
                await self._wait(backoff)
                backoff = min(backoff * 2, 30.0)


def emit_status(state: str, fields: dict[str, Any]) -> None:
    payload = {
        "type": "status",
        "state": state,
        "at": int(time.time()),
        **fields,
    }
    sys.stdout.write(json.dumps(payload, separators=(",", ":")) + "\n")
    sys.stdout.flush()


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser()
    parser.add_argument("--base-url", default="http://127.0.0.1:8787")
    parser.add_argument("--poll-seconds", type=float, default=2.0)
    parser.add_argument("--scan-timeout", type=float, default=8.0)
    parser.add_argument("--ack-timeout", type=float, default=3.0)
    parser.add_argument("--send-attempts", type=int, default=3)
    return parser.parse_args()


async def async_main(args: argparse.Namespace) -> int:
    try:
        from bleak import BleakClient, BleakScanner
    except ImportError:
        emit_status("unavailable", {"error": "Python package 'bleak' is not installed"})
        return 3

    if sys.platform != "win32":
        emit_status("unavailable", {"error": "BLE bridge requires native Windows Python"})
        return 3
    if args.poll_seconds <= 0 or args.scan_timeout <= 0 or args.ack_timeout <= 0:
        raise ValueError("BLE timing options must be positive")
    if not 1 <= args.send_attempts <= 5:
        raise ValueError("send attempts must be between 1 and 5")

    async def scanner_find(filter_function: Callable[..., bool], *, timeout: float) -> Any:
        return await BleakScanner.find_device_by_filter(
            filter_function,
            timeout=timeout,
        )

    def client_factory(device: Any) -> Any:
        return BleakClient(
            device,
            winrt={"use_cached_services": False},
        )

    bridge = BleBridge(
        base_url=args.base_url,
        scanner_find=scanner_find,
        client_factory=client_factory,
        emit=emit_status,
        poll_seconds=args.poll_seconds,
        scan_timeout=args.scan_timeout,
        ack_timeout=args.ack_timeout,
        send_attempts=args.send_attempts,
    )
    try:
        await bridge.run()
    except asyncio.CancelledError:
        bridge.stop()
        raise
    finally:
        emit_status("stopped", {})
    return 0


def main() -> int:
    args = parse_args()
    try:
        args.base_url = validate_loopback_base_url(args.base_url)
        return asyncio.run(async_main(args))
    except (BridgeError, ProtocolError, ValueError) as error:
        emit_status("unavailable", {"error": str(error)})
        return 2
    except KeyboardInterrupt:
        return 0


if __name__ == "__main__":
    raise SystemExit(main())
