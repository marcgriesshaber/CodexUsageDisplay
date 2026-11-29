"""Offline launcher regression test: python3 test/release-launchers-test.py."""
import hashlib
from http.server import BaseHTTPRequestHandler, HTTPServer
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
from threading import Thread
from typing import cast
import unittest

ROOT = Path(__file__).resolve().parents[1]
RAW = "https://raw.githubusercontent.com/marcgriesshaber/CodexUsageDisplay"
FEATURE = "/feature/guided-host-install/scripts/release-install.py"
MAIN = "/main/scripts/release-install.py"
FLAGS = ["--dry-run", "--preview", "--bundle", "bundle with spaces.zip"]
BOOTSTRAP = f"""import sys
assert sys.argv[1:] == {FLAGS!r}, sys.argv
print('stdin:', sys.stdin.readline().strip())
raise SystemExit(23)
""".encode()


class FixtureServer(HTTPServer):
    requests: list[str]
    responses: dict[str, bytes]


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        server = cast(FixtureServer, self.server)
        server.requests.append(self.path)
        response = server.responses.get(self.path)
        self.send_response(302 if response == b"redirect" else 200 if response else 404)
        if response == b"redirect":
            self.send_header("Location", "/unexpected")
        self.end_headers()
        if response:
            self.wfile.write(response)

    def log_message(self, format, *args):
        pass


class Launchers(unittest.TestCase):
    def exercise(self, name, command, shell_pipe=None):
        with tempfile.TemporaryDirectory() as parent, FixtureServer(("127.0.0.1", 0), Handler) as server:
            Thread(target=server.serve_forever, daemon=True).start()
            self.addCleanup(server.shutdown)
            temp = Path(parent) / "scratch"
            temp.mkdir()
            launcher = Path(parent) / name
            env = dict(os.environ, TMPDIR=str(temp), TEMP=str(temp), TMP=str(temp), NO_PROXY="127.0.0.1")
            original = (ROOT / name).read_text()
            source, count = re.subn(r"(?m)^([ \t]*\$?expected[ \t]*=[ \t]*)'(?:RELEASE_BOOTSTRAP_HASH|[0-9a-f]{64})'$",
                                    r"\1'RELEASE_BOOTSTRAP_HASH'", original)
            self.assertEqual(count, 1)
            pinned = source.replace("RELEASE_BOOTSTRAP_HASH", hashlib.sha256(BOOTSTRAP).hexdigest())
            local = f"http://127.0.0.1:{server.server_port}"
            for label, text, responses, requests, accepted in (
                ("unintegrated", source, {}, [], False),
                ("feature", pinned, {FEATURE: BOOTSTRAP}, [FEATURE], True),
                ("fallback", pinned, {FEATURE: b"modified", MAIN: BOOTSTRAP}, [FEATURE, MAIN], True),
                ("tampered", pinned, {FEATURE: b"modified", MAIN: b"modified"}, [FEATURE, MAIN], False),
                ("redirect", pinned, {FEATURE: b"redirect"}, [FEATURE, MAIN], False),
            ):
                with self.subTest(case=label):
                    server.requests, server.responses = [], responses
                    launcher.write_text(text.replace(RAW, local), encoding="ascii")
                    result = subprocess.run([*command, str(launcher), *FLAGS], input="answer\n", text=True,
                                            capture_output=True, env=env, timeout=20)
                    if accepted:
                        self.assertEqual(result.returncode, 23, result)
                        self.assertIn("stdin: answer", result.stdout)
                    else:
                        self.assertEqual(result.returncode, 1, result)
                        self.assertIn("SHA256", result.stderr)
                    self.assertEqual(server.requests, requests)
                    self.assertEqual(list(temp.iterdir()), [])

            if shell_pipe:
                server.requests, server.responses = [], {FEATURE: BOOTSTRAP}
                result = subprocess.run([shell_pipe, "-s", "--", *FLAGS], text=True, capture_output=True,
                                        input=pinned.replace(RAW, local), env=env, timeout=20)
                self.assertEqual(result.returncode, 23, result)
                self.assertIn("stdin:", result.stdout)
                self.assertEqual(server.requests, [FEATURE])
                self.assertEqual(list(temp.iterdir()), [])

    @unittest.skipUnless(shutil.which("bash") and shutil.which("curl"), "bash and curl required")
    def test_bash(self):
        self.exercise("install.sh", ["bash"], shell_pipe="bash")

    @unittest.skipUnless(shutil.which("pwsh") or shutil.which("powershell"), "PowerShell unavailable")
    def test_powershell(self):
        binary = shutil.which("pwsh") or shutil.which("powershell")
        self.exercise("install.ps1", [binary, "-NoProfile", "-File"])


if __name__ == "__main__":
    unittest.main()
