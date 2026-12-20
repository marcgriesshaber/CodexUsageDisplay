"""Exercise the packaged worker, supervisor and signed installer with a synthetic display.

Only GitHub's HTTPS location/trust key, the owner directory and port are replaced
in the fixture. The device request, IPC restart, archive, crypto, journal and
listener/version checks run for real. No system service or owner credentials.
"""
import hashlib
import hmac
import http.client
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import io
import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile
from threading import Thread
import time
import unittest
import uuid
import zipfile

ROOT = Path(__file__).resolve().parents[1]
NODE = shutil.which('node')
assert NODE is not None, 'Node must be on PATH'
PREDECESSOR = os.environ.get('METER_TEST_CODEX_140_ZIP')
OLD, NEW = ('1.4.0', '1.4.1') if PREDECESSOR else ('2.0.0', '2.0.1')
TOKEN = 'synthetic-companion-test-token-' * 2
TAG_PATH = f'/releases/tags/{NEW}'
ASSETS = ('CodexMeter-Setup.zip', 'companion-manifest.json', 'companion-manifest.sig')
SIGN = "const c=require('node:crypto'),k=c.generateKeyPairSync('ec',{namedCurve:'prime256v1'});console.log(JSON.stringify([k.publicKey.export({format:'pem',type:'spki'}),c.sign('sha256',require('node:fs').readFileSync(0),k.privateKey).toString('hex')]))"


def until(test, seconds=15):
    start = time.monotonic()
    while time.monotonic() - start < seconds:
        try:
            if test():
                return
        except (OSError, http.client.HTTPException, ValueError):
            pass
        time.sleep(.05)
    raise AssertionError('Expected companion state not reached')


def request(host, port, path, headers=None):
    conn = http.client.HTTPConnection(host, port, timeout=1)
    try:
        conn.request('GET', path, headers=headers or {})
        res = conn.getresponse()
        return res.status, json.loads(res.read())
    finally:
        conn.close()


def display_request(host, port, tag, *, valid=True, authenticated=True, nonce=None):
    nonce = nonce or uuid.uuid4().hex
    def proof(data):
        return hmac.digest(TOKEN.encode(), data.encode(), 'sha256').hex()
    auth = proof(f'codex-meter-v2\nrequest\n{nonce}\nGET\n/api/device')
    signature = proof(f'codex-meter-v2\nrelease\n{nonce}\n{tag if valid else OLD}')
    return request(host, port, '/api/device', {
        'X-Meter-Nonce': nonce, 'X-Meter-Release': tag, 'X-Meter-Release-Proof': signature,
        'Authorization': f'Meter-HMAC {auth if authenticated else "0" * 64}',
    })[0]


class SyncTest(unittest.TestCase):
    def run_sync(self, outcome):
        with tempfile.TemporaryDirectory(prefix='companion sync ') as tmp:
            home = Path(tmp)
            if artifact := os.environ.get('METER_TEST_SETUP_ZIP'):
                package = Path(artifact).read_bytes()
            else:
                buf = io.BytesIO()
                with zipfile.ZipFile(buf, 'w') as archive:
                    for entry in [*ROOT.glob('src/*.mjs'), *ROOT.glob('scripts/*.mjs'), ROOT/'scripts/release-install.py']:
                        archive.write(entry, entry.relative_to(ROOT).as_posix())
                package = buf.getvalue()
            slot = home/'slot-anchor'
            anchor = Path(PREDECESSOR).read_bytes() if PREDECESSOR else package
            if PREDECESSOR:
                self.assertEqual(hashlib.sha256(anchor).hexdigest(),
                                 'c0409b99a8d13030268465fb2ae9b1ab8cb046aad6aebc3640b1655726fe54cc')
            with zipfile.ZipFile(io.BytesIO(anchor)) as installed:
                installed.extractall(slot)
            with zipfile.ZipFile(io.BytesIO(package)) as archive:
                candidate = io.BytesIO()
                with zipfile.ZipFile(candidate, 'w') as out:
                    for name in archive.namelist():
                        body = archive.read(name)
                        if name == 'src/daemon.mjs' and outcome == 'rollback':
                            out.writestr('src/fixture-loader.mjs', body)
                            body = b"process.env.METER_COMPANION_RELEASE = '9.9.9'; await import('./fixture-loader.mjs');\n"
                        out.writestr(name, body)
            bytez = candidate.getvalue()
            digest = lambda data: hashlib.sha256(data).hexdigest()
            manifest = (json.dumps(dict(schema=1, repo='marcgriesshaber/CodexUsageDisplay', tag=NEW, asset=ASSETS[0],
                size=len(bytez), sha256=digest(bytez)), sort_keys=True, separators=(',', ':')) + '\n').encode()
            key, signature = json.loads(subprocess.check_output([NODE, '-e', SIGN], input=manifest))
            if outcome == 'bad-signature':
                signature = '00' * (len(signature) // 2)
            assets = dict(zip(ASSETS, (bytez, manifest, bytes.fromhex(signature))))
            payloads = {f'/downloads/{NEW}/{name}': data for name, data in assets.items()}
            payloads[TAG_PATH] = json.dumps(dict(tag_name=NEW, prerelease=False, draft=False, published_at='fixture',
                assets=[dict(name=n,state='uploaded',size=len(v),digest='sha256:'+digest(v)) for n,v in assets.items()])).encode()
            calls = []
            class Handler(BaseHTTPRequestHandler):
                def do_GET(self):
                    calls.append(self.path)
                    body = payloads.get(self.path)
                    if body is None:
                        self.send_error(404)
                        return
                    self.send_response(200)
                    self.send_header('Content-Length', str(len(body)))
                    self.end_headers()
                    self.wfile.write(body)
                def log_message(self, format, *args): pass
            with ThreadingHTTPServer(('127.0.0.1', 0), Handler) as httpd:
                thread = Thread(target=httpd.serve_forever, daemon=True)
                thread.start()
                try:
                    self.exercise(home, slot, httpd.server_port, key, calls, outcome)
                finally:
                    httpd.shutdown()
                    thread.join()

    def exercise(self, home, slot, mirror, key, calls, outcome):
        with socket.socket() as sock:
            sock.bind(('127.0.0.1', 0))
            port = sock.getsockname()[1]
        # UDP connect chooses the local IPv4 address without sending a datagram.
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
            sock.connect(('192.0.2.1', 9))
            lan = sock.getsockname()[0]
        bootstrap = slot/'scripts/release-install.py'
        source = bootstrap.read_text(encoding='utf-8')
        # Route only the transport to the fixture. Keep both versions' real URL checks.
        fixture = f'''
_open = urlopen
def urlopen(request, timeout):
    url = request.full_url if isinstance(request, Request) else request
    for prefix, route in ((API, '/releases'), (DOWNLOAD, '/downloads')):
        if url.startswith(prefix + '/'):
            return _open('http://127.0.0.1:{mirror}' + route + url[len(prefix):], timeout=timeout)
    raise AssertionError('Unexpected URL in companion sync fixture')
'''
        source = source.replace("if __name__ == '__main__':", fixture + "\nif __name__ == '__main__':")
        source = source.replace('port=8787', f'port={port}').replace('seconds=15', 'seconds=2')
        # The service remains a foreground child of this test, so no user manager is touched.
        source = source.replace("if __name__ == '__main__':", f"PUBLIC_KEY = {key!r}\nowner_directory = lambda create=True: Path({str(home)!r})\nif __name__ == '__main__':")
        source = source.replace("if managed and os.name != 'nt' and os.getuid() == 0:", "if False:")
        bootstrap.write_text(source, encoding='utf-8')
        state = home/'current.json'
        record = dict(tag=OLD, anchor=slot.name, slot=slot.name, digest='old', python=sys.executable)
        state.write_text(json.dumps(record), encoding='ascii')
        (slot/'.managed').touch()
        (home/'host.json').write_text(json.dumps(dict(v=1,hostId='sync-test',pairingToken=TOKEN)), encoding='ascii')
        env = dict(PATH=str(home), HOME=str(home), USERPROFILE=str(home), METER_STATE_DIR=str(home),
                   CODEX_EXECUTABLE=str(home/'missing'), CLAUDE_EXECUTABLE=str(home/'missing'))
        for name in ('SystemRoot','COMSPEC','WINDIR','TEMP','TMP'):
            if name in os.environ: env[name] = os.environ[name]
        logs = home/'service.log'
        with logs.open('w') as output:
            process = subprocess.Popen([NODE, slot/'scripts/companion-entry.mjs', '--owner-auth-only', '--transport=wifi',
                '--bind=0.0.0.0', f'--port={port}'], cwd=home, env=env, stdout=output, stderr=output)
            try:
                health = lambda: request('127.0.0.1', port, '/healthz')[1]
                until(lambda: health().get('release') == OLD)
                until(lambda: health().get('autoUpdate') is True)
                self.assertTrue(health()['managed'])
                self.assertNotIn('installation', request(lan, port, '/healthz')[1])
                nonce = uuid.uuid4().hex
                self.assertIn(display_request(lan, port, NEW, valid=False, nonce=nonce), (200, 503))
                self.assertEqual(display_request(lan, port, NEW, nonce=nonce), 401)  # consumed quota nonce
                self.assertEqual(display_request(lan, port, NEW, authenticated=False), 401)
                self.assertIn(display_request('127.0.0.1', port, NEW), (200, 503))
                self.assertIn(display_request(lan, port, '1.3.9'), (200, 503))
                time.sleep(.3)
                self.assertEqual(calls, [])
                self.assertIn(display_request(lan, port, NEW), (200, 503))
                until(lambda: bool(calls))
                self.assertEqual(calls[0], TAG_PATH)
                if outcome == 'updated':
                    until(lambda: json.loads(state.read_bytes()).get('tag') == NEW and health().get('release') == NEW)
                    until(lambda: health().get('updateState') == 'current')
                    self.assertTrue(health()['lastUpdate'])
                else:
                    phrase = 'Rollback verified' if outcome == 'rollback' else 'Invalid companion release signature'
                    until(lambda: phrase in logs.read_text(errors='replace'))
                    self.assertEqual(json.loads(state.read_bytes()), record)
                    self.assertEqual(health().get('release'), OLD)
                self.assertIn(display_request(lan, port, NEW), (200, 503))  # same pairing still works
                self.assertEqual(health()['transport']['wifi'], 'listening')
                self.assertIsNone(process.poll(), 'Native supervisor must not restart during activation')
                self.assertEqual(calls.count(TAG_PATH), 1)
            except BaseException:
                print(logs.read_text(errors='replace'), file=sys.stderr)
                raise
            finally:
                process.terminate()
                try:
                    process.wait(timeout=12)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait(timeout=5)
                    raise
                until(lambda: not self.listening(port), seconds=10)

    @staticmethod
    def listening(port):
        try:
            with socket.create_connection(('127.0.0.1', port), timeout=.2):
                return True
        except OSError:
            return False

    def test_exact_authenticated_device_target(self): self.run_sync('updated')
    def test_bad_signature_keeps_live_release(self): self.run_sync('bad-signature')
    def test_wrong_running_release_rolls_back(self): self.run_sync('rollback')


if __name__ == '__main__':
    unittest.main()
