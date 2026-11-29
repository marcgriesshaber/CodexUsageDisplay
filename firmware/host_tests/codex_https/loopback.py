import socket
import ssl
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

client, wrong_host, ca, cert, key = sys.argv[1:]
context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
context.load_cert_chain(cert, key)


def serve(listener, response, endpoint):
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
            with conn.makefile("rb") as request:
                route = endpoint or b"quota"
                method = b"POST" if endpoint else b"GET"
                assert request.readline(512) == method + b" /fixture/" + route + b" HTTP/1.1\r\n"
                headers = {}
                for _ in range(10):
                    line = request.readline(512)
                    if line == b"\r\n":
                        break
                    name, value = line.rstrip(b"\r\n").split(b": ", 1)
                    assert name not in headers
                    headers[name] = value
                else:
                    raise AssertionError("incomplete request headers")
                assert headers[b"Host"] == b"localhost:18443"
                if endpoint:
                    assert b"Authorization" not in headers
                    assert headers[b"Content-Type"] == b"application/x-www-form-urlencoded"
                    form = b"fixture_id=demo&opaque=a%2Bb"
                    assert headers[b"Content-Length"] == str(len(form)).encode()
                    assert request.read(len(form)) == form
                else:
                    assert headers[b"Authorization"] == b"Bearer " + b"synthetic." + b"quota-token_123"
            for chunk in response:
                conn.sendall(chunk)


with socket.socket() as listener, ThreadPoolExecutor(max_workers=1) as pool:
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind(("127.0.0.1", 18443))
    listener.listen()
    listener.settimeout(5)
    cases: tuple[tuple[str, str, int, int, list[bytes] | None, bytes], ...] = (
        (client, ca, 200, 0, [b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n", b"2\r\n{}\r\n0\r\n\r\n"], b""),
        (client, ca, 429, 60, [b"HTTP/1.1 429 Limited\r\nRe", b"try-After: 60\r\n\r\n"], b""),
        (client, ca, 302, 0, [b"HTTP/1.1 302 Found\r\nLocation: https://127.0.0.1:18443/other\r\n\r\n"], b""),
        (client, ca, 0, 0, [b"HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{"], b""),
        (client, "-", 0, 0, None, b""),
        (wrong_host, ca, 0, 0, None, b""),
        (client, ca, 200, 2, [b"HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}"], b"challenge"),
        (client, ca, 200, 2, [b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n", b"2\r\n{}\r\n0\r\n\r\n"], b"exchange"),
        (client, ca, 400, 16, [b"HTTP/1.1 400 Invalid\r\nContent-Length: 16\r\n\r\n", b'{"error":"demo"}'], b"exchange"),
        (client, ca, 503, 0, [b"HTTP/1.1 503 Unavailable\r\nContent-Length: 0\r\n\r\n"], b"exchange"),
        (client, ca, 307, 0, [b"HTTP/1.1 307 Redirect\r\nLocation: https://localhost:18443/other\r\nContent-Length: 2\r\n\r\n{}"], b"exchange"),
        (client, ca, 0, 0, [b"HTTP/1.1 400 Invalid\r\nContent-Length: 3\r\n\r\n{}"], b"exchange"),
        (client, ca, 0, 0, [b"HTTP/1.1 200 OK\r\nContent-Length: 8193\r\n\r\n"], b"exchange"),
        (client, "-", 0, 0, None, b"exchange"),
        (wrong_host, ca, 0, 0, None, b"exchange"),
    )
    for binary, trust, status, metric, response, endpoint in cases:
        task = pool.submit(serve, listener, response, endpoint)
        args = [binary, trust, str(status), str(metric)] + ([endpoint.decode()] if endpoint else [])
        subprocess.run(args, timeout=6, check=True)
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
print("Codex HTTPS loopback: GET and POST verified TLS, errors, redirect refusal, truncation, oversize, and TLS rejection passed")
