from __future__ import annotations

import hashlib
import hmac
import struct
import unittest

import sys
from pathlib import Path

BLE_ROOT = Path(__file__).resolve().parents[1]
if str(BLE_ROOT) not in sys.path:
    sys.path.insert(0, str(BLE_ROOT))

from protocol import (  # noqa: E402
    END_FLAG,
    FRAME_HEADER_SIZE,
    HMAC_DOMAIN,
    MAX_STREAM_SIZE,
    MAX_JSON_SIZE,
    START_FLAG,
    ProtocolError,
    build_stream,
    chunk_stream,
    frame_payloads,
    parse_ack,
    verify_device_hello,
)


class ProtocolTests(unittest.TestCase):
    def test_builds_exact_hmac_prefixed_stream(self) -> None:
        body = b'{"v":1,"capturedAt":123}\n'
        token = "abcdefghijklmnopqrstuvwxyz_ABCDE-12345"
        challenge = bytes(range(16))
        sequence = 0x78563412

        stream = build_stream(body, token, challenge, sequence)
        expected = hmac.new(
            token.encode("ascii"),
            HMAC_DOMAIN + challenge + struct.pack("<I", sequence) + body,
            hashlib.sha256,
        ).digest()

        self.assertEqual(
            expected.hex(),
            "ff37af3df9c3a64cc7e3f869cfc5a9bc429302c331791ce75370ff747664c722",
        )
        self.assertEqual(stream[:32], expected)
        self.assertEqual(stream[32:], body)

    def test_chunks_with_exact_header_offsets_and_flags(self) -> None:
        stream = bytes(range(64)) * 4
        sequence = 7
        frames = chunk_stream(stream, sequence, att_payload=120)

        self.assertEqual(len(frames), 3)
        self.assertEqual(len(frames[0]), 120)
        self.assertEqual(frames[0][:2], b"CM")
        self.assertEqual(frames[0][2], 1)
        self.assertEqual(frames[0][3], START_FLAG)
        self.assertEqual(struct.unpack_from("<IHH", frames[0], 4), (7, 0, 256))
        self.assertEqual(frames[-1][3], END_FLAG)
        self.assertEqual(
            struct.unpack_from("<IHH", frames[-1], 4),
            (7, 216, 256),
        )
        self.assertEqual(frame_payloads(frames), stream)
        self.assertTrue(all(len(frame) <= 120 for frame in frames))

    def test_single_chunk_has_both_boundary_flags(self) -> None:
        frame = chunk_stream(b"hello", 99, att_payload=120)[0]
        self.assertEqual(frame[3], START_FLAG | END_FLAG)
        self.assertEqual(frame[FRAME_HEADER_SIZE:], b"hello")

    def test_parses_only_exact_ack_shape(self) -> None:
        ack = b"AK" + bytes((1, 0)) + struct.pack("<I", 123)
        self.assertEqual(parse_ack(ack), (0, 123))
        self.assertIsNone(parse_ack(ack + b"x"))
        self.assertIsNone(parse_ack(b"NO" + ack[2:]))
        self.assertIsNone(parse_ack(b"AK" + bytes((2, 0)) + ack[4:]))

    def test_authenticates_only_an_exact_device_hello(self) -> None:
        challenge = bytes(range(16))
        token = "abcdefghijklmnopqrstuvwxyz_ABCDE-12345"
        proof = hmac.new(
            token.encode("ascii"),
            b"codex-meter-ble-device-v1\n" + challenge,
            hashlib.sha256,
        ).digest()
        self.assertEqual(
            proof.hex(),
            "c9e304fff0bab628102b37966a67e8b7ecdc02c76c9d31aa5aeb7e49c0080b18",
        )
        hello = b"CH\x01\x00" + challenge + proof

        self.assertEqual(verify_device_hello(hello, token), challenge)
        self.assertIsNone(verify_device_hello(hello[:-1], token))
        self.assertIsNone(verify_device_hello(hello, token + "x"))
        tampered = hello[:30] + bytes((hello[30] ^ 1,)) + hello[31:]
        self.assertIsNone(verify_device_hello(tampered, token))

    def test_rejects_oversized_or_invalid_inputs(self) -> None:
        accepted = build_stream(b"x" * MAX_JSON_SIZE, "token", bytes(16), 1)
        self.assertEqual(len(accepted), MAX_STREAM_SIZE)
        with self.assertRaises(ProtocolError):
            build_stream(b"x" * (MAX_JSON_SIZE + 1), "token", bytes(16), 1)
        with self.assertRaises(ProtocolError):
            build_stream(b"\xff", "token", bytes(16), 1)
        with self.assertRaises(ProtocolError):
            build_stream(b"{}", "token", bytes(15), 1)
        with self.assertRaises(ProtocolError):
            chunk_stream(b"x", 1, att_payload=FRAME_HEADER_SIZE)
        with self.assertRaises(ProtocolError):
            chunk_stream(b"x", -1)


if __name__ == "__main__":
    unittest.main()
