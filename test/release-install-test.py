import contextlib
from email.message import Message
import hashlib
import importlib.util
import io
import os
from pathlib import Path
import shutil
import stat
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch
from urllib.error import HTTPError
from urllib.request import Request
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
    return dict(dict(tag_name=tag, assets=assets, published_at='2026-11-28T12:00:00Z',
                     draft=False, prerelease=True), **options)


def zip_bytes(*entries):
    buffer = io.BytesIO()
    with zipfile.ZipFile(buffer, 'w', zipfile.ZIP_DEFLATED) as archive:
        for name, data in entries:
            archive.writestr(name, data)
    return buffer.getvalue()


class ReleaseInstallTest(unittest.TestCase):
    def test_missing_releases_do_not_fall_back(self):
        with patch.object(installer, 'api_json', side_effect=HTTPError('', 404, '', Message(), None)) as api:
            with self.assertRaisesRegex(ValueError, 'No stable release.*--preview'):
                installer.select_release(False)
            api.assert_called_once_with('/latest')
        with patch.object(installer, 'api_json', return_value=([release(draft=True), release(published_at=None)], False)):
            with self.assertRaisesRegex(ValueError, 'No published release'):
                installer.select_release(True)

    def test_selects_latest_stable_or_newest_published_across_pages(self):
        stable = release('v0.1.0', prerelease=False)
        newer = release(published_at='2026-11-29T12:00:00Z')
        draft = release('v0.2.0', draft=True, published_at='2026-11-30T12:00:00Z')
        with patch.object(installer, 'api_json', return_value=(stable, False)) as api:
            self.assertIs(installer.select_release(False), stable)
            api.assert_called_once_with('/latest')
        with patch.object(installer, 'api_json', side_effect=[([draft, stable], True), ([newer], False)]) as api:
            self.assertIs(installer.select_release(True), newer)
            self.assertEqual([call.args[0] for call in api.call_args_list], ['?per_page=100&page=1', '?per_page=100&page=2'])

    def test_no_protected_or_wrong_tag_fallback(self):
        assets = [asset(f'CodexUsageDisplay-{TAG}-USB-provisioning.zip', b'p'),
                  asset('CodexUsageDisplay-v0.0.1-USB-preview.zip', b'p'),
                  asset(FIRMWARE + '.sha256', b'p')]
        with (patch.object(installer, 'select_release', return_value=release(assets=assets)),
              patch.object(installer, 'urlopen') as network, contextlib.redirect_stderr(io.StringIO()) as errors):
            self.assertEqual(installer.main(['--preview', '--dry-run']), 1)
        self.assertIn(f'USB-baseline.zip or {FIRMWARE}', errors.getvalue())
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
                    installer.extract_runtime(io.BytesIO(zip_bytes(('scripts/setup.mjs', b'x'), *extra)), dest)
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
        self.exercise_wizard(['--dry-run', '--preview', '--flash-only', '--skip-pairing', '--port=port with spaces'])
        self.exercise_wizard(['--dry-run', '--skip-flash', '--skip-pairing'])
        self.exercise_wizard(['--preview', '--flash-only'], persistent=True)

    def exercise_wizard(self, args, persistent=False):
        runtime = zip_bytes(('scripts/setup.mjs', b'// verified wizard'))
        firmware = zip_bytes(('scripts/setup.mjs', b'not the runtime'))
        asset_data = {installer.RUNTIME: runtime, FIRMWARE: firmware}
        metadata = release(assets=[asset(name, data) for name, data in asset_data.items()
                                   if name == installer.RUNTIME or '--skip-flash' not in args])
        roots = []
        downloads = []

        def open_asset(url, *, timeout):
            for name, data in asset_data.items():
                if url == f'https://github.com/marcgriesshaber/CodexUsageDisplay/releases/download/{TAG}/{name}':
                    downloads.append(name)
                    return io.BytesIO(data)
            self.fail(f'Unexpected URL: {url}')

        def wizard(command, *, cwd, env, check):  # No stdin/stdout/stderr overrides.
            roots.append(cwd)
            self.assertEqual(Path(command[1]), cwd / 'scripts' / 'setup.mjs')
            self.assertEqual(Path(command[1]).read_bytes(), b'// verified wizard')
            expected = [arg for arg in args if arg not in ('--preview',)]
            if '--skip-flash' not in args:
                bundle = Path(command[-3])
                self.assertEqual(bundle.read_bytes(), firmware)
                expected += ['--bundle', str(bundle), '--sha256', hashlib.sha256(firmware).hexdigest()]
            self.assertEqual(command[2:], expected)
            self.assertNotIn('NODE_OPTIONS', env)
            self.assertFalse(check)
            return SimpleNamespace(returncode=2)

        with (tempfile.TemporaryDirectory() as owner,
              patch.object(installer, 'owner_directory', return_value=Path(owner)) as owner_directory,
              patch.object(installer, 'select_release', return_value=metadata) as choose,
              patch.object(installer, 'urlopen', side_effect=open_asset),
              patch.object(installer.shutil, 'which', side_effect=lambda path: path),
              patch.object(installer.subprocess, 'run', side_effect=wizard),
              patch.object(sys.stdin, 'isatty', return_value=True), contextlib.redirect_stdout(io.StringIO()) as output,
              patch.object(output, 'isatty', return_value=True), patch.dict(os.environ, {'NODE_OPTIONS': 'untrusted'})):
            self.assertEqual(installer.main(args), 2)
            choose.assert_called_once_with('--preview' in args)
            self.assertEqual(downloads, [installer.RUNTIME] + ([] if '--skip-flash' in args else [FIRMWARE]))
            self.assertEqual(len(roots), 1)
            if persistent:
                owner_directory.assert_called_once_with()
                self.assertEqual(roots[0].parent, Path(owner))
                self.assertTrue((roots[0] / 'scripts' / 'setup.mjs').is_file())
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
            runtime = zip_bytes(*[(path.relative_to(ROOT).as_posix(), path.read_bytes())
                                  for pattern in ('scripts/setup.mjs', 'scripts/install-display.py', 'src/*.mjs')
                                  for path in ROOT.glob(pattern)])
            assets = {installer.RUNTIME: runtime, FIRMWARE: firmware.read_bytes()}
            metadata = release(assets=[asset(name, data) for name, data in assets.items()])
            with (patch.object(installer, 'select_release', return_value=metadata),
                  patch.object(installer, 'urlopen', side_effect=lambda url, **_: io.BytesIO(assets[url.rsplit('/', 1)[1]])),
                  patch.object(installer, 'owner_directory') as owner):
                self.assertEqual(installer.main(['--preview', '--dry-run', '--flash-only']), 0)
                owner.assert_not_called()


if __name__ == '__main__':
    unittest.main()
