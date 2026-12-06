from contextlib import redirect_stderr, redirect_stdout
import hashlib
import io
import json
import os
from pathlib import Path
import runpy
import struct
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch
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
    def test_guided_zip_requires_an_independent_hash_and_rejects_unsafe_entries(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            build, archive = root / 'build', root / 'baseline.zip'
            installer = ROOT / 'scripts/install-display.py'
            build_fixture(build, 'baseline')
            self.assertEqual(run(ROOT / 'scripts/package-display.py', build, archive).returncode, 0)
            digest = lambda: hashlib.sha256(archive.read_bytes()).hexdigest()
            valid = run(installer, '--archive', archive, '--sha256', digest().upper())
            self.assertEqual(valid.returncode, 0, valid.stderr)
            self.assertIn('No device accessed', valid.stdout)
            for args in ([], ['--sha256', '0' * 64]):
                _, error, flash = self.invoke_installer(installer, '--archive', str(archive), *args, '--flash',
                                                        exit_code=1)
                self.assertRegex(error, 'trusted (ZIP )?SHA-256')
                flash.assert_not_called()
            with zipfile.ZipFile(archive, 'a') as bundled:
                bundled.writestr('../untrusted.py', b'not executed')
            result = run(installer, '--archive', archive, '--sha256', digest())
            self.assertEqual(result.returncode, 1)
            self.assertIn('unsafe or unexpected ZIP entries', result.stderr)

    def test_guided_flash_guards_the_same_serial_connection(self):
        installer = runpy.run_path(str(ROOT / 'scripts/install-display.py'))
        code = installer['GUARDED_FLASH']
        argv = ['worker', '--chip', 'esp32s3', '--port', 'COM5', 'write_flash']
        for chip, encrypted, secure_boot, secure_download, secure_rom, native_usb in (
            (9, 0, False, False, False, False), (9, 0, False, False, False, True),
            (2, 0, False, False, False, True), (9, 1, False, False, False, True),
            (9, 0, True, False, False, True), (9, 0, False, True, False, True), (9, 0, False, False, True, True),
        ):
            with self.subTest(chip=chip, encrypted=encrypted, secure_boot=secure_boot,
                              secure_download=secure_download, secure_rom=secure_rom, native_usb=native_usb):
                controller = SimpleNamespace(secure_download_mode=secure_rom, uses_usb_jtag_serial=lambda: native_usb,
                                             get_security_info=lambda: {
                    'chip_id': chip, 'flash_crypt_cnt': encrypted,
                    'parsed_flags': {'SECURE_BOOT_EN': secure_boot, 'SECURE_DOWNLOAD_ENABLE': secure_download},
                })
                writer = Mock()
                module = SimpleNamespace(__version__=installer['ESPTOOL_VERSION'], main=writer,
                                         get_default_connected_device=Mock(return_value=controller))
                util = SimpleNamespace(FatalError=RuntimeError)
                with (patch.dict(sys.modules, {'esptool': module, 'esptool.util': util}),
                      patch.object(sys, 'argv', argv), redirect_stdout(io.StringIO())):
                    if chip != 9 or encrypted or secure_boot or secure_download or secure_rom:
                        with self.assertRaisesRegex(SystemExit, 'No firmware was written'):
                            exec(code, {})
                        writer.assert_not_called()
                    else:
                        exec(code, {})
                        reset = 'watchdog_reset' if native_usb else 'hard_reset'
                        writer.assert_called_once_with([*argv[1:5], '--after', reset, 'write_flash'],
                                                       esp=controller)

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
                guided = run(ROOT / 'scripts/install-display.py', '--archive', archive,
                             '--sha256', hashlib.sha256(archive.read_bytes()).hexdigest())
                self.assertEqual(guided.returncode, 0, guided.stderr)
                self.assertIn(f'{layout} layout verified', guided.stdout)
                with zipfile.ZipFile(archive) as bundle:
                    self.assertEqual(OTA_DATA in bundle.namelist(), ota)
                    self.assertIn(b'py .\\install-display.py --flash', bundle.read('README.md'))
                    bundle.extractall(installed)
                installer = installed / 'install-display.py'
                for args in ([], ['--port', 'COM5']):
                    result = run(installer, *args)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertIn('No device accessed', result.stdout)
                cmd = runpy.run_path(str(installer))['flash_command']([sys.executable], layout, 'COM5')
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
                    _, error, flash = self.invoke_installer(installer, '--flash', exit_code=1)
                    self.assertIn(f'checksum mismatch: {APP}', error)
                    flash.assert_not_called()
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
            _, error, flash = self.invoke_installer(ROOT / 'scripts/install-display.py', '--archive', str(archive),
                                                    '--sha256', hashlib.sha256(archive.read_bytes()).hexdigest(),
                                                    '--flash', exit_code=1)
            self.assertIn('protected packages are not flashable', error)
            flash.assert_not_called()
            with zipfile.ZipFile(archive) as bundle:
                bundle.extractall(installed)
            installer = installed / 'install-display.py'
            self.assertIn('No device accessed', run(installer, '--port', 'COM5').stdout)
            for args in ([], ['--port', 'COM5']):
                _, error, flash = self.invoke_installer(installer, '--flash', *args, exit_code=1)
                self.assertIn('protected package is validation-only', error)
                flash.assert_not_called()

    def invoke_installer(self, installer, *args, interactive=False, exit_code=0, write=None):
        main = runpy.run_path(str(installer))['main']
        output, error = io.StringIO(), io.StringIO()
        with (patch.object(sys, 'argv', [str(installer), *args]),
              patch.object(sys, 'stdin', SimpleNamespace(isatty=lambda: interactive)),
              redirect_stdout(output), redirect_stderr(error),
              patch.object(output, 'isatty', return_value=interactive),
              patch.dict(main.__globals__, {'write_with_progress': (flash := Mock(side_effect=write))})):
            if exit_code:
                with self.assertRaises(SystemExit) as result:
                    main()
                self.assertEqual(result.exception.code, exit_code, error.getvalue())
            else:
                main()
        return output.getvalue(), error.getvalue(), flash

    def test_flash_port_menu_refuses_ambiguous_invocation_and_shows_esptool_progress(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            build, archive = root / 'build', root / 'bundle.zip'
            build_fixture(build, 'baseline')
            result = run(ROOT / 'scripts/package-display.py', build, archive)
            self.assertEqual(result.returncode, 0, result.stderr)
            with zipfile.ZipFile(archive) as bundle:
                bundle.extractall(root)
            installer = root / 'install-display.py'
            com5 = ('COM5', 'USB Serial/JTAG', 'USB VID:PID=303A:1001', 12346, 4097)
            com9 = ('COM9', 'USB UART', 'USB VID:PID=10C4:EA60', 4292, 60000)
            with (patch('subprocess.check_output', return_value=json.dumps([com5, com9])) as comports,
                  patch('subprocess.run') as provision,
                  patch.dict(os.environ, {'PIP_TARGET': 'not-the-environment', 'PIP_CONFIG_FILE': 'foreign.ini'}),
                  patch('builtins.input') as prompt):
                for args, code in (([], 0), (['--f'], 2), (['--flash', '--port='], 1),
                                   (['--flash', '--stdio-prompts'], 2)):
                    _, _, flash = self.invoke_installer(installer, *args, exit_code=code)
                    flash.assert_not_called()
                _, error, flash = self.invoke_installer(installer, '--flash', exit_code=1)
                self.assertIn('interactive terminal', error)
                flash.assert_not_called()
                comports.assert_not_called()
                prompt.assert_not_called()
                provision.assert_not_called()

                for answer, diagnostic in (('', 'installation declined'), ('yes', 'invalid USB tool installation'),
                                           (EOFError, 'input closed before USB tool installation')):
                    prompt.side_effect = [answer]
                    _, error, flash = self.invoke_installer(installer, '--flash', interactive=True, exit_code=1)
                    self.assertIn(diagnostic, error)
                    flash.assert_not_called()
                provision.assert_not_called()
                comports.assert_not_called()
                flash.assert_not_called()

                prompt.side_effect = ['INSTALL']
                provision.side_effect = [None, subprocess.CalledProcessError(1, 'pip')]
                _, error, flash = self.invoke_installer(installer, '--flash', interactive=True, exit_code=1)
                self.assertIn('could not install or verify esptool', error)
                comports.assert_not_called()
                flash.assert_not_called()
                provision.reset_mock(side_effect=True)

                def write(*args, **kwargs):
                    print('Writing at 0x00010000... (42 %)')
                    print('Hash of data verified.')

                prompt.side_effect = ['INSTALL', '2']
                output, _, flash = self.invoke_installer(installer, '--flash', interactive=True, write=write)
                self.assertIn('1. COM5 (USB Serial/JTAG)', output)
                self.assertIn('2. COM9 (USB UART)', output)
                self.assertNotIn('Internal UART', output)
                self.assertLess(output.index('Flashing on COM9'), output.index('Writing at'))
                self.assertLess(output.index('Hash of data verified.'), output.index('Flash complete.'))
                venv, install, probe = provision.call_args_list
                self.assertEqual(venv.args[0][:5], [sys.executable, '-I', '-B', '-m', 'venv'])
                interpreter = Path(venv.args[0][-1]) / ('Scripts/python.exe' if os.name == 'nt' else 'bin/python')
                python = [str(interpreter), '-I', '-B']
                self.assertFalse(interpreter.parent.parent.exists(), 'temporary venv must be cleaned up')
                self.assertEqual(install.args[0][:3], python)
                self.assertEqual(install.args[0][-2:], ['https://pypi.org/simple', 'esptool==4.12.0'])
                self.assertNotIn('PIP_TARGET', install.kwargs['env'])
                self.assertEqual(install.kwargs['env']['PIP_CONFIG_FILE'], os.devnull)
                self.assertEqual(probe.args[0][:3], python)
                self.assertEqual(comports.call_args.args[0][:3], python)
                guard = runpy.run_path(str(installer))['GUARDED_FLASH']
                cmd = [*python, '-u', '-c', guard, '--chip', 'esp32s3', '--port', 'COM9', 'write_flash',
                       '--flash_mode', 'dio', '--flash_size', '16MB', '--flash_freq', '80m',
                       '0x0', 'bootloader/bootloader.bin', '0x8000', TABLE, '0x10000', APP]
                flash.assert_called_once_with(cmd, cwd=root.resolve())

                for ports, choice, interrupt, code, expected in (
                    ([], '', None, 1, 'port selection cancelled'),
                    ([com5], '', None, 1, 'port selection cancelled'),
                    ([com5], '0', None, 1, 'invalid port selection'),
                    ([com5], '2', None, 1, 'invalid port selection'),
                    ([com5], '', EOFError, 1, 'input closed before port selection'),
                    ([com5], '', KeyboardInterrupt, 130, 'Installation interrupted'),
                ):
                    with self.subTest(choice=choice, interrupt=interrupt, expected=expected):
                        comports.return_value = json.dumps(ports)
                        prompt.side_effect = ['INSTALL', interrupt or choice]
                        _, error, flash = self.invoke_installer(installer, '--flash', interactive=True, exit_code=code)
                        self.assertIn(expected, error)
                        flash.assert_not_called()

                comports.reset_mock()
                prompt.reset_mock(side_effect=True)
                prompt.return_value = 'INSTALL'
                output, error, flash = self.invoke_installer(
                    installer, '--flash', '--port', 'COM9', interactive=True, exit_code=1,
                    write=subprocess.CalledProcessError(2, cmd),
                )
                self.assertEqual(flash.call_args.args[0][1:], cmd[1:])
                self.assertEqual(flash.call_args.kwargs['cwd'], root.resolve())
                self.assertNotIn('Flash complete.', output)
                self.assertIn('Installation failed', error)
                comports.assert_not_called()
                prompt.assert_called_once()

    def test_windows_refresh_and_choices_never_touch_a_serial_device(self):
        flash = runpy.run_path(str(ROOT / 'scripts/install-display.py'))['flash']
        rows = [
            ('com12', 'USB serial', 'USB VID:PID=303A:0000', 12346, None),
            ('COM7', 'Eingehend', r'BTHENUM\RFCOMM', None, None),
            ('COM3', 'Software', r'ROOT\PORTS', None, None),
            ('COM2', 'Onboard serial', r'ACPI\PNP0501', None, None),
            ('COM4', 'USB\x1b UART', 'USB VID:PID=303A:1001', 12346, 4097),
            ('LPT1', 'Printer', '', None, None),
            ('COM04', 'Alias', '', None, None),
        ]
        provision, writer = Mock(), Mock()
        provision.return_value.__enter__ = Mock(return_value=['isolated-python'])
        provision.return_value.__exit__ = Mock()
        answer = Mock(side_effect=['R', '2'])
        with (patch.dict(flash.__globals__, {'os': SimpleNamespace(name='nt'),
                                            'flash_python': provision, 'write_with_progress': writer}),
              patch('subprocess.check_output', side_effect=[b'[]', json.dumps(rows).encode()]) as enumerate_ports,
              redirect_stdout(io.StringIO())):
            flash('baseline', None, ROOT, Mock(), answer)
        provision.assert_called_once()
        initial, refreshed = [call.kwargs for call in answer.call_args_list]
        self.assertEqual(initial, dict(choices=[], refresh=True, manual=True, detect=True))
        self.assertFalse(refreshed['manual'])
        self.assertEqual([(x['device'], x['kind'], x['answer']) for x in refreshed['choices']], [
            ('COM2', 'unidentified', None), ('COM3', 'virtual', None), ('COM4', 'usb', '1'),
            ('COM7', 'bluetooth', None), ('COM12', 'unidentified', '2'),
        ])
        self.assertEqual(refreshed['choices'][2]['description'], 'USB  UART')
        for call in enumerate_ports.call_args_list:
            program = call.args[0][-1]
            comports = Mock(return_value=[])
            serial = SimpleNamespace(Serial=Mock(side_effect=AssertionError('serial port open during discovery')))
            with patch.dict(sys.modules, {'serial': serial, 'serial.tools.list_ports': SimpleNamespace(comports=comports)}), redirect_stdout(io.StringIO()):
                exec(program, {})
            comports.assert_called_once_with()
            serial.Serial.assert_not_called()
            self.assertEqual(call.kwargs['stdin'], subprocess.DEVNULL)
        writer.assert_called_once()
        self.assertEqual(writer.call_args.args[0][7], 'COM12')

    def test_windows_manual_fallback_rejects_non_com_and_excluded_devices(self):
        select = runpy.run_path(str(ROOT / 'scripts/install-display.py'))['select_port']
        rows = [('COM4', 'Bluetooth', 'BTHENUM', None, None)]
        with (patch.dict(select.__globals__, {'os': SimpleNamespace(name='nt')}),
              patch('subprocess.check_output', return_value=json.dumps(rows)), redirect_stdout(io.StringIO())):
            prompt = Mock(side_effect=['M', r'\\.\COM5', 'M', 'COM4', 'M', 'com19'])
            self.assertEqual(select(['python'], prompt), 'COM19')
            prompt = Mock(side_effect=['M', ''])
            with self.assertRaisesRegex(ValueError, 'cancelled'):
                select(['python'], prompt)

    def test_windows_replug_highlights_only_new_selectable_ports_and_waits_for_choice(self):
        select = runpy.run_path(str(ROOT / 'scripts/install-display.py'))['select_port']
        old = [('COM1', 'Existing', 'USB', 1, 1)]
        new = [*old, ('COM12', 'Display?', 'USB', 12346, None), ('COM3', 'Bluetooth', 'BTHENUM', None, None)]
        answer = Mock(side_effect=['D', '', ''])
        with (patch.dict(select.__globals__, {'os': SimpleNamespace(name='nt'),
                                             'windows_usb_devices': Mock(return_value=set())}),
              patch('subprocess.check_output', side_effect=list(map(json.dumps, [old, old, new]))) as scans,
              redirect_stdout(io.StringIO()) as output, self.assertRaisesRegex(ValueError, 'cancelled')):
            select(['python'], Mock(), answer)
        self.assertEqual(scans.call_count, 3)
        self.assertEqual([x.args[0] for x in answer.call_args_list], ['port-selection', 'detect-port', 'port-selection'])
        self.assertEqual([(x['device'], x['new'], x['answer']) for x in answer.call_args.kwargs['choices']], [
            ('COM12', True, '1'), ('COM1', False, '2'), ('COM3', False, None),
        ])
        self.assertIn('A new port appeared', output.getvalue())

    def test_windows_replug_timeout_distinguishes_usb_without_com(self):
        detect = runpy.run_path(str(ROOT / 'scripts/install-display.py'))['detect_replug']
        for after, message in (({'USB\\ONE'}, 'without a selectable serial port'),
                               (set(), 'did not find a new USB device'), (None, 'USB diagnostics are unavailable')):
            clock = SimpleNamespace(monotonic=Mock(side_effect=[0, 0, 20, 20]), sleep=Mock())
            scan = Mock(return_value={})
            with (patch.dict(detect.__globals__, {'time': clock,
                                                 'windows_usb_devices': Mock(side_effect=[set(), after])}),
                  redirect_stdout(io.StringIO()) as output):
                self.assertEqual(detect(scan), ({}, set()))
            self.assertEqual(scan.call_count, 2)
            self.assertIn(message, output.getvalue())

    def test_stdio_prompt_bridge_keeps_legacy_and_opts_into_json(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            build, archive = root / 'build', root / 'baseline.zip'
            build_fixture(build, 'baseline')
            self.assertEqual(run(ROOT / 'scripts/package-display.py', build, archive).returncode, 0)
            args = ['--archive', str(archive), '--sha256', hashlib.sha256(archive.read_bytes()).hexdigest(),
                    '--flash', '--stdio-prompts']
            worker = '''
import runpy, subprocess, sys
from contextlib import nullcontext
from pathlib import Path
from unittest.mock import patch
installer = runpy.run_path(sys.argv.pop(1))
expect_write = sys.argv.pop(1) == 'write'
def provision(prompt):
    if '--structured-prompts' in sys.argv:
        assert prompt is None
    else:
        assert prompt('Type INSTALL to continue: ') == 'INSTALL'
    return nullcontext(['fixture'])
def write(cmd, **kwargs):
    assert expect_write, 'cancelled port selection reached writer'
    assert cmd[cmd.index('--port') + 1] == 'COM5'
    if '--clear-settings' in sys.argv:
        assert cmd[-2:] == ['0x9000', 'blank-settings.bin']
        assert (Path(kwargs['cwd']) / cmd[-1]).read_bytes() == b'\\xff' * 0x6000
    else:
        assert '0x9000' not in cmd
with patch.dict(installer['main'].__globals__, flash_python=provision, write_with_progress=write), \
     patch.object(subprocess, 'check_output', return_value=b'[["COM5", "Display", "USB", 1, 2]]'):
    installer['main']()
'''
            for mode in ([], ['--structured-prompts']):
                result = subprocess.run([sys.executable, '-c', worker, ROOT / 'scripts/install-display.py', 'cancel', *args, *mode],
                                        input='\n' if mode else 'INSTALL\n\n', capture_output=True, text=True, timeout=15)
                self.assertEqual(result.returncode, 1, result.stderr)
                self.assertIn('port selection cancelled', result.stderr)
                if mode:
                    menu, = result.stdout.splitlines()
                    self.assertEqual(json.loads(menu)['choices'], [dict(device='COM5', description='Display', kind='usb',
                                                                        selectable=True, new=False, answer='1')])
                else:
                    install, menu = result.stdout.splitlines()
                    self.assertTrue(install.startswith('Type INSTALL'))
                    self.assertTrue(menu.startswith('Port number (Enter to cancel):'))
                    self.assertIn('1. COM5 (Display)', result.stderr)

            for settings in ([], ['--clear-settings']):
                result = subprocess.run([sys.executable, '-c', worker, ROOT / 'scripts/install-display.py', 'write',
                                         *args, '--structured-prompts', *settings], input='1\n',
                                        capture_output=True, text=True, timeout=15)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(json.loads(result.stdout.splitlines()[-2]), dict(type='flash-start'))
                self.assertEqual(json.loads(result.stdout.splitlines()[-1]), dict(type='flash-complete', port='COM5'))

    def test_windows_usb_diagnostics_parse_present_devices_and_handle_unavailability(self):
        diagnose = runpy.run_path(str(ROOT / 'scripts/install-display.py'))['windows_usb_devices']
        with patch.object(subprocess, 'check_output', return_value=json.dumps(['USB\\TEST']).encode()):
            self.assertEqual(diagnose(), {'USB\\TEST'})
        with patch.object(subprocess, 'check_output', side_effect=subprocess.TimeoutExpired('PnP', 8)):
            self.assertIsNone(diagnose())

    @unittest.skipUnless(os.name == 'nt', 'native Windows PnP required')
    def test_windows_native_usb_diagnostics_are_read_only(self):
        devices = runpy.run_path(str(ROOT / 'scripts/install-display.py'))['windows_usb_devices']()
        if devices is None:
            self.skipTest('Windows PnP enumeration is unavailable in this environment')
        self.assertIsInstance(devices, set)
        self.assertTrue(all(device.upper().startswith('USB\\') for device in devices))


    def test_progress_uses_esptool_records_and_propagates_failure(self):
        writer = runpy.run_path(str(ROOT / 'scripts/install-display.py'))['write_with_progress']
        output = io.StringIO()
        child = 'import sys; print("Writing at 0x00010000... (42 %)\\rWriting at 0x00101000... (100 %)"); print("Verification failed", file=sys.stderr); sys.exit(2)'
        with redirect_stdout(output), self.assertRaises(subprocess.CalledProcessError) as failure:
            writer([sys.executable, '-u', '-c', child], ROOT)
        self.assertEqual(failure.exception.returncode, 2)
        self.assertIn('[########------------]  42%', output.getvalue())
        self.assertIn('[####################] 100%', output.getvalue())
        self.assertIn('Verification failed', output.getvalue())

        child = 'import sys; print("Hard resetting with a watchdog..."); sys.exit(2)'
        with redirect_stdout(output):
            writer([sys.executable, '-u', '-c', child], ROOT)
        self.assertIn('USB disconnected during restart', output.getvalue())


if __name__ == '__main__':
    unittest.main()
