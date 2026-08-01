"""Codex Meter BLE v1 framing helpers.

The module deliberately has no Bluetooth dependency so its byte-level contract can
be tested on any host and shared as golden vectors with the firmware tests.
"""

from __future__ import annotations

import hashlib
import hmac
import struct
from collections.abc import Iterable

PROTOCOL_VERSION = 1
START_FLAG = 0x01
END_FLAG = 0x02
FRAME_HEADER_SIZE = 12
HMAC_SIZE = 32
MAX_STREAM_SIZE = 2048
MAX_JSON_SIZE = MAX_STREAM_SIZE - HMAC_SIZE
DEFAULT_ATT_PAYLOAD = 20
HMAC_DOMAIN = b"codex-meter-ble-v1\n"
CHALLENGE_SIZE = 16
DEVICE_HELLO_SIZE = 52
DEVICE_PROOF_DOMAIN = b"codex-meter-ble-device-v1\n"

ACK_STATUS = {
    0: "ok",
    1: "bad_frame",
    2: "auth_failed",
    3: "replay",
    4: "json_invalid",
    5: "too_large",
    6: "busy",
}


class ProtocolError(ValueError):
    """Raised when a payload cannot be represented by the BLE v1 protocol."""


def _validate_sequence(sequence: int) -> None:
    if not isinstance(sequence, int) or not 0 <= sequence <= 0xFFFFFFFF:
        raise ProtocolError("sequence must be an unsigned 32-bit integer")


def build_stream(
    json_bytes: bytes,
    pairing_token: str,
    challenge: bytes,
    sequence: int,
    *,
    max_stream_size: int = MAX_STREAM_SIZE,
) -> bytes:
    """Return ``HMAC-SHA256 || exact compact /api/device response bytes``."""

    _validate_sequence(sequence)
    if not isinstance(json_bytes, bytes) or not json_bytes:
        raise ProtocolError("device JSON must be non-empty bytes")
    if len(json_bytes) > MAX_JSON_SIZE:
        raise ProtocolError(
            f"device JSON is {len(json_bytes)} bytes; maximum is {MAX_JSON_SIZE}",
        )
    try:
        json_bytes.decode("utf-8")
    except UnicodeDecodeError as error:
        raise ProtocolError("device JSON must be valid UTF-8") from error
    if not isinstance(pairing_token, str) or not pairing_token:
        raise ProtocolError("pairing token must be a non-empty string")
    if not isinstance(challenge, bytes) or len(challenge) != CHALLENGE_SIZE:
        raise ProtocolError("challenge must be exactly 16 bytes")
    try:
        key = pairing_token.encode("ascii")
    except UnicodeEncodeError as error:
        raise ProtocolError("pairing token must be ASCII") from error

    message = (
        HMAC_DOMAIN + challenge + struct.pack("<I", sequence) + json_bytes
    )
    digest = hmac.new(key, message, hashlib.sha256).digest()
    stream = digest + json_bytes
    if len(stream) > max_stream_size:
        raise ProtocolError(
            f"authenticated stream is {len(stream)} bytes; maximum is {max_stream_size}",
        )
    return stream


def chunk_stream(
    stream: bytes,
    sequence: int,
    *,
    att_payload: int = DEFAULT_ATT_PAYLOAD,
) -> list[bytes]:
    """Split a stream into independently writable GATT values."""

    _validate_sequence(sequence)
    if not isinstance(stream, bytes) or not stream:
        raise ProtocolError("stream must be non-empty bytes")
    if len(stream) > MAX_STREAM_SIZE or len(stream) > 0xFFFF:
        raise ProtocolError("stream exceeds the protocol limit")
    if not isinstance(att_payload, int) or att_payload <= FRAME_HEADER_SIZE:
        raise ProtocolError(
            f"ATT payload must be larger than the {FRAME_HEADER_SIZE}-byte header",
        )

    data_size = att_payload - FRAME_HEADER_SIZE
    total = len(stream)
    chunks = []
    for offset in range(0, total, data_size):
        data = stream[offset : offset + data_size]
        flags = 0
        if offset == 0:
            flags |= START_FLAG
        if offset + len(data) == total:
            flags |= END_FLAG
        header = b"CM" + bytes((PROTOCOL_VERSION, flags)) + struct.pack(
            "<IHH",
            sequence,
            offset,
            total,
        )
        chunks.append(header + data)
    return chunks


def parse_ack(value: bytes) -> tuple[int, int] | None:
    """Return ``(status, sequence)`` for an exact BLE v1 ACK, otherwise None."""

    if not isinstance(value, bytes) or len(value) != 8:
        return None
    if value[:2] != b"AK" or value[2] != PROTOCOL_VERSION:
        return None
    return value[3], struct.unpack_from("<I", value, 4)[0]


def verify_device_hello(value: bytes, pairing_token: str) -> bytes | None:
    """Authenticate a v1 device hello and return its 16-byte challenge."""

    if not isinstance(value, bytes) or len(value) != DEVICE_HELLO_SIZE:
        return None
    if value[:4] != b"CH\x01\x00":
        return None
    if not isinstance(pairing_token, str) or not pairing_token:
        return None
    try:
        key = pairing_token.encode("ascii")
    except UnicodeEncodeError:
        return None
    challenge = value[4:20]
    expected = hmac.new(
        key,
        DEVICE_PROOF_DOMAIN + challenge,
        hashlib.sha256,
    ).digest()
    return challenge if hmac.compare_digest(value[20:], expected) else None


def frame_payloads(frames: Iterable[bytes]) -> bytes:
    """Test helper that reconstructs data portions in caller-provided order."""

    return b"".join(frame[FRAME_HEADER_SIZE:] for frame in frames)
