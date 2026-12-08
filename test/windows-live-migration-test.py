"""Migrate the shipped 1.2.0 task to the packaged native SCM service on a disposable Windows runner."""
import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
from urllib.request import urlopen
import zipfile

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('installer', ROOT / 'scripts/release-install.py')
assert spec and spec.loader
installer = importlib.util.module_from_spec(spec)
spec.loader.exec_module(installer)
TAG = '1.2.0'
DIGEST = '9add3e5ab41fd6831468a76bad8e8f882d187c228506afcea57ead6f2feaed8c'
NEW = '1.2.4'


class Migration(unittest.TestCase):
    @unittest.skipUnless(os.name == 'nt' and os.environ.get('GITHUB_ACTIONS') == 'true', 'disposable Windows runner only')
    def test_published_predecessor_migrates_to_packaged_native_service(self):
        node = shutil.which('node.exe')
        assert node
        package = Path(os.environ['METER_TEST_SETUP_ZIP'])
        with urlopen(f'https://github.com/marcgriesshaber/CodexUsageDisplay/releases/download/{TAG}/CodexMeter-Setup.zip', timeout=30) as response:
            data = response.read(2_000_001)
        self.assertEqual(hashlib.sha256(data).hexdigest(), DIGEST)
        with tempfile.TemporaryDirectory(prefix='migration fixture ', dir=os.environ['RUNNER_TEMP']) as directory:
            self.exercise(Path(directory), node, data, package)

    def exercise(self, home, node, legacy_data, package):
        legacy, candidate = home/'slot-legacy', home/'slot-native'
        with zipfile.ZipFile(io.BytesIO(legacy_data)) as z:
            z.extractall(legacy)
        with zipfile.ZipFile(package) as z:
            z.extractall(candidate)
        state = dict(tag=TAG, digest=DIGEST, slot=legacy.name, anchor=legacy.name)
        installer.save_state(home, state)
        (legacy/'.managed').touch()
        identity_dir = Path(os.environ['LOCALAPPDATA'])/'CodexUsageMeter'
        self.assertFalse(identity_dir.exists(), 'Fixture must not touch an existing identity')
        shell = installer.windows_command(candidate/'scripts/windows-service.ps1')[0]

        def ps(script):
            script = "$ErrorActionPreference = 'Stop'; " + script + '; exit 0'
            return subprocess.check_output([shell, '-NoProfile', '-NonInteractive', '-Command', script], env=installer.windows_env(), text=True, timeout=30).strip()

        prefix = "$name = 'CodexUsageMeterCompanion-' + [Security.Principal.WindowsIdentity]::GetCurrent().User.Value; "
        sid = ps('[Security.Principal.WindowsIdentity]::GetCurrent().User.Value')
        task_query = "Get-ScheduledTask -TaskName $name -TaskPath '\\' -ErrorAction SilentlyContinue"
        self.assertEqual(ps(prefix + 'Get-Service $name -ErrorAction SilentlyContinue; ' + task_query), '')
        subprocess.run(['icacls.exe', str(home), '/grant', f'*{sid}:(OI)(CI)M'], check=True, timeout=15)
        legacy_task = installer.windows_command(legacy/'scripts/install-autostart.ps1', '-OwnerAuthOnly')
        (identity_dir).mkdir()
        identity = identity_dir/'host.json'
        identity.write_text(json.dumps(dict(v=1, hostId='migration-fixture', pairingToken='a'*32)), encoding='ascii')
        original = identity.read_bytes()
        manager = installer.windows_service
        listeners = 'Get-NetTCPConnection -LocalPort 8787 -State Listen -ErrorAction SilentlyContinue'
        self.assertEqual(ps(listeners), '', 'Fixture requires an unused TCP 8787')
        try:
            with patch.dict(os.environ, {'CODEX_EXECUTABLE': node, 'CLAUDE_EXECUTABLE': node}):
                subprocess.run([*legacy_task, '-NodePath', node, '-Bind', '0.0.0.0', '-StartNow'], env=installer.windows_env(), check=True, timeout=30)
                installer.check_health(TAG)

                def traced_manager(anchor, action, *args):
                    if action == 'Install':
                        self.assertEqual(ps(listeners), '', 'Legacy process still owns the companion port')
                    manager(anchor, action, *args)
                    if action == 'Uninstall':
                        log = candidate/'service.log'
                        if log.exists():
                            print('Candidate worker log (fixture):', log.read_text(errors='replace'))
                        print(ps(prefix + "Get-WinEvent -FilterHashtable @{LogName='Application';ProviderName=$name} -MaxEvents 5 -ErrorAction SilentlyContinue | Select-Object -ExpandProperty Message"))

                with patch.object(sys.stdin, 'isatty', return_value=True), patch.object(installer, 'windows_service', side_effect=traced_manager):
                    self.assertEqual(installer.update(home, state, candidate, node, NEW, hashlib.sha256(package.read_bytes()).hexdigest()), 0)
                installer.check_health(NEW)
                self.assertEqual(installer.read_state(home)['tag'], NEW)
                self.assertEqual(identity.read_bytes(), original)
                self.assertEqual(ps(prefix + "(Get-Service $name).Status.ToString(); (Get-Service $name).StartType.ToString()"), 'Running\nAutomatic')
                self.assertEqual(ps(prefix + task_query), '')
        finally:
            if ps(prefix + 'Get-Service $name -ErrorAction SilentlyContinue'):
                manager(candidate, 'Uninstall')
            if ps(prefix + task_query):
                subprocess.run([*legacy_task, '-Uninstall'], env=installer.windows_env(), check=True, timeout=30)
            shutil.rmtree(identity_dir)


if __name__ == '__main__':
    unittest.main()
