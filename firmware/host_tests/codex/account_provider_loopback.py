"""Exercise the production OAuth POST and protocol together, on loopback only."""
import json
import socket
import ssl
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from urllib.parse import parse_qs

binary, ca, cert, key = sys.argv[1:]
context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
context.load_cert_chain(cert, key)
verify = "https://localhost/fixture/verify"
challenge = dict(device_code="opaque+/&= value", user_code="WXYZ-1234",
                 verification_uri=verify, interval=7, expires_in=90)

def token(access, refresh, account="user-A"):
    return dict(token_type="Bearer", access_token=access, refresh_token=refresh, account_id=account)

client = {"client_id": ["meter+test&="]}
begin = {**client, "scope": ["quota.read offline_access"]}
poll = {**client, "device_code": [challenge["device_code"]],
        "grant_type": ["urn:ietf:params:oauth:grant-type:device_code"]}

def refresh(credential):
    return {**client, "refresh_token": [credential], "grant_type": ["refresh_token"]}

cases = (
    ("device", begin, 200, {**challenge, "verification_uri": "https://localhost/incorrect"}),
    ("device", begin, 200, challenge),
    ("token", poll, 400, {"error": "authorization_pending"}),
    ("token", poll, 200, token("step-1", "rot+one=")),
    ("token", refresh("rot+one="), 200, token("step-2", "rot-two")),
    ("token", refresh("rot-two"), 200, token("wrong", "must-not-store", "user-B")),
)

def serve(listener):
    for path, form, status, response in cases:
        raw, _ = listener.accept()
        with raw:
            raw.settimeout(3)
            with context.wrap_socket(raw, server_side=True) as tls:
                with tls.makefile("rb") as stream:
                    assert stream.readline(512) == f"POST /fixture/{path} HTTP/1.1\r\n".encode()
                    headers = {}
                    for _ in range(10):
                        line = stream.readline(512)
                        if line == b"\r\n":
                            break
                        name, value = line.rstrip(b"\r\n").split(b": ", 1)
                        assert name not in headers
                        headers[name] = value
                    else:
                        raise AssertionError("incomplete request headers")
                    assert b"Authorization" not in headers
                    assert headers[b"Content-Type"] == b"application/x-www-form-urlencoded"
                    size = int(headers[b"Content-Length"])
                    assert 0 < size < 512
                    assert parse_qs(stream.read(size).decode(), strict_parsing=True) == form
                body = json.dumps(response).encode()
                tls.sendall(f"HTTP/1.1 {status} Fixture\r\nContent-Type: application/json\r\nContent-Length: {len(body)}\r\n\r\n".encode())
                tls.sendall(body)

with socket.socket() as listener, ThreadPoolExecutor(max_workers=1) as pool:
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind(("127.0.0.1", 18443))
    listener.listen()
    listener.settimeout(5)
    server = pool.submit(serve, listener)
    subprocess.run([binary, ca], timeout=10, check=True)
    server.result()
print("OAuth verified TLS loopback: real forms, device polling, refresh rotation and wrong-account rejection")
