import socket
import ssl
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

client, wrong_host, ca, cert, key = sys.argv[1:]
context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
context.load_cert_chain(cert, key)


def serve(listener, response):
    raw, _ = listener.accept()
    with raw:
        raw.settimeout(3)
        try:
            conn = context.wrap_socket(raw, server_side=True)
        except ssl.SSLError:
            assert response is None
            return
        with conn:
            assert response is not None, "rejected peer completed TLS"
            request = b""
            while not request.endswith(b"\r\n\r\n"):
                chunk = conn.recv(512)
                assert chunk and len(request) <= 1024
                request += chunk
            assert request.startswith(b"GET /fixture/quota HTTP/1.1\r\nHost: localhost:18443\r\n")
            assert b"\r\nAuthorization: Bearer synthetic.quota-token_123\r\n" in request
            for chunk in response:
                conn.sendall(chunk)


with socket.socket() as listener, ThreadPoolExecutor(max_workers=1) as pool:
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind(("127.0.0.1", 18443))
    listener.listen()
    listener.settimeout(5)
    cases = (
        (client, ca, 200, 0, [b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n", b"2\r\n{}\r\n0\r\n\r\n"]),
        (client, ca, 429, 60, [b"HTTP/1.1 429 Limited\r\nRe", b"try-After: 60\r\n\r\n"]),
        (client, ca, 302, 0, [b"HTTP/1.1 302 Found\r\nLocation: https://127.0.0.1:18443/other\r\n\r\n"]),
        (client, ca, 0, 0, [b"HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{"]),
        (client, "-", 0, 0, None),
        (wrong_host, ca, 0, 0, None),
    )
    for binary, trust, status, retry, response in cases:
        task = pool.submit(serve, listener, response)
        subprocess.run([binary, trust, str(status), str(retry)], timeout=6, check=True)
        task.result()
        listener.settimeout(0.05)
        try:
            unexpected, _ = listener.accept()
        except TimeoutError:
            pass
        else:
            unexpected.close()
            raise AssertionError("unexpected extra connection")
        finally:
            listener.settimeout(5)
print("Codex HTTPS loopback: trusted peer, redirect not followed, truncation, untrusted CA, mismatched hostname passed")
