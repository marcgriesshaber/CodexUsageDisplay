import contextlib
from email.message import Message
import hashlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import importlib.util
import io
import json
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys
import tempfile
from threading import Thread
from types import SimpleNamespace
import unittest
from unittest.mock import patch
from urllib.error import HTTPError, URLError
from urllib.request import Request
from urllib.response import addinfourl
import zipfile

ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location('release_install', ROOT / 'scripts/release-install.py')
assert SPEC is not None and SPEC.loader is not None
installer = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(installer)
TAG = 'v0.1.0-beta.3'
FIRMWARE = f'CodexUsageDisplay-{TAG}-USB-preview.zip'


def asset(name, data):
    return dict(name=name, state='uploaded', digest='sha256:' + hashlib.sha256(data).hexdigest(), size=len(data))


def release(tag=TAG, assets=(), **options):
    assets = list(assets)
    if any(item['name'] == installer.RUNTIME for item in assets):
        assets.extend(dict(asset(name, b'fixture'), id=index) for index, name in enumerate((installer.MANIFEST, installer.SIGNATURE), 201))
    return dict(dict(tag_name=tag, assets=assets, published_at='2026-11-28T12:00:00Z',
                     draft=False, prerelease=True), **options)


def compatible(tag, **options):
    return release(tag, [asset(installer.RUNTIME, b'runtime'),
                         asset(f'CodexUsageDisplay-{tag}-USB-baseline.zip', b'firmware')], **options)


def zip_bytes(*entries):
    buffer = io.BytesIO()
    with zipfile.ZipFile(buffer, 'w', zipfile.ZIP_DEFLATED) as archive:
        for name, data in entries:
            archive.writestr(name, data)
    return buffer.getvalue()


class ReleaseInstallTest(unittest.TestCase):
    def test_rename_redirects_preserve_exact_resource_and_strip_cdn_auth(self):
        redirects = installer.ReleaseRedirects()
        for suffix, accept in (('/releases/tags/v1.4.0', 'application/vnd.github+json'),
                               ('/tags?per_page=100&page=2', 'application/vnd.github+json'),
                               ('/releases/assets/123', 'application/octet-stream')):
            request = installer.api_request(installer.REPO_API + suffix, accept, 'fixture_token')
            for root in (installer.REPO_API, installer.IMMUTABLE_API):
                redirected = redirects.redirect_request(request, None, 301, '', Message(), root + suffix)
                self.assertEqual(redirected.full_url, root + suffix)
                self.assertEqual(redirected.get_header('Authorization'), 'Bearer fixture_token')
                if accept == 'application/octet-stream':
                    cdn = redirects.redirect_request(redirected, None, 302, '', Message(),
                                                    'https://release-assets.githubusercontent.com/fixture')
                    self.assertFalse(cdn.has_header('Authorization'))
        suffix = '/v1.4.0/CodexMeter-Setup.zip'
        request = Request(installer.DOWNLOAD + suffix)
        legacy = f'https://github.com/{installer.SIGNED_REPO}/releases/download' + suffix
        with self.assertRaises(ValueError):
            redirects.redirect_request(request, None, 301, '', Message(), legacy)
        for bad in (installer.SIGNED_REPO, 'marcgriesshaber/Glancivo-evil', 'evil/Glancivo',
                    'marcgriesshaber/glancivo', 'marcgriesshaber/Glancivo.evil'):
            target = f'https://api.github.com/repos/{bad}/releases/tags/v1.4.0'
            with self.subTest(target=target), self.assertRaises(ValueError):
                redirects.redirect_request(installer.api_request(installer.API + '/tags/v1.4.0',
                                           'application/vnd.github+json', 'fixture_token'),
                                           None, 301, '', Message(), target)
            with self.assertRaises(ValueError):
                installer.api_request(target, 'application/vnd.github+json', 'fixture_token')
        for target in (installer.IMMUTABLE_API + '/releases/tags/v1.4.1',
                       installer.IMMUTABLE_API + '/releases/tags/v1.4.0#fragment',
                       'https://api.github.com.evil/repos/marcgriesshaber/Glancivo'):
            with self.assertRaises(ValueError):
                redirects.redirect_request(Request(installer.API + '/tags/v1.4.0'), None, 301, '', Message(), target)

    def test_missing_alias_exact_tag_and_companion_discovery(self):
        metadata = compatible('v1.4.0', prerelease=False)
        for suffix in ('/releases/tags/v1.4.0', '/releases/latest', '/tags?per_page=100&page=1'):
            for failure in (HTTPError(installer.REPO_API + suffix, 404, 'missing alias', {}, None),
                            URLError('offline')):
                response = addinfourl(io.BytesIO(json.dumps(metadata).encode()), Message(), '', 200)
                with patch.object(installer, 'urlopen', side_effect=[failure, response]) as fetch:
                    result, _ = installer.github_json(installer.REPO_API + suffix, 'fixture_token')
                self.assertEqual(result, metadata)
                retried = fetch.call_args_list[1].args[0]
                self.assertEqual(fetch.call_args_list[0].args[0].full_url, 'https://api.github.com/repos/marcgriesshaber/Glancivo' + suffix)
                self.assertEqual(retried.full_url, installer.IMMUTABLE_API + suffix)
                self.assertEqual(retried.get_header('Authorization'), 'Bearer fixture_token')
        args = SimpleNamespace(version='v1.4.0', skip_flash=True, preview=False)
        response = addinfourl(io.BytesIO(json.dumps(metadata).encode()), Message(), '', 200)
        with patch.object(installer, 'urlopen', side_effect=[URLError('alias missing'), response]):
            self.assertEqual(installer.select_release(args, False)[0], 'v1.4.0')

    def test_rename_download_fallback_never_retries_validation(self):
        payload = b'fixture runtime'
        descriptor = installer.release_asset(release(assets=[asset(installer.RUNTIME, payload)]), installer.RUNTIME)
        with tempfile.TemporaryDirectory() as folder:
            with patch.object(installer, 'urlopen', side_effect=URLError('offline')) as fetch, self.assertRaises(URLError):
                installer.download('v1.4.0', descriptor, Path(folder))
            self.assertEqual(fetch.call_count, 1)
            self.assertEqual(fetch.call_args.args[0],
                             f'https://github.com/marcgriesshaber/Glancivo/releases/download/v1.4.0/{installer.RUNTIME}')
        for failure in (ValueError('invalid signature'), HTTPError(installer.API, 403, 'denied', {}, None)):
            with patch.object(installer, 'urlopen', side_effect=failure) as fetch, self.assertRaises((ValueError, HTTPError)):
                installer.github_json(installer.API + '/latest')
            self.assertEqual(fetch.call_count, 1)
        with tempfile.TemporaryDirectory() as folder:
            with patch.object(installer, 'urlopen', return_value=io.BytesIO(b'bad')) as fetch, self.assertRaises(ValueError):
                installer.download('v1.4.0', descriptor, Path(folder))
            self.assertEqual(fetch.call_count, 1)
        self.assertEqual(json.loads(installer.manifest_bytes('v1.4.0', '0' * 64, 123))['repo'],
                         'marcgriesshaber/CodexUsageDisplay')

    def test_renamed_legacy_signature_keeps_epoch_and_never_falls_back(self):
        # Exercise rename transport and the existing verifier without creating keys.
        for tag in ('v1.2.3', 'v1.4.0'):
            data = b'legacy runtime fixture'
            digest = hashlib.sha256(data).hexdigest()
            payloads = {installer.RUNTIME: data, installer.MANIFEST: installer.manifest_bytes(tag, digest, len(data)),
                        installer.SIGNATURE: b'fixture signature'}
            assets = tuple(installer.release_asset(release(assets=[asset(n, v)]), n)
                           for n, v in payloads.items())
            for valid in (True, False):
                def fetch(url, **kwargs):
                    prefix = f'https://github.com/marcgriesshaber/Glancivo/releases/download/{tag}/'
                    self.assertTrue(url.startswith(prefix))
                    return io.BytesIO(payloads[url[len(prefix):]])
                with tempfile.TemporaryDirectory() as folder, patch.object(installer, 'urlopen', side_effect=fetch) as network:
                    with patch.object(installer.subprocess, 'run', return_value=SimpleNamespace(returncode=0 if valid else 1)) as verify:
                        if valid:
                            self.assertEqual(installer.verify_runtime('node', tag, assets, Path(folder), None).read_bytes(), data)
                        else:
                            with self.assertRaisesRegex(ValueError, 'Invalid companion release signature'):
                                installer.verify_runtime('node', tag, assets, Path(folder), None)
                    self.assertEqual(verify.call_count, 1)
                    self.assertEqual(verify.call_args.args[0][-2],
                                     installer.LEGACY_PUBLIC_KEY if tag == 'v1.2.3' else installer.PUBLIC_KEY)
                    self.assertEqual(network.call_count, 3 if valid else 2)

    def test_existing_owner_companion_without_install_record_is_reused_without_quota(self):
        identity = dict(v=1, hostId='fixture-owner', pairingToken='fixture_' * 6)
        peer = dict(identity, v=2, auth='hmac-sha256', devicePath='/api/device')
        health: dict = dict(v=1, release=None, transport=dict(mode='wifi', wifi='listening', ble='disabled'))
        usage: dict = dict(service=dict(ownerAuthOnly=True, transports=dict(wifi=dict(bind='0.0.0.0'))), accounts=[])
        class Handler(BaseHTTPRequestHandler):
            def log_message(self, format, *args): pass
            def do_GET(self):
                status, payload = {'/api/host': (200, peer), '/healthz': (503, health), '/api/usage': (503, usage)}[self.path]
                self.send_response(status)
                self.end_headers()
                self.wfile.write(json.dumps(payload).encode())
        with tempfile.TemporaryDirectory() as tmp, ThreadingHTTPServer(('127.0.0.1', 0), Handler) as server:
            Thread(target=server.serve_forever, daemon=True).start()
            try:
                record = Path(tmp) / 'host.json'
                saved = json.dumps(identity).encode()
                record.write_bytes(saved)
                home = Path(tmp) / 'unmanaged'
                check = installer.check_new_host
                with (patch.dict(os.environ, METER_STATE_DIR=tmp), patch.object(installer, 'owner_directory', return_value=home),
                      patch.object(installer, 'check_new_host', side_effect=lambda h: check(h, server.server_port)),
                      patch.object(installer, 'select_release', side_effect=AssertionError('unexpected download')),
                      patch.object(sys.stdin, 'isatty', return_value=True), patch.object(sys.stdout, 'isatty', return_value=True),
                      patch.object(sys.stderr, 'isatty', return_value=True), patch.object(os, 'getuid', return_value=1000, create=True)):
                    self.assertEqual(installer.main(['--service-only']), 0)
                    for version in [None, '1.2.7']:
                        health['release'] = version
                        self.assertEqual(check(home, server.server_port), version or 'unversioned')
                    usage['service']['ownerAuthOnly'] = False
                    self.assertIsNone(installer.external_companion(home, server.server_port))
                    self.assertTrue(installer.external_companion(home, server.server_port, identity=True, standalone=True))
                    peer['pairingToken'] = 'another_' * 6
                    self.assertIsNone(installer.external_companion(home, server.server_port, identity=True, standalone=True))
                    usage['service']['ownerAuthOnly'] = True
                    with self.assertRaisesRegex(ValueError, 'unverified listener'):
                        check(home, server.server_port)
                    self.assertEqual(record.read_bytes(), saved)
                    self.assertFalse(home.exists())
            finally:
                server.shutdown()

    def test_windows_loopback_timeout_requires_exclusive_bind_before_installation(self):
        with (patch.object(installer, 'WINDOWS', True),
              patch.object(installer, 'read_state', return_value=None),
              patch.object(installer.http.client, 'HTTPConnection') as connection,
              patch.object(installer.socket, 'SO_EXCLUSIVEADDRUSE', 1, create=True),
              patch.object(installer.socket, 'socket') as create_socket):
            connection.return_value.connect.side_effect = TimeoutError
            probe = create_socket.return_value.__enter__.return_value
            self.assertFalse(installer.check_new_host(Path('fixture')))
            probe.setsockopt.assert_called_once_with(installer.socket.SOL_SOCKET, 1, 1)
            probe.bind.assert_called_once_with(('0.0.0.0', 8787))
            probe.bind.side_effect = OSError('port already in use')
            with self.assertRaisesRegex(ValueError, 'local service check on TCP 8787'):
                installer.check_new_host(Path('fixture'))
            self.assertEqual(connection.return_value.close.call_count, 2)

    def test_stable_packager_accepts_bare_and_legacy_tags(self):
        script = ROOT / 'scripts/package-stable-release.sh'
        for tag, valid in [('1.1.0', True), ('v1.0.0', True), ('01.1.0', False), ('1.1.0-rc.1', False)]:
            with self.subTest(tag=tag), tempfile.TemporaryDirectory() as tmp:
                bash = Path(shutil.which('git')).resolve().parents[1] / 'bin/bash.exe' if os.name == 'nt' else 'bash'
                # Stop at the next guard (missing key), before any network or build.
                result = subprocess.run([bash, str(script), 'owner/repo', tag, 'absent/key', 'out'],
                                        cwd=tmp, capture_output=True, text=True)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn('absent/key' if valid else 'Expected a stable version tag', result.stderr)

    def test_setup_release_step_stays_on_firmware_snapshot(self):
        # Execute the actual release step after moving HEAD in a disposable clone.
        with tempfile.TemporaryDirectory() as tmp:
            repo = Path(tmp) / 'repo'
            subprocess.run(['git', 'clone', '-q', '--local', str(ROOT), str(repo)], check=True)
            git = lambda *args: subprocess.check_output(['git', '-C', str(repo), *args])
            work = repo / 'work'
            (work / 'src/scripts').mkdir(parents=True)
            packager = Path('scripts/package-setup.py')
            shutil.copyfile(ROOT / packager, work / 'src' / packager)
            sha = git('rev-parse', 'HEAD').decode().strip()
            expected = git('show', sha + ':LICENSE')
            (repo / 'LICENSE').write_text('different revision\n')
            git('-c', 'user.name=Test', '-c', 'user.email=test@example.invalid',
                'commit', '-qam', 'Move HEAD during firmware build')
            (repo / packager).write_text('raise RuntimeError("wrong packager source")')
            step, = [line for line in (ROOT / 'scripts/package-stable-release.sh').read_text().splitlines()
                     if 'scripts/package-setup.py' in line]
            # Windows' system bash.exe starts WSL; the release tool uses Git Bash.
            bash = Path(shutil.which('git')).resolve().parents[1] / 'bin/bash.exe' if os.name == 'nt' else 'bash'
            subprocess.run([bash, '-ec', step], cwd=repo, check=True, env={**os.environ,
                'work': 'work', 'sha': sha, 'python': sys.executable.replace('\\', '/')})
            with zipfile.ZipFile(work / 'setup/CodexMeter-Setup.zip') as archive:
                self.assertEqual(expected, archive.read('LICENSE'))

    def test_interactive_menu_filters_and_sorts_across_pages(self):
        older = compatible('v0.1.0', prerelease=False, published_at='2026-11-30T12:00:00Z')
        latest = compatible('v0.2.0', prerelease=False)
        preview = compatible(TAG, published_at='2026-11-29T12:00:00Z')
        draft = compatible('hidden-draft', prerelease=False, draft=True)
        unpublished = compatible('hidden-unpublished', prerelease=False, published_at=None)
        incomplete = release('hidden-incomplete', [asset(installer.RUNTIME, b'runtime')], prerelease=False)
        invalid = release('hidden-digest', [asset(installer.RUNTIME, b'runtime'),
                                            dict(asset('CodexUsageDisplay-hidden-digest-USB-baseline.zip', b'fw'), digest=None)],
                          prerelease=False)
        args = SimpleNamespace(preview=False, version=None, skip_flash=False)
        for answers, expected in ((['preview', 'latest'], TAG), (['', ''], 'v0.2.0'), (['stable', '99', '2'], 'v0.1.0')):
            pages = []
            for group, page, relation in (([older, preview, draft, unpublished, incomplete, invalid], 2, 'next'),
                                          ([latest], 1, 'prev'),
                                          ([{'name': 'v0.1.0-beta.9'}, {'name': 'not-a-version'}], 2, 'next'),
                                          ([{'name': 'v0.1.0-beta.10'}, {'name': 'v0.2.0'}], 1, 'prev')):
                headers = Message()
                headers['Link'] = f'<{installer.API}?per_page=100&page={page}>; rel="{relation}"'
                pages.append(addinfourl(io.BytesIO(json.dumps(group).encode()), headers, installer.API))
            with (patch.object(installer, 'urlopen', side_effect=pages) as api,
                  patch.object(installer, 'WINDOWS', False),
                  patch('builtins.input', side_effect=answers) as prompt,
                  contextlib.redirect_stdout(io.StringIO()) as out, contextlib.redirect_stderr(io.StringIO()) as err):
                tag, _, firmware = installer.select_release(args, interactive=True)
            self.assertEqual(tag, expected)
            self.assertEqual(firmware[0], f'CodexUsageDisplay-{expected}-USB-baseline.zip')
            self.assertEqual([call.args[0].full_url for call in api.call_args_list],
                             [f'{endpoint}?per_page=100&page={page}'
                              for endpoint in (installer.API, f'{installer.REPO_API}/tags') for page in (1, 2)])
            self.assertIn(f'Preview (latest installable: {TAG})', out.getvalue())
            self.assertIn('Latest tag: v0.1.0-beta.10 (not publicly installable in this mode)', out.getvalue())
            self.assertIn('Stable (latest installable: v0.2.0) [default]', out.getvalue())
            listed = out.getvalue().split('Compatible releases (newest first):\n')[1].splitlines()
            self.assertEqual(listed, [f'  1. {TAG} (preview) [Latest installable]'] if expected == TAG
                             else ['  1. v0.2.0 (stable) [Latest installable]', '  2. v0.1.0 (stable)'])
            self.assertEqual(prompt.call_count, len(answers))
            self.assertEqual(bool(err.getvalue()), len(answers) > 2)

    def test_defaults_to_highest_installable_stable_without_menu(self):
        releases = [compatible('v1.0.0', prerelease=False, published_at='2026-12-01T12:00:00Z'),
                    compatible('v2.0.0-beta.1'), compatible('v1.1.0', prerelease=False),
                    release('v3.0.0', prerelease=False),
                    release('v1.2.0', [asset(installer.RUNTIME, b'signed')], prerelease=False)]
        for flags, version in (([], 'v1.1.0'), (['--service-only'], 'v1.2.0')):
            with (patch.object(installer, 'api_json', return_value=(releases, False)),
                  patch.object(installer, 'github_json') as tags,
                  patch.object(installer, 'verify_runtime', side_effect=ValueError('fixture')) as verify):
                self.assertEqual(installer.main(['--dry-run', *flags]), 1)
                self.assertEqual(verify.call_args.args[1], version)
                tags.assert_not_called()

    def test_windows_only_preview_requires_explicit_selection(self):
        args = SimpleNamespace(preview=False, version=None, skip_flash=False)
        for keys, expected in (['\r'], None), (['\xe0', 'P', '\r', '\r'], TAG), (['\x1b'], None):
            with (patch.object(installer, 'api_json', return_value=([compatible(TAG)], False)),
                  patch.object(installer, 'github_json', return_value=([], False)),
                  patch.object(installer, 'WINDOWS', True),
                  patch.dict(sys.modules, msvcrt=SimpleNamespace(getwch=iter(keys).__next__)),
                  contextlib.redirect_stdout(io.StringIO())):
                if expected:
                    self.assertEqual(installer.select_release(args, interactive=True)[0], expected)
                else:
                    with self.assertRaisesRegex(ValueError, 'abgebrochen'):
                        installer.select_release(args, interactive=True)

    def test_selects_ota_usb_package_for_stable_release(self):
        tag = 'v1.1.0'
        metadata = compatible(tag, prerelease=False)
        ota = f'CodexUsageDisplay-{tag}-USB-ota.zip'
        metadata['assets'].append(asset(ota, b'ota firmware'))
        args = SimpleNamespace(preview=False, version=tag, skip_flash=False)
        with patch.object(installer, 'api_json', return_value=(metadata, False)):
            _, _, firmware = installer.select_release(args, interactive=False)
        self.assertEqual(firmware[0], ota)

    def test_noninteractive_default_and_preview_opt_in(self):
        stable = compatible('v0.2.0', prerelease=False)
        preview = compatible(TAG, published_at='2026-11-29T12:00:00Z')
        tie = compatible('v0.1.0', prerelease=False)
        for releases in ([tie, preview, stable], [stable, tie, preview]):
            with (patch.object(installer, 'api_json', return_value=(releases, False)),
                  patch('builtins.input') as prompt):
                for opt_in, expected in ((False, 'v0.2.0'), (True, TAG)):
                    args = SimpleNamespace(preview=opt_in, version=None, skip_flash=False)
                    self.assertEqual(installer.select_release(args, interactive=False)[0], expected)
                prompt.assert_not_called()

    def test_empty_channel_is_actionable_and_does_not_fall_back(self):
        for releases, flags, message in (([compatible(TAG)], [], r'No compatible stable release.*--preview'),
                                         ([release(draft=True), release(published_at=None)], ['--preview'],
                                          r'No compatible published release.*CodexMeter-Setup.zip')):
            with (patch.object(installer, 'api_json', return_value=(releases, False)),
                  patch.object(installer, 'download') as download, contextlib.redirect_stderr(io.StringIO()) as err):
                self.assertEqual(installer.main(['--dry-run', *flags]), 1)
            self.assertRegex(err.getvalue(), message)
            download.assert_not_called()

    def test_exact_tag_lookup_never_prompts_or_falls_back(self):
        tag = 'v0.1.0+build'
        metadata = compatible(tag, prerelease=False)
        args = SimpleNamespace(preview=False, version=tag, skip_flash=False)
        with (patch.object(installer, 'api_json', return_value=(metadata, False)) as api,
              patch('builtins.input') as prompt):
            self.assertEqual(installer.select_release(args, interactive=True)[0], tag)
            api.assert_called_once_with('/tags/v0.1.0%2Bbuild')
            prompt.assert_not_called()

    def test_exact_tag_errors_do_not_download_or_fall_back(self):
        not_found = HTTPError('', 404, '', Message(), None)
        for metadata, hint in ((not_found, 'Check the exact GitHub release tag'),
                               ((compatible('v0.2.0'), False), 'did not return the exact release tag'),
                               ((compatible(TAG, draft=True), False), 'not published'),
                               ((compatible(TAG), False), '--preview'),
                               ((release(prerelease=False), False), 'missing CodexUsageDisplay')):
            with (patch.object(installer, 'api_json', side_effect=[metadata]) as api,
                  patch.object(installer, 'download') as download, patch('builtins.input') as prompt,
                  contextlib.redirect_stderr(io.StringIO()) as err):
                self.assertEqual(installer.main(['--dry-run', '--version', TAG]), 1)
            self.assertIn(hint, err.getvalue())
            api.assert_called_once_with(f'/tags/{TAG}')
            download.assert_not_called()
            prompt.assert_not_called()

    def test_eof_cancels_without_installing_default(self):
        with (patch.object(installer, 'api_json', return_value=([compatible(TAG)], False)),
              patch.object(installer, 'github_json', return_value=([], False)),
              patch.object(installer, 'WINDOWS', False),
              patch('builtins.input', side_effect=EOFError), contextlib.redirect_stdout(io.StringIO())):
            args = SimpleNamespace(preview=True, version=None, skip_flash=False)
            with self.assertRaisesRegex(ValueError, 'No release choice received.*--version'):
                installer.select_release(args, interactive=True)

    def test_tags_are_shown_even_when_nothing_can_be_installed(self):
        with (patch.object(installer, 'api_json', return_value=([], False)),
              patch.object(installer, 'github_json', return_value=([{'name': TAG}], False)),
              patch('builtins.input') as prompt, contextlib.redirect_stdout(io.StringIO()) as out):
            args = SimpleNamespace(preview=False, version=None, skip_flash=False)
            with self.assertRaisesRegex(ValueError, 'No compatible published release'):
                installer.select_release(args, interactive=True)
            self.assertIn(f'Latest tag: {TAG} (not publicly installable in this mode)', out.getvalue())
            prompt.assert_not_called()

    def test_draft_requires_exact_tag_and_verified_metadata(self):
        args = SimpleNamespace(version=TAG, skip_flash=True)
        token = 'example_token'
        setup = dict(asset(installer.RUNTIME, b'good'), id=123)
        draft = release(assets=[setup], draft=True, published_at=None)
        with patch.object(installer, 'github_json', side_effect=[([compatible('v1.0.0')], True), ([draft], False)]) as metadata:
            tag, runtime, _ = installer.select_draft(args, token)
            self.assertEqual(tag, TAG)
            self.assertEqual([call.args for call in metadata.call_args_list],
                             [(f'{installer.API}?per_page=100&page={page}', token) for page in (1, 2)])
        for result, message in (([], 'No unique release'), ([draft, draft], 'No unique release'),
                                ([dict(draft, draft=False)], 'not a draft'),
                                ([dict(draft, assets=[dict(setup, id=None)])], 'valid asset ID'),
                                ([dict(draft, assets=[dict(setup, digest=None)])], 'valid SHA-256')):
            with patch.object(installer, 'github_json', return_value=(result, False)), self.assertRaisesRegex(ValueError, message):
                installer.select_draft(args, token)
        with (patch.object(installer, 'gh_token') as auth, contextlib.redirect_stderr(io.StringIO()),
              self.assertRaises(SystemExit) as error):
            installer.main(['--draft', '--dry-run'])
        self.assertEqual(error.exception.code, 2)
        auth.assert_not_called()

        with (tempfile.TemporaryDirectory() as folder,
              patch.object(installer, 'urlopen', return_value=io.BytesIO(b'evil')) as fetch,
              self.assertRaisesRegex(ValueError, 'SHA-256')):
            installer.download(TAG, runtime[0], Path(folder), token)
        request = fetch.call_args.args[0]
        self.assertEqual(request.full_url, f'{installer.API}/assets/123')
        self.assertEqual(request.get_header('Authorization'), f'Bearer {token}')
        redirects = installer.ReleaseRedirects()
        cdn = 'https://release-assets.githubusercontent.com/example'
        self.assertFalse(redirects.redirect_request(request, None, 302, '', Message(), cdn).has_header('Authorization'))
        with self.assertRaisesRegex(ValueError, 'Unexpected GitHub release redirect'):
            redirects.redirect_request(request, None, 302, '', Message(), 'https://example.org/')

    def test_companion_draft_update_is_exact_interactive_and_does_not_inherit_auth(self):
        with (patch.dict(os.environ, {'GH_TOKEN': 'example_token'}),
              patch.object(installer, 'gh_token', return_value='example_token') as auth,
              patch.object(installer, 'run') as run,
              patch.object(sys.stdin, 'isatty', return_value=False),
              contextlib.redirect_stderr(io.StringIO())):
            flags = ['--draft', '--version', '1.2.4', '--update-companion']
            for args in (flags, flags + ['--supervised-update', str(Path(sys.executable).absolute())]):
                with self.assertRaises(SystemExit) as error:
                    installer.main(args)
                self.assertEqual(error.exception.code, 2)
            auth.assert_not_called()
            run.assert_not_called()
            def execute(args, token):
                self.assertTrue(args.draft and args.skip_flash and args.update_companion)
                self.assertEqual(args.version, '1.2.4')
                self.assertEqual(token, 'example_token')
                self.assertNotIn('GH_TOKEN', os.environ)
                return 0
            run.side_effect = execute
            self.assertEqual(installer.main(flags + ['--dry-run']), 0)
            auth.assert_called_once()
            self.assertEqual(os.environ['GH_TOKEN'], 'example_token')

    def test_no_protected_or_wrong_tag_fallback(self):
        assets = [asset(f'CodexUsageDisplay-{TAG}-USB-provisioning.zip', b'p'),
                  asset('CodexUsageDisplay-v0.0.1-USB-preview.zip', b'p'),
                  asset(FIRMWARE + '.sha256', b'p')]
        with (patch.object(installer, 'api_json', return_value=(release(assets=assets), False)),
              patch.object(installer, 'urlopen') as network, contextlib.redirect_stderr(io.StringIO()) as errors):
            self.assertEqual(installer.main(['--preview', '--dry-run', f'--version={TAG}']), 1)
        self.assertIn(f'USB-baseline.zip or {FIRMWARE}', errors.getvalue())
        self.assertIn('USB-ota.zip', errors.getvalue())
        network.assert_not_called()

    def test_redirects_cannot_replace_repo_metadata_or_downgrade_downloads(self):
        redirects = installer.ReleaseRedirects()
        url = f'{installer.DOWNLOAD}/{TAG}/{FIRMWARE}'
        cdn = 'https://release-assets.githubusercontent.com/example'
        for source, target in ((installer.API, cdn), (url, 'http://release-assets.githubusercontent.com/example'),
                               (url, 'https://github.com/someone-else/other-repo')):
            with self.assertRaisesRegex(ValueError, 'Unexpected GitHub release redirect'):
                redirects.redirect_request(Request(source), None, 302, '', Message(), target)
        self.assertEqual(redirects.redirect_request(Request(url), None, 302, '', Message(), cdn).full_url, cdn)

    def test_hash_required_and_checked_for_both_assets(self):
        for name in (installer.RUNTIME, FIRMWARE):
            with self.subTest(name=name):
                metadata = asset(name, b'one')
                with self.assertRaisesRegex(ValueError, 'valid SHA-256'):
                    installer.release_asset(release(assets=[dict(metadata, digest=None)]), name)
                descriptor = installer.release_asset(release(assets=[metadata]), name)
                for payload in (b'two', b'on', b'ones'):
                    with (tempfile.TemporaryDirectory() as folder,
                          patch.object(installer, 'urlopen', return_value=io.BytesIO(payload)),
                          self.assertRaisesRegex(ValueError, 'size|SHA-256')):
                        installer.download(TAG, descriptor, Path(folder))

    def test_unsafe_runtime_paths_and_zip_bounds(self):
        symlink = zipfile.ZipInfo('scripts/link')
        symlink.create_system = 3
        symlink.external_attr = (stat.S_IFLNK | 0o777) << 16
        for extra in ([('../escape', b'x')], [('/escape', b'x')], [('C:/escape', b'x')],
                      [(r'scripts\escape', b'x')], [('scripts/NUL.txt', b'x')],
                      [('scripts/name.', b'x')], [('scripts/foo:bar', b'x')], [(symlink, b'x')],
                      [('Scripts/a', b'x')], [('scripts', b'x')]):
            with self.subTest(extra=extra), tempfile.TemporaryDirectory() as folder:
                dest = Path(folder) / 'runtime'
                with self.assertRaisesRegex(ValueError, 'Unsafe|Conflicting'):
                    # Windows ZIP writers normalize backslashes; preserve the intended on-disk fixture.
                    raw = zip_bytes(('scripts/setup.mjs', b'x'), *extra)
                    if extra[0][0] == r'scripts\escape':
                        raw = raw.replace(b'scripts/escape', rb'scripts\escape')
                    installer.extract_runtime(io.BytesIO(raw), dest)
                self.assertFalse((Path(folder) / 'escape').exists())
        data = zip_bytes(('scripts/setup.mjs', b'xx'))
        for limit in ('MAX_EXPANDED', 'MAX_ENTRIES'):
            with patch.object(installer, limit, 0), self.assertRaisesRegex(ValueError, 'exceeds extraction limits'):
                installer.extract_runtime(io.BytesIO(data), Path('unused'))
        with tempfile.TemporaryDirectory() as folder, self.assertRaisesRegex(ValueError, 'missing scripts/setup.mjs'):
            installer.extract_runtime(io.BytesIO(zip_bytes(('setup.mjs', b'x'))), Path(folder))

    @unittest.skipIf(os.name == 'nt', 'POSIX owner/mode check')
    def test_persistent_owner_directory_rejects_links_and_public_modes(self):
        with tempfile.TemporaryDirectory() as folder, patch('pwd.getpwuid', return_value=SimpleNamespace(pw_dir=folder)):
            root = installer.owner_directory()
            self.assertEqual(stat.S_IMODE(root.stat().st_mode), 0o700)
            root.chmod(0o755)
            with self.assertRaisesRegex(ValueError, 'non-private'):
                installer.owner_directory()
            root.rmdir()
            root.symlink_to(folder, target_is_directory=True)
            with self.assertRaisesRegex(ValueError, 'non-private'):
                installer.owner_directory()

    def test_forwards_wizard_options_with_verified_bundle_and_inherited_stdio(self):
        self.exercise_wizard(['--dry-run', '--preview', f'--version={TAG}', '--flash-only', '--skip-pairing', '--port=port with spaces'])
        self.exercise_wizard(['--dry-run', '--skip-flash', '--skip-pairing'])
        self.exercise_wizard(['--dry-run', '--phone-setup', '--port=COM3'])
        self.exercise_wizard(['--preview', '--flash-only'], persistent=True)

    def exercise_wizard(self, args, persistent=False):
        runtime = zip_bytes(('scripts/setup.mjs', b'// verified wizard'))
        firmware = zip_bytes(('scripts/setup.mjs', b'not the runtime'))
        asset_data = {installer.RUNTIME: runtime, FIRMWARE: firmware}
        metadata = release(assets=[asset(name, data) for name, data in asset_data.items()
                                   if name == installer.RUNTIME or '--skip-flash' not in args],
                           prerelease='--preview' in args)
        pinned = f'--version={TAG}' in args
        roots = []
        downloads = []

        def open_asset(url, *, timeout):
            for name, data in asset_data.items():
                if url == f'https://github.com/marcgriesshaber/Glancivo/releases/download/{TAG}/{name}':
                    downloads.append(name)
                    return io.BytesIO(data)
            self.fail(f'Unexpected URL: {url}')

        def wizard(command, *, cwd, env, check):  # No stdin/stdout/stderr overrides.
            roots.append(cwd)
            self.assertEqual(Path(command[1]), cwd / 'scripts' / 'setup.mjs')
            self.assertEqual(Path(command[1]).read_bytes(), b'// verified wizard')
            expected = [arg for arg in args if arg not in ('--preview', f'--version={TAG}')]
            if '--skip-flash' not in args:
                bundle = Path(command[-3])
                self.assertEqual(bundle.read_bytes(), firmware)
                expected += ['--bundle', str(bundle), '--sha256', hashlib.sha256(firmware).hexdigest()]
            self.assertEqual(command[2:], expected)
            self.assertNotIn('NODE_OPTIONS', env)
            self.assertNotIn('METER_SETUP_LAN_APPROVED', env)
            self.assertFalse(check)
            return SimpleNamespace(returncode=2)

        with (tempfile.TemporaryDirectory() as owner,
              patch.object(installer, 'owner_directory', return_value=Path(owner)) as owner_directory,
              patch.object(installer, 'api_json', return_value=(metadata if pinned else [metadata], False)) as api,
              patch.object(installer, 'github_json', return_value=([], False)),
              patch.object(installer, 'urlopen', side_effect=open_asset),
              patch.object(installer, 'verify_runtime', side_effect=lambda n,t,a,p,k: installer.download(t,a[0],p,k)),
              patch.object(installer.shutil, 'which', side_effect=lambda path: path),
              patch.object(installer.subprocess, 'run', side_effect=wizard),
              patch.object(installer, 'WINDOWS', False),
              patch.object(sys.stdin, 'isatty', return_value=True), contextlib.redirect_stdout(io.StringIO()) as output,
              patch.object(sys.stderr, 'isatty', return_value=True),
              patch.object(output, 'isatty', return_value=pinned or persistent), patch('builtins.input', side_effect=['preview', '']) as prompt,
              patch.dict(os.environ, {'NODE_OPTIONS': 'untrusted', 'METER_SETUP_LAN_APPROVED': '1'})):
            self.assertEqual(installer.main(args), 2)
            api.assert_called_once_with(f'/tags/{TAG}' if pinned else '?per_page=100&page=1')
            prompt.assert_not_called()
            self.assertEqual(downloads, [installer.RUNTIME] + ([] if '--skip-flash' in args else [FIRMWARE]))
            self.assertEqual(len(roots), 1)
            if persistent:
                # Flash-only never persists a companion on the USB machine.
                owner_directory.assert_not_called()
                self.assertFalse(roots[0].exists())
            else:
                owner_directory.assert_not_called()
                self.assertFalse(roots[0].exists())

    @unittest.skipUnless(shutil.which('node'), 'Node.js needed for a real wizard dry run')
    def test_real_wizard_dry_run_with_fixture_package(self):
        import runpy
        build_fixture = runpy.run_path(str(ROOT / 'test/usb-package-test.py'))['build_fixture']
        with tempfile.TemporaryDirectory() as folder:
            build, firmware = Path(folder) / 'build', Path(folder) / FIRMWARE
            build_fixture(build, 'baseline')
            subprocess.run([sys.executable, ROOT / 'scripts/package-display.py', build, firmware], check=True)
            runtime = Path(folder) / 'runtime'
            subprocess.run([sys.executable, ROOT / 'scripts/package-setup.py', runtime], check=True)
            assets = {installer.RUNTIME: (runtime / installer.RUNTIME).read_bytes(), FIRMWARE: firmware.read_bytes()}
            self.assertEqual(hashlib.sha256(assets[installer.RUNTIME]).hexdigest(),
                             (runtime / f'{installer.RUNTIME}.sha256').read_text().split()[0])
            metadata = release(assets=[asset(name, data) for name, data in assets.items()])
            with (patch.object(installer, 'api_json', return_value=([metadata], False)),
                  patch.object(installer, 'verify_runtime', side_effect=lambda n,t,a,p,k: installer.download(t,a[0],p,k)),
                  patch.object(installer, 'urlopen', side_effect=lambda url, **_: io.BytesIO(assets[url.rsplit('/', 1)[1]])),
                  patch.object(installer, 'owner_directory') as owner, patch.object(sys.stdin, 'isatty', return_value=False)):
                self.assertEqual(installer.main(['--preview', '--dry-run', '--flash-only']), 0)
                owner.assert_not_called()


if __name__ == '__main__':
    unittest.main()
