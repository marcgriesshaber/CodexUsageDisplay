"""Offline launcher regression test: python3 test/release-launchers-test.py."""
from contextlib import ExitStack
import hashlib
import json
import zipfile
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import os
from pathlib import Path
import re
import runpy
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
BASH_FALLBACK = re.search(r'(?m)^\s*for ref in main ([0-9a-f]{40}); do$', (ROOT / 'install.sh').read_text())
assert BASH_FALLBACK is not None, 'Expected a commit-pinned fallback in install.sh'
FALLBACK = f'/{BASH_FALLBACK[1]}/scripts/release-install.py'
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
    def test_bootstrap_pins(self):
        digest = hashlib.sha256((ROOT / 'scripts/release-install.py').read_bytes()).hexdigest()
        for launcher in ('install.ps1', 'install.sh'):
            self.assertRegex((ROOT / launcher).read_text(), rf"(?m)^\s*\$?expected\s*=\s*'{digest}'$")
        self.assertIn(f"foreach ($ref in 'main', '{FALLBACK.split('/')[1]}')", (ROOT / 'install.ps1').read_text())

    def assert_windows_prompt(self, command, env, exchange=(('terminal: True', 'answer'),), code=23, hidden=()):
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

                    for expected, answer in exchange:
                        deadline = time.monotonic() + 20
                        while True:
                            self.assertTrue(console.ReadConsoleOutputCharacterW(screen, buffer, len(buffer), 0,
                                                                                c.byref(count)), c.get_last_error())
                            if expected in buffer.value:
                                break
                            self.assertIsNone(process.poll(), buffer.value.rstrip())
                            self.assertLess(time.monotonic(), deadline, buffer.value.rstrip())
                            time.sleep(0.05)
                        if answer is not None:
                            # INPUT_RECORD / KEY_EVENT_RECORD, submitted only when the prompt is visible.
                            special = {'Up': (0x26, 0x48, 0, 0x100), 'Down': (0x28, 0x50, 0, 0x100),
                                       'Enter': (0x0d, 0x1c, 13, 0), 'Esc': (0x1b, 1, 27, 0)}
                            records = answer if isinstance(answer, tuple) else (*answer, 'Enter')
                            events = []
                            for key in records:
                                vk, scan, char, flags = special[key] if key in special else (ord(key.upper()), 0, ord(key), 0)
                                events.extend(struct.pack('<HHIHHHHI', 1, 0, pressed, 1, vk, scan, char, flags)
                                              for pressed in (1, 0))
                            size = len(events)
                            events = b''.join(events)
                            self.assertTrue(console.WriteConsoleInputW(keys, c.create_string_buffer(events), size,
                                                                       c.byref(count)), c.get_last_error())
                            self.assertEqual(count.value, size)
                    self.assertEqual(process.wait(timeout=10), code, buffer.value.rstrip())
                    for message in hidden:
                        self.assertNotIn(message, buffer.value)
            finally:
                process.kill()
                console.FreeConsole()
                console.AttachConsole(DWORD(0xffffffff))  # Restore the invoking console, if it has one.

    def assert_prompt(self, command, env, release=b'--preview', exchange=None, code=23, hidden=()):
        import pty
        import select

        tty, slave = pty.openpty()
        # Open the controlling terminal in the child instead of calling forkpty in the threaded test.
        attach = ["bash", "-c", 'exec 0<"$1"; shift; exec "$@"', "bash", os.ttyname(slave)]
        process = subprocess.Popen([*attach, *command], env=env, stdout=slave, stderr=slave, start_new_session=True)
        os.close(slave)
        try:
            output = b""
            offset = 0
            if exchange is None:
                exchange = ((b'release: ' + release, None), (b'terminal: True', 'answer'), (b'stdin: answer', None))
            for expected, answer in exchange:
                if isinstance(expected, str):
                    expected = expected.encode('utf-8')
                while output.find(expected, offset) == -1:
                    self.assertTrue(select.select([tty], [], [], 20)[0], output)
                    try:
                        chunk = os.read(tty, 4096)
                    except OSError:
                        chunk = b''
                    self.assertTrue(chunk, f'Missing {expected!r} (exit={process.poll()}): {output!r}')
                    output += chunk
                offset = output.index(expected, offset) + len(expected)
                if answer is not None:
                    # PTY input comes from a keyboard: Return sends CR, not the output newline.
                    os.write(tty, answer if isinstance(answer, bytes) else
                             b'\x04' if answer == '\x04' else answer.encode('ascii') + b'\r')
            # Drain the terminal until exit, including any diagnostics after the last answer.
            import time
            deadline = time.monotonic() + 20
            while process.poll() is None and time.monotonic() < deadline:
                if select.select([tty], [], [], .2)[0]:
                    try: output += os.read(tty, 4096)
                    except OSError: break
            self.assertEqual(process.poll() if time.monotonic() >= deadline else process.wait(timeout=2), code, output)
            for message in hidden:
                self.assertNotIn(message.encode(), output)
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
                    launcher.write_text(text.replace(RAW, local), encoding="utf-8")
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
                    # Preserve the real release picker, substituting only GitHub metadata and the action after selection.
                    bootstrap = (ROOT / 'scripts/release-install.py').read_text(encoding='utf-8')
                    bootstrap = bootstrap[:bootstrap.rindex("if __name__ == '__main__':")] + '''
from types import SimpleNamespace
assert sys.stdin.isatty() and sys.stdout.isatty()
tags = ['v1.0.0', 'v1.1.0-beta.2', 'v1.1.0-beta.1']
releases = [dict(tag_name=tag, prerelease='-' in tag, published_at='2026-11-30T12:00:00Z', draft=False,
                 assets=[dict(name=n, state='uploaded', size=1, digest='sha256:' + '0' * 64) for n in (RUNTIME, MANIFEST, SIGNATURE)]) for tag in tags]
api_json = lambda _: (releases, False)
github_json = lambda _: ([], False)
args = SimpleNamespace(version=None, preview=False, skip_flash=True)
tag, *_ = select_release(args, True)
assert tag == 'v1.1.0-beta.2', tag
print('Preview selected explicitly', flush=True)
assert input() == 'answer'
raise SystemExit(23)
'''
                    bootstrap = bootstrap.encode('utf-8')
                    server.responses = {MAIN: bootstrap, '/install.ps1': source.replace(RAW, local)
                                        .replace('RELEASE_BOOTSTRAP_HASH', hashlib.sha256(bootstrap).hexdigest()).encode('ascii')}
                    self.assert_windows_prompt(pipeline, env, exchange=(('> 1/3 Stable', ('Down', 'Enter')),
                        ('> 1/3 v1.1.0-beta.2', ('Enter',)), ('Preview selected explicitly', 'answer')))
                    server.responses = {MAIN: BOOTSTRAP}
                else:
                    self.assert_prompt(pipeline, env, release=b'interactive')
                self.assertEqual(server.requests, ['/install.ps1', MAIN] * (2 if os.name == 'nt' else 1))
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

    def test_readme_oneliners_reach_both_intents(self):
        # Serve the actual launchers and a signed fixture. No native service or device is touched.
        module = runpy.run_path(str(ROOT / 'scripts/release-install.py'))
        build_fixture = runpy.run_path(str(ROOT / 'test/usb-package-test.py'))['build_fixture']
        files = runpy.run_path(str(ROOT / 'scripts/package-setup.py'))['FILES']
        with (tempfile.TemporaryDirectory() as folder, FixtureServer(('127.0.0.1', 0), Handler) as server,
              ExitStack() as cleanup):
            Thread(target=server.serve_forever, daemon=True).start()
            cleanup.callback(server.shutdown)
            root = Path(folder)
            archive = root/module['RUNTIME']
            with zipfile.ZipFile(archive,'w') as package:
                for name in files:
                    src = ROOT/name
                    text = src.read_bytes()
                    if src.name == 'setup.mjs':
                        text = text.replace(b'await setup(process.argv.slice(2))', b'''await setup(process.argv.slice(2), {uid:1000,
                          execute:(cmd, args, opts) => {
                            if (!args.includes('-c') && !args.some(arg=>arg.endsWith('install-display.py')))
                              throw Error('unexpected service or device command');
                            return run(cmd, args, opts);
                          }})''')
                    package.writestr(name, text)
            tag = '2.0.0'
            firmware = root/f'CodexUsageDisplay-{tag}-USB-baseline.zip'
            build_fixture(root/'build', 'baseline')
            subprocess.run([sys.executable, ROOT/'scripts/package-display.py', root/'build', firmware], check=True, timeout=20)
            doc = module['manifest_bytes'](tag,hashlib.sha256(archive.read_bytes()).hexdigest(),archive.stat().st_size)
            sign = "const c=require('node:crypto'),k=c.generateKeyPairSync('ec',{namedCurve:'prime256v1'});console.log(JSON.stringify([k.publicKey.export({format:'pem',type:'spki'}),c.sign('sha256',require('node:fs').readFileSync(0),k.privateKey).toString('hex')]))"
            key,sig = json.loads(subprocess.check_output(['node','-e',sign],input=doc))
            data = {module['RUNTIME']:archive.read_bytes(),module['MANIFEST']:doc,module['SIGNATURE']:bytes.fromhex(sig)}
            data[firmware.name] = firmware.read_bytes()
            metadata = dict(tag_name=tag, prerelease=False, draft=False, published_at='fixture',assets=[dict(name=n,size=len(v),digest='sha256:'+hashlib.sha256(v).hexdigest(),state='uploaded') for n,v in data.items()])
            local = f'http://127.0.0.1:{server.server_port}'
            bootstrap = (ROOT/'scripts/release-install.py').read_text(encoding='utf-8')
            bootstrap = bootstrap[:bootstrap.rindex("if __name__ == '__main__':")] + f'''
PUBLIC_KEY=LEGACY_PUBLIC_KEY={key!r}
DOWNLOAD={local!r}
api_json=lambda _: ([{metadata!r}],False)
def owner_directory(create=True):
    home=Path({str(root/'owner')!r})
    if create: home.mkdir(exist_ok=True)
    return home
check_new_host=lambda _: False
if hasattr(os,'getuid'): os.getuid=lambda:1000
sys.exit(main())
'''
            payload = bootstrap.encode('utf-8')
            server.responses = {MAIN:payload, **{f'/{tag}/{n}':v for n,v in data.items()}}
            env = dict(os.environ, NO_PROXY='127.0.0.1', TMPDIR=folder, TEMP=folder, TMP=folder)
            env.pop('PSModulePath', None)
            cases = [('install.sh',['bash','-c',f'curl -fsSL --max-time 30 {local}/install.sh | bash'])] if os.name!='nt' else []
            shells = ['powershell','pwsh'] if os.name=='nt' else ['pwsh']
            cases += [('install.ps1',[shell,'-NoProfile','-Command',f'irm {local}/install.ps1 -UseBasicParsing -TimeoutSec 30 -ErrorAction Stop | iex; exit $LASTEXITCODE']) for shell in shells if shutil.which(shell)]
            terminal = self.assert_windows_prompt if os.name == 'nt' else self.assert_prompt
            esc = ('Esc',) if os.name == 'nt' else b'\x1b'
            enter = ('Enter',) if os.name == 'nt' else b'\r'
            down_enter = ('Down', 'Enter') if os.name == 'nt' else b'\x1b[B\r'
            for name,cmd in cases:
                with self.subTest(launcher=cmd[0]):
                    launcher = (ROOT/name).read_text().replace(RAW,local)
                    server.responses['/'+name]=re.sub(r"(?m)(expected\s*=\s*)'[a-f0-9]{64}'",rf"\g<1>'{hashlib.sha256(payload).hexdigest()}'",launcher).encode('utf-8')
                    assets = [f'/{tag}/{module[n]}' for n in ('MANIFEST','SIGNATURE','RUNTIME')]
                    mode = '> 1/3 Install the companion service only'
                    lan = '> 1/2 Cancel'
                    for label, exchange, downloads in (
                        ('Esc exits before downloads', ((mode, esc),), []),
                        ('service declines LAN without USB', ((mode, enter), (lan, esc)), assets),
                        ('display validates USB ZIP and declines firmware overwrite',
                         ((mode, down_enter), (lan, down_enter), ('Trusted ZIP SHA-256', None),
                          ('  Overwrite the firmware', esc)), [*assets, f'/{tag}/{firmware.name}']),
                    ):
                        server.requests = []
                        terminal(cmd, env, exchange=exchange, code=1)
                        self.assertEqual(server.requests, ['/'+name, MAIN, *downloads])
                        home = root/'owner'
                        if label.startswith('display'):
                            self.assertEqual({entry.name for entry in home.iterdir()}, {'installer.lock'})
                            shutil.rmtree(home)
                        else:
                            self.assertFalse(home.exists())
                        print(f'{cmd[0]}: {label}.', flush=True)
                    result = subprocess.run(cmd, stdin=subprocess.DEVNULL, capture_output=True, env=env, timeout=20)
                    self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
                    self.assertIn(b'--dry-run', result.stderr)
                    self.assertFalse(home.exists())

    def test_guided_usb_console(self):
        build_fixture = runpy.run_path(str(ROOT / 'test/usb-package-test.py'))['build_fixture']
        node = shutil.which('node')
        self.assertIsNotNone(node, 'Node must be on PATH for the guided console test')
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / 'scripts').mkdir()
            (root / 'src').mkdir()
            for name in ('setup.mjs', 'terminal-choice.mjs', 'host-service.mjs', 'activate-install.mjs', 'pair-display.mjs'):
                shutil.copyfile(ROOT / 'scripts' / name, root / 'scripts' / name)
            shutil.copytree(ROOT / 'src', root / 'src', dirs_exist_ok=True)
            flasher = (ROOT / 'scripts/install-display.py').read_text(encoding='utf-8')
            entry = "if __name__ == '__main__':\n    main()"
            self.assertIn(entry, flasher)
            # Keep validation, confirmation and port mapping real; replace only external effects.
            flasher = flasher.replace(entry, '''
import time

def provision(cmd, **kwargs):
    if '-m' in cmd and 'pip' in cmd:
        Path(__file__).with_name('provisioned').touch()
        print('Fixture provision: esptool==4.12.0', flush=True)
        time.sleep(0.15)

port_scans = 0
replug = os.environ.get('FIXTURE_REPLUG') == '1'
missing = os.environ.get('FIXTURE_MISSING') == '1'

def ports(cmd, **kwargs):
    global port_scans
    port_scans += 1
    if missing:
        return b'[]'
    if replug:
        return b'[]' if port_scans < 3 else b'[["COM9", "Replug fixture", "USB", 1, 1]]'
    return json.dumps([['COM5', 'USB JTAG', 'USB', 1, 1],
                       ['COM9', 'USB UART' + (' after refresh' if port_scans > 1 else ''), 'USB', 1, 1]]).encode()

def write_with_progress(cmd, cwd):
    assert cmd[cmd.index('--port') + 1] == 'COM9', cmd
    Path(__file__).with_name('write-boundary').touch()
    print('Fixture flash boundary: COM9 (no device opened)', flush=True)

subprocess.run = provision
subprocess.check_output = ports
windows_usb_devices = set
''' + entry)
            (root / 'scripts/install-display.py').write_text(flasher, encoding='utf-8')
            build, archive = root / 'build', root / 'baseline.zip'
            build_fixture(build, 'baseline')
            subprocess.run([sys.executable, ROOT / 'scripts/package-display.py', build, archive], check=True, timeout=20)
            digest = hashlib.sha256(archive.read_bytes()).hexdigest()
            runtime = root
            if os.name == 'posix':
                # macOS temp paths can go through /var -> /private/var.
                runtime = root / 'alias'
                runtime.symlink_to(root, target_is_directory=True)
            command = [node, str(runtime / 'scripts/setup.mjs'), '--flash-only', '--bundle', str(archive), '--sha256', digest]
            env = dict(os.environ, PATH=str(Path(sys.executable).parent) + os.pathsep + os.environ['PATH'])
            terminal = self.assert_windows_prompt if os.name == 'nt' else self.assert_prompt
            def choose(*keys):
                return keys if os.name == 'nt' else b''.join({'Down': b'\x1b[B', 'Enter': b'\r', 'Esc': b'\x1b'}[key] for key in keys)

            confirm = choose('Down', 'Enter')
            board = ('Overwrite the firmware', confirm)
            port = 'USB UART; USB'
            cases = [
                ('default board cancellation', ((board[0], choose('Enter')),), 1),
                ('no ports', (board, ('No selectable USB ports', None),
                    ('  Scan ports again', choose('Esc')), ('port selection cancelled', None)), 1),
                ('cancel port', (board, (port, choose('Esc')), ('port selection cancelled', None)), 1),
                ('retry and select port', (board, (port, confirm),
                    ('USB UART after refresh', choose(*(('Down',) * 4), 'Enter')),
                    ('Yes, the display started', confirm),
                    ('Firmware installed successfully.', None)), 0),
            ]
            if os.name == 'nt':
                cases.append(('replug from zero ports', (board,
                    ('  Find the display by reconnecting it', ('Down', 'Down', 'Enter')),
                    ('  Start detection', ('Down', 'Enter')),
                    ('Connect the display with a USB data cable now', None),
                    ('Replug fixture; USB) - newly detected', ('Esc',)), ('port selection cancelled', None)), 1))
            if os.name == 'posix':
                cases.append(('EOF', (board, (port, '\x04'),
                                      ('input closed before port selection', None),
                                      ('Terminal input closed before an answer', None)), 1))
            for name, exchange, code in cases:
                with self.subTest(case=name):
                    provisioned, write = (root / 'scripts' / record for record in ('provisioned', 'write-boundary'))
                    provisioned.unlink(missing_ok=True)
                    write.unlink(missing_ok=True)
                    terminal(command, dict(env, FIXTURE_REPLUG=str(int(name == 'replug from zero ports')),
                                           FIXTURE_MISSING=str(int(name == 'no ports'))),
                             exchange=exchange, code=code,
                             hidden=('Fixture provision:', 'Fixture flash boundary:') if code == 0 else ())
                    self.assertEqual(provisioned.exists(), name != 'default board cancellation')
                    self.assertEqual(write.exists(), name == 'retry and select port')
                    print(f'{sys.platform} console USB flow: {name} passed (no hardware)', flush=True)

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
