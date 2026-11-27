import hashlib
import json
from pathlib import Path
import runpy
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[1]
APP = 'codex_usage_meter.bin'
TABLE = 'partition_table/partition-table.bin'
OTA_DATA = 'ota_data_initial.bin'


def build_fixture(build, layout):
    ota = layout == 'ota'
    images = {'0x0': 'bootloader/bootloader.bin', '0x8000': TABLE, '0x10000': APP}
    if ota:
        images['0xc10000'] = OTA_DATA
    if layout == 'protected':
        images = {'0x0': 'bootloader/bootloader.bin', '0x10000': TABLE, '0x20000': APP, '0xc20000': OTA_DATA}
    settings = {'flash_mode': 'dio', 'flash_size': '16MB', 'flash_freq': '80m'}
    manifest = dict(flash_files=images, flash_settings=settings, extra_esptool_args={'chip': 'esp32s3'})
    build.mkdir()
    (build / 'flasher_args.json').write_text(json.dumps(manifest), encoding='ascii')
    (build / 'flash_args').write_text('--flash_mode dio --flash_freq 80m --flash_size 16MB\n' +
                                    ''.join(f'{offset} {image}\n' for offset, image in images.items()), encoding='ascii')
    entries = [(1, 2, 0x9000, 0x6000, b'nvs'), (1, 1, 0xf000, 0x1000, b'phy_init'),
               (0, 0, 0x10000, 0x400000 if ota else 0x800000, b'factory')]
    entries += [(0, 16, 0x410000, 0x400000, b'ota_0'), (0, 17, 0x810000, 0x400000, b'ota_1'),
                (1, 0, 0xc10000, 0x2000, b'otadata')] if ota else [(1, 130, 0x810000, 0x700000, b'storage')]
    if layout == 'protected':
        entries = [(0, 0, 0x20000, 0x400000, b'factory'), (0, 16, 0x420000, 0x400000, b'ota_0'),
                   (0, 17, 0x820000, 0x400000, b'ota_1'), (1, 0, 0xc20000, 0x2000, b'otadata'),
                   (1, 2, 0xc22000, 0x6000, b'nvs'), (1, 1, 0xc28000, 0x1000, b'phy_init'),
                   (1, 4, 0xc29000, 0x1000, b'nvs_keys'), (1, 2, 0xc2a000, 0x6000, b'meterwifi')]
    table = b''.join(struct.pack('<HBBII16sI', 0x50aa, *entry, entry[-1] == b'nvs_keys') for entry in entries)
    table += b'\xeb\xeb' + b'\xff' * 14 + hashlib.md5(table, usedforsecurity=False).digest()
    for image in images.values():
        path = build / image
        path.parent.mkdir(exist_ok=True)
        data = {TABLE: table.ljust(0xc00, b'\xff'), OTA_DATA: b'\xff' * 0x2000}
        path.write_bytes(data.get(image, b'\xe9' + b'\x00' * 11 + b'\x09\x00' + b'\x00' * 10))


def run(script, *args):
    return subprocess.run([sys.executable, script, *args], capture_output=True, text=True)


class UsbPackageTest(unittest.TestCase):
    def test_layouts_and_validation(self):
        for layout in ('baseline', 'ota'):
            with self.subTest(layout=layout), tempfile.TemporaryDirectory() as folder:
                root = Path(folder)
                build, archive, installed = (root / name for name in ('build', 'bundle.zip', 'installed'))
                ota = layout == 'ota'
                build_fixture(build, layout)
                package = ROOT / 'scripts/package-display.py'
                if ota:
                    self.assertIn('unexpected chip, flash settings or USB layout', run(package, build, archive).stderr)
                    self.assertFalse(archive.exists())
                else:
                    self.assertNotEqual(run(package, '--layout', 'ota', build, archive).returncode, 0)
                result = run(package, *(['--layout', 'ota'] if ota else []), build, archive)
                self.assertEqual(result.returncode, 0, result.stderr)
                with zipfile.ZipFile(archive) as bundle:
                    self.assertEqual(OTA_DATA in bundle.namelist(), ota)
                    bundle.extractall(installed)
                installer = installed / 'install-display.py'
                result = run(installer, '--port', 'COM5')
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertIn('No device accessed', result.stdout)
                _, cmd = runpy.run_path(str(installer))['command'](installed, 'COM5')
                self.assertEqual(cmd[-2:], ['0xc10000', OTA_DATA] if ota else ['0x10000', APP])

                if ota:
                    (installed / OTA_DATA).unlink()
                    self.assertNotEqual(run(installer, '--port', 'COM5').returncode, 0)
                    (installed / OTA_DATA).write_bytes(b'\x00' * 0x2000)
                    self.assertIn(f'checksum mismatch: {OTA_DATA}', run(installer, '--port', 'COM5').stderr)
                    # Matching checksums still cannot bless a nonblank OTA reset image.
                    sums = installed / 'SHA256SUMS'
                    sums.write_text(sums.read_text().replace(hashlib.sha256(b'\xff' * 0x2000).hexdigest(),
                                                           hashlib.sha256(b'\x00' * 0x2000).hexdigest()))
                    self.assertIn('expected a blank 8 KiB OTA data image', run(installer, '--port', 'COM5').stderr)
                    (build / TABLE).write_bytes(b'wrong partition table')
                    self.assertIn('partition table does not match', run(package, '--layout', 'ota', build, archive).stderr)
                    manifest = build / 'flasher_args.json'
                    manifest.write_text(manifest.read_text().replace('0xc10000', '0xc20000'))
                    self.assertIn('unexpected chip, flash settings or USB layout',
                                  run(package, '--layout', 'ota', build, archive).stderr)
                else:
                    with (installed / APP).open('ab') as app:
                        app.write(b'corruption')
                    self.assertIn(f'checksum mismatch: {APP}', run(installer, '--port', 'COM5').stderr)
                    with (build / 'flash_args').open('a') as flash_args:
                        flash_args.write('0xc10000 ota_data_initial.bin\n')
                    self.assertIn('flash_args does not match', run(package, build, archive).stderr)

    def test_protected_package_requires_resolved_security_and_cannot_flash(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            build, archive, installed = (root / name for name in ('build', 'bundle.zip', 'installed'))
            build_fixture(build, 'protected')
            config = build / 'config/sdkconfig.json'
            config.parent.mkdir()
            valid: dict[str, bool] = dict.fromkeys(('METER_WIFI_STANDALONE', 'METER_OTA_ENABLED', 'BOOTLOADER_APP_ROLLBACK_ENABLE',
                                  'MBEDTLS_CERTIFICATE_BUNDLE', 'SECURE_FLASH_ENC_ENABLED',
                                  'SECURE_FLASH_ENCRYPTION_MODE_RELEASE', 'SECURE_FLASH_CHECK_ENC_EN_IN_APP',
                                  'NVS_ENCRYPTION', 'NVS_SEC_KEY_PROTECT_USING_FLASH_ENC',
                                  'ESP_COREDUMP_ENABLE_TO_NONE'), True)
            package = ROOT / 'scripts/package-display.py'
            for flag in valid.keys() | {'SECURE_BOOT', 'EFUSE_VIRTUAL', 'ESP_COREDUMP_ENABLE_TO_FLASH',
                                       'ESP_COREDUMP_ENABLE_TO_UART'}:
                with self.subTest(flag=flag):
                    config.write_text(json.dumps({**valid, flag: not valid.get(flag, False)}))
                    self.assertIn(f'unexpected resolved protected config: {flag}',
                                  run(package, '--layout', 'protected', build, archive).stderr)
                    self.assertFalse(archive.exists())
            config.write_text(json.dumps(valid))
            self.assertIn('protected bootloader must refuse first-boot encryption',
                          run(package, '--layout', 'protected', build, archive).stderr)
            with (build / 'bootloader/bootloader.bin').open('ab') as image:
                image.write(b'SECURE_FLASH_REQUIRE_ALREADY_ENABLED is set, refusing to boot.')
            result = run(package, '--layout', 'protected', build, archive)
            self.assertEqual(result.returncode, 0, result.stderr)
            with zipfile.ZipFile(archive) as bundle:
                bundle.extractall(installed)
            installer = installed / 'install-display.py'
            self.assertIn('No device accessed', run(installer, '--port', 'COM5').stdout)
            result = run(installer, '--port', 'COM5', '--flash')
            self.assertNotEqual(result.returncode, 0)
            self.assertIn('protected package is validation-only', result.stderr)


if __name__ == '__main__':
    unittest.main()
