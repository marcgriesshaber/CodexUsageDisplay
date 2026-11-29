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
MAIN = "/main/scripts/release-install.py"
FALLBACK = "/feature/release-picker/scripts/release-install.py"
PREVIEW = ["--dry-run", "--preview", "--port", "port with spaces"]
VERSION = ["--dry-run", "--version", "v1.2.3"]
PREVIEW_VERSION = ["--dry-run", "--version", "v1.2.3-beta.1", "--preview"]
BOOTSTRAP = f"""import sys
assert sys.argv[1:] in ({PREVIEW!r}, {VERSION!r}, {PREVIEW_VERSION!r}), sys.argv
print('release:', sys.argv[2], flush=True)
print('terminal:', sys.stdin.isatty() and sys.stdout.isatty(), flush=True)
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
    def assert_prompt(self, command, env):
        import pty
        import select

        tty, slave = pty.openpty()
        # Open the controlling terminal in the child instead of calling forkpty in the threaded test.
        attach = ["bash", "-c", 'exec 0<"$1"; shift; exec "$@"', "bash", os.ttyname(slave)]
        process = subprocess.Popen([*attach, *command], env=env, stdout=slave, stderr=slave, start_new_session=True)
        os.close(slave)
        try:
            output = b""
            for expected in (b"release: --preview", b"terminal: True", b"stdin: answer"):
                if expected == b"stdin: answer":
                    os.write(tty, b"answer\n")
                while expected not in output:
                    self.assertTrue(select.select([tty], [], [], 20)[0], output)
                    output += os.read(tty, 4096)
            self.assertEqual(process.wait(timeout=20), 23, output)
        finally:
            os.close(tty)
            process.kill()
            process.wait()

    def exercise(self, name, command):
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
                ("main", pinned, {MAIN: BOOTSTRAP}, [MAIN], True),
                ("fallback", pinned, {MAIN: b"modified", FALLBACK: BOOTSTRAP}, [MAIN, FALLBACK], True),
                ("missing main", pinned, {FALLBACK: BOOTSTRAP}, [MAIN, FALLBACK], True),
                ("tampered", pinned, {MAIN: b"modified", FALLBACK: b"modified"}, [MAIN, FALLBACK], False),
                ("redirect", pinned, {MAIN: b"redirect"}, [MAIN, FALLBACK], False),
            ):
                with self.subTest(case=label):
                    server.requests, server.responses = [], responses
                    launcher.write_text(text.replace(RAW, local), encoding="ascii")
                    result = subprocess.run([*command, str(launcher), *PREVIEW], input="answer\n", text=True,
                                            capture_output=True, env=env, timeout=20)
                    if accepted:
                        self.assertEqual(result.returncode, 23, result)
                        self.assertIn("release: --preview", result.stdout)
                        self.assertIn("stdin: answer", result.stdout)
                    else:
                        self.assertEqual(result.returncode, 1, result)
                        self.assertIn("SHA256", result.stderr)
                    self.assertEqual(server.requests, requests)
                    self.assertEqual(list(temp.iterdir()), [])

            server.requests, server.responses = [], {MAIN: BOOTSTRAP}
            has_pty = os.name == "posix" and shutil.which("bash")
            if name == "install.sh":
                piped = ["bash", "-s", "--", *VERSION]
                result = subprocess.run(piped, text=True, capture_output=True, start_new_session=True,
                                        input=launcher.read_text(), env=env, timeout=20)
                self.assertEqual(result.returncode, 23, result)
                self.assertEqual(result.stdout.splitlines(), ["release: --version", "terminal: False", "stdin: "])
                if has_pty:
                    self.assert_prompt(["bash", "-c", 'cat "$1" | bash -s -- "${@:2}"', "bash", str(launcher), *PREVIEW],
                                       env)
            else:
                env["WRAPPER_TEST_FILE"] = str(launcher)
                script = "& ([scriptblock]::Create([IO.File]::ReadAllText($env:WRAPPER_TEST_FILE))) "
                powershell = [command[0], "-NoProfile", "-Command"]
                result = subprocess.run([*powershell, script + " ".join(PREVIEW_VERSION) + "; exit $LASTEXITCODE"],
                                        input="answer\n", text=True, capture_output=True, env=env, timeout=20)
                self.assertEqual(result.returncode, 23, result)
                self.assertIn("release: --version", result.stdout)
                self.assertIn("stdin: answer", result.stdout)
                if has_pty:
                    self.assert_prompt([*powershell, script + "--dry-run --preview --port 'port with spaces'; exit $LASTEXITCODE"],
                                       env)
            self.assertEqual(server.requests, [MAIN] * (2 if has_pty else 1))
            self.assertEqual(list(temp.iterdir()), [])

    @unittest.skipUnless(os.name == "posix" and shutil.which("bash") and shutil.which("curl"), "Unix Bash and curl required")
    def test_bash(self):
        self.exercise("install.sh", ["bash"])

    @unittest.skipUnless(shutil.which("pwsh") or shutil.which("powershell"), "PowerShell unavailable")
    def test_powershell(self):
        binary = shutil.which("pwsh") or shutil.which("powershell")
        self.exercise("install.ps1", [binary, "-NoProfile", "-File"])


if __name__ == "__main__":
    unittest.main()
