"""Offline launcher regression test: python3 test/release-launchers-test.py."""
from contextlib import ExitStack
import hashlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
from threading import Thread
import time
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
assert sys.argv[1:] in ([], {PREVIEW!r}, {VERSION!r}, {PREVIEW_VERSION!r}), sys.argv
print('release:', sys.argv[2] if len(sys.argv) > 2 else 'interactive', flush=True)
terminal = sys.stdin.isatty() and sys.stdout.isatty()
print('terminal:', terminal, flush=True)
answer = sys.stdin.readline().strip()
print('stdin:', answer)
if not sys.argv[1:]:
    assert terminal and answer == 'answer', (terminal, answer)
raise SystemExit(23)
""".encode()


class FixtureServer(ThreadingHTTPServer):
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
        self.send_header("Content-Type", "text/plain; charset=utf-8")
        self.end_headers()
        if response == b"stall":
            time.sleep(4)
        elif response:
            self.wfile.write(response)

    def log_message(self, format, *args):
        pass


class Launchers(unittest.TestCase):
    def assert_windows_prompt(self, command, env):
        if sys.platform != 'win32':
            self.fail('Need a native Windows console')
        import ctypes as c
        from ctypes.wintypes import DWORD, HANDLE
        import msvcrt
        import struct

        console = c.WinDLL('kernel32', use_last_error=True)
        with subprocess.Popen(command, env=env, creationflags=subprocess.CREATE_NEW_CONSOLE) as process:
            console.FreeConsole()
            try:
                deadline = time.monotonic() + 15
                while not console.AttachConsole(process.pid):
                    self.assertIsNone(process.poll())
                    self.assertLess(time.monotonic(), deadline, c.get_last_error())
                    time.sleep(0.05)
                with ExitStack() as cleanup:
                    output = os.open('CONOUT$', os.O_RDONLY)
                    cleanup.callback(os.close, output)
                    keyboard = os.open('CONIN$', os.O_RDWR)
                    cleanup.callback(os.close, keyboard)
                    screen = HANDLE(msvcrt.get_osfhandle(output))
                    keys = HANDLE(msvcrt.get_osfhandle(keyboard))
                    buffer = c.create_unicode_buffer(32768)
                    count = DWORD()

                    while True:
                        self.assertTrue(console.ReadConsoleOutputCharacterW(screen, buffer, len(buffer), 0,
                                                                            c.byref(count)), c.get_last_error())
                        if 'terminal: True' in buffer.value:
                            break
                        self.assertIsNone(process.poll(), buffer.value.rstrip())
                        self.assertLess(time.monotonic(), deadline, buffer.value.rstrip())
                        time.sleep(0.05)
                    # INPUT_RECORD / KEY_EVENT_RECORD; submit only after the real console shows the prompt.
                    events = b''.join(struct.pack('<HHIHHHHI', 1, 0, 1, 1, ord(ch.upper()), 0, ord(ch), 0)
                                      for ch in 'answer\r')
                    self.assertTrue(console.WriteConsoleInputW(keys, c.create_string_buffer(events), 7,
                                                               c.byref(count)), c.get_last_error())
                    self.assertEqual(count.value, 7)
                    self.assertEqual(process.wait(timeout=10), 23)
            finally:
                process.kill()
                console.FreeConsole()
                console.AttachConsole(DWORD(0xffffffff))  # Restore the invoking console, if it has one.

    def assert_prompt(self, command, env, release=b'--preview'):
        import pty
        import select

        tty, slave = pty.openpty()
        # Open the controlling terminal in the child instead of calling forkpty in the threaded test.
        attach = ["bash", "-c", 'exec 0<"$1"; shift; exec "$@"', "bash", os.ttyname(slave)]
        process = subprocess.Popen([*attach, *command], env=env, stdout=slave, stderr=slave, start_new_session=True)
        os.close(slave)
        try:
            output = b""
            for expected in (b"release: " + release, b"terminal: True", b"stdin: answer"):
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
        with (tempfile.TemporaryDirectory() as parent, FixtureServer(("127.0.0.1", 0), Handler) as server,
              ExitStack() as cleanup):
            Thread(target=server.serve_forever, daemon=True).start()
            cleanup.callback(server.shutdown)
            temp = Path(parent) / "scratch"
            temp.mkdir()
            launcher = Path(parent) / name
            env = dict(os.environ, TMPDIR=str(temp), TEMP=str(temp), TMP=str(temp), NO_PROXY="127.0.0.1")
            if os.name == 'nt':
                # Do not let the CI step's PowerShell 7 module path shadow inbox 5.1 modules.
                env.pop('PSModulePath', None)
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
                result = subprocess.run([*powershell, script + " ".join(PREVIEW_VERSION) +
                                         "; Write-Output ('host open: ' + $LASTEXITCODE); exit $LASTEXITCODE"],
                                        input="answer\n", text=True, capture_output=True, env=env, timeout=20)
                self.assertEqual(result.returncode, 23, result)
                self.assertIn("release: --version", result.stdout)
                self.assertIn("stdin: answer", result.stdout)
                self.assertIn("host open: 23", result.stdout)
                if has_pty:
                    self.assert_prompt([*powershell, script + "--dry-run --preview --port 'port with spaces'; exit $LASTEXITCODE"],
                                       env)
                self.assertEqual(server.requests, [MAIN] * (2 if has_pty else 1))
                server.requests.clear()
                server.responses['/install.ps1'] = pinned.replace(RAW, local).encode('ascii')
                pipeline = [*powershell, f'irm {local}/install.ps1 | iex; exit $LASTEXITCODE']
                if os.name == 'nt':
                    self.assert_windows_prompt(pipeline, env)
                    print('Native console: exact irm | iex preserved TTY, live answer, and exit 23', flush=True)
                else:
                    self.assert_prompt(pipeline, env, release=b'interactive')
                self.assertEqual(server.requests, ['/install.ps1', MAIN])
                self.assertEqual(list(temp.iterdir()), [])

                server.requests, server.responses = [], {MAIN: b'stall', FALLBACK: BOOTSTRAP}
                launcher.write_text(pinned.replace(RAW, local).replace('FromSeconds(30)', 'FromSeconds(1)')
                                    .replace('.Wait(30000)', '.Wait(1000)'), encoding='ascii')
                result = subprocess.run([*command, str(launcher), *PREVIEW], input='answer\n', text=True,
                                        capture_output=True, env=env, timeout=15)
                self.assertEqual(result.returncode, 23, result)
                self.assertIn('Bootstrap download failed (main)', result.stdout)
                self.assertEqual(server.requests, [MAIN, FALLBACK])
                self.assertEqual(list(temp.iterdir()), [])

                server.requests = []
                env['WRAPPER_TEST_PYTHON'] = sys.executable
                launcher.write_text(pinned.replace(RAW, local).replace("'py', 'python3', 'python'", '$env:WRAPPER_TEST_PYTHON')
                                    .replace('import sys; sys.exit(1) if sys.version_info < (3, 10) else print(sys.executable)',
                                             'import time; time.sleep(20)'), encoding='ascii')
                result = subprocess.run([*command, str(launcher)], input='answer\n', text=True, capture_output=True,
                                        env=env, timeout=12)
                self.assertEqual(result.returncode, 1, result)
                self.assertIn('Python probe timed out', result.stdout, result)
                self.assertIn('Python 3.10', result.stderr, result)
                self.assertEqual(server.requests, [])
            self.assertEqual(list(temp.iterdir()), [])

    @unittest.skipUnless(os.name == "posix" and shutil.which("bash") and shutil.which("curl"), "Unix Bash and curl required")
    def test_bash(self):
        self.exercise("install.sh", ["bash"])

    @unittest.skipUnless(os.name == 'nt' or shutil.which('pwsh'), 'PowerShell unavailable')
    def test_powershell(self):
        binary = shutil.which("powershell") if os.name == 'nt' else shutil.which("pwsh")
        self.assertIsNotNone(binary, 'Windows CI must use native powershell.exe, not pwsh')
        if os.name == 'nt':
            version = subprocess.check_output([binary, '-NoProfile', '-Command', '$PSVersionTable.PSVersion.ToString()'],
                                              text=True, timeout=15).strip()
            self.assertTrue(version.startswith('5.1.'), version)
            print(f'Exact irm | iex fixture uses Windows PowerShell {version}', flush=True)
        self.exercise("install.ps1", [binary, "-NoProfile", "-File"])

    @unittest.skipUnless(os.name == 'nt' and shutil.which('pwsh'), 'Windows PowerShell 7 unavailable')
    def test_powershell7_windows(self):
        self.exercise("install.ps1", [shutil.which('pwsh'), "-NoProfile", "-File"])


if __name__ == "__main__":
    unittest.main()
