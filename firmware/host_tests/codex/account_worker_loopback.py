import json
from pathlib import Path
import socket
import ssl
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

binary, ca, cert, key, folder = sys.argv[1:]
record = Path(folder) / "session.fixture"
context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
context.load_cert_chain(cert, key)


def serve(listener, token, status, used=None):
    raw, _ = listener.accept()
    with raw:
        raw.settimeout(3)
        with context.wrap_socket(raw, server_side=True) as peer:
            request = b""
            while not request.endswith(b"\r\n\r\n"):
                chunk = peer.recv(256)
                assert chunk and len(request) <= 1024
                request += chunk
            assert request.startswith(b"GET /fixture/quota HTTP/1.1\r\nHost: localhost:18443\r\n")
            assert b"\r\nAuthorization: Bearer " + token.encode() + b"\r\n" in request
            # A request with a rotated/replaced credential must see the committed record.
            assert record.read_bytes()[2:] == token.encode()
            body = json.dumps({"rate_limit": {"primary_window": {"used_percent": used}}}).encode() if used is not None else b""
            headers = f"HTTP/1.1 {status} Fixture\r\nContent-Length: {len(body)}\r\n"
            if status == 429:
                headers += "Retry-After: 350\r\n"
            peer.sendall(headers.encode() + b"\r\n" + body)


cases = {
    "pair": [("A1", 200, 12)],
    "rotate": [("A1", 401), ("A1", 401), ("A2", 200, 34), ("A2", 429), ("A2", 401), ("A2", 200, 56)],
    "logout": [("A2", 200, 56), ("B1", 200, 78), ("B1", 401), ("B2", 401), ("B3", 401), ("B3", 403)],
    "empty": [],
    "invalid": [],
}
with socket.socket() as listener, ThreadPoolExecutor(max_workers=1) as pool:
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind(("127.0.0.1", 18443))
    listener.listen()
    listener.settimeout(5)
    for phase, replies in cases.items():
        if phase == "invalid":
            record.write_bytes(b"A:A\n")
        client = pool.submit(subprocess.run, [binary, ca, str(record), str(record.with_suffix(".tmp")), phase],
                             check=True, timeout=10)
        for reply in replies:
            serve(listener, *reply)
        client.result()
    assert not record.exists()
print("Codex account worker: synthetic verified TLS lifecycle and subprocess reboots passed")
