"""Validate an ESP32-S3 USB package before flashing (never erases all flash)."""
import argparse
from contextlib import contextmanager, redirect_stdout
import hashlib
import io
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time
import zipfile

FILES = {
    '0x0': 'bootloader/bootloader.bin',
    '0x8000': 'partition_table/partition-table.bin',
    '0x10000': 'codex_usage_meter.bin',
}
LAYOUTS = {
    'baseline': FILES,
    'ota': {**FILES, '0xc10000': 'ota_data_initial.bin'},
    'protected': {
        '0x0': FILES['0x0'], '0x10000': FILES['0x8000'],
        '0x20000': FILES['0x10000'], '0xc20000': 'ota_data_initial.bin',
    },
}
SETTINGS = {'flash_mode': 'dio', 'flash_size': '16MB', 'flash_freq': '80m'}
ESPTOOL_VERSION = '4.12.0'
# Both unprotected layouts pin the same six-sector settings partition.
SETTINGS_OFFSET = '0x9000'
SETTINGS_SIZE = 0x6000
BLANK_SETTINGS = 'blank-settings.bin'
# Pin the generated tables too: matching write addresses alone do not identify a partition layout.
TABLE_HASHES = {
    'baseline': 'd3e6663d9cbd407623c82f215df58a5c9bd1e353fd937ad519018c06fd9298fb',
    'ota': 'e75e395babb06872cee026a49a60a4e791f443b827765709b2f5745e5b1e6b0c',
    'protected': '567fbf18cd0f826525c88ea5033868dbdd702b9e20a9a8ae1f7f5c4d31e4a258',
}


def flash_layout(manifest, expected=None):
    args = json.loads(manifest.decode('utf-8'))
    layout = next((name for name, files in LAYOUTS.items() if args['flash_files'] == files), None)
    if (layout is None or (expected is not None and layout != expected)
            or args['flash_settings'] != SETTINGS or args['extra_esptool_args']['chip'] != 'esp32s3'):
        raise ValueError('unexpected chip, flash settings or USB layout')
    return layout


def read_file(bundle, name):
    path = (bundle / name).resolve(strict=True)
    if not path.is_relative_to(bundle) or not path.is_file():
        raise ValueError(f'not a file inside the package: {name}')
    return path.read_bytes()


def validate_images(layout, files):
    bootloader, table, app = (files[name] for name in FILES.values())
    bootloader_limit = 0x10000 if layout == 'protected' else 0x8000
    if not 0 < len(bootloader) <= bootloader_limit or not 0 < len(app) <= (0x800000 if layout == 'baseline' else 0x400000):
        raise ValueError('bootloader or app exceeds its flash region or is empty')
    if any(data[:1] != b'\xe9' or data[12:14] != b'\x09\x00' for data in (bootloader, app)):
        raise ValueError('expected ESP32-S3 bootloader and app images')
    if hashlib.sha256(table).hexdigest() != TABLE_HASHES[layout]:
        raise ValueError(f'partition table does not match the {layout} layout')
    if layout != 'baseline' and files['ota_data_initial.bin'] != b'\xff' * 0x2000:
        raise ValueError('expected a blank 8 KiB OTA data image')
    if layout == 'protected' and b'SECURE_FLASH_REQUIRE_ALREADY_ENABLED is set, refusing to boot.' not in bootloader:
        raise ValueError('protected bootloader must refuse first-boot encryption')
    settings, *writes = files['flash_args'].decode('ascii').splitlines()
    if (settings.split() != '--flash_mode dio --flash_freq 80m --flash_size 16MB'.split()
            or sorted(line.split() for line in writes) != sorted(map(list, LAYOUTS[layout].items()))):
        raise ValueError('flash_args does not match the USB layout')


def validated_files(read):
    manifest = read('flasher_args.json')
    layout = flash_layout(manifest)
    checksums = {}
    for line in read('SHA256SUMS').decode('ascii').splitlines():
        digest, name = line.split(maxsplit=1)
        if name in checksums or not re.fullmatch(r'[a-f0-9]{64}', digest):
            raise ValueError('invalid SHA256SUMS')
        checksums[name] = digest
    files = {'flasher_args.json': manifest}
    for name in ['flasher_args.json', 'flash_args', *LAYOUTS[layout].values()]:
        data = files[name] if name in files else read(name)
        if not data or hashlib.sha256(data).hexdigest() != checksums.get(name):
            raise ValueError(f'checksum mismatch: {name}')
        files[name] = data
    validate_images(layout, files)
    return layout, files


def validate_bundle(bundle):
    return validated_files(lambda name: read_file(bundle, name))[0]


def validate_archive(path, expected):
    if not re.fullmatch(r'[a-fA-F0-9]{64}', expected or ''):
        raise ValueError('provide a trusted ZIP SHA-256 obtained independently of the ZIP')
    limit = 16 * 1024 * 1024
    if not path.is_file():
        raise ValueError('USB archive must be a regular ZIP file')
    with path.open('rb') as source:
        data = source.read(limit + 1)
    if len(data) > limit or hashlib.sha256(data).hexdigest() != expected.lower():
        raise ValueError('ZIP is too large or does not match the trusted SHA-256')
    allowed = {*FILES.values(), 'ota_data_initial.bin', 'flash_args', 'flasher_args.json',
               'SHA256SUMS', 'install-display.py', 'README.md', 'LICENSE', 'THIRD_PARTY_NOTICES.md'}
    with zipfile.ZipFile(io.BytesIO(data)) as archive:
        entries = archive.infolist()
        names = {entry.filename for entry in entries}
        if (len(names) != len(entries) or names - allowed or sum(entry.file_size for entry in entries) > limit
                or any(entry.orig_filename != entry.filename or entry.flag_bits & 1
                       or ((entry.external_attr >> 16) & 0o170000) not in (0, 0o100000) for entry in entries)):
            raise ValueError('unsafe or unexpected ZIP entries')
        layout = flash_layout(archive.read('flasher_args.json'))
        if layout == 'protected':
            raise ValueError('protected packages are not flashable through the guided installer')
        if ('ota_data_initial.bin' in names) != (layout == 'ota'):
            raise ValueError('unexpected OTA boot metadata for the USB layout')
        return validated_files(archive.read)


def read_answer(prompt, question, step):
    try:
        return prompt(question).strip()
    except EOFError as exc:
        raise ValueError(f'input closed before {step}; no device accessed') from exc


@contextmanager
def flash_python(prompt):
    package = f'esptool=={ESPTOOL_VERSION}'
    if prompt is not None:
        consent = read_answer(prompt, f'Download {package} and its dependencies from PyPI into a temporary Python environment? '
                              'Type INSTALL to continue: ', 'USB tool installation approval')
        if not consent:
            raise ValueError('USB tool installation declined; no device accessed')
        if consent != 'INSTALL':
            raise ValueError('invalid USB tool installation response (expected INSTALL); no device accessed')
    with tempfile.TemporaryDirectory(prefix='codex-meter-usb-') as folder:
        environment = Path(folder, 'venv')
        try:
            subprocess.run([sys.executable, '-I', '-B', '-m', 'venv', str(environment)],
                           stdin=subprocess.DEVNULL, stdout=sys.stdout, check=True, timeout=90)
        except subprocess.SubprocessError as exc:
            raise ValueError('could not create the USB environment; Python 3.10+ needs venv and ensurepip '
                             '(on Debian/Ubuntu install python3-venv)') from exc
        python = str(environment / ('Scripts/python.exe' if os.name == 'nt' else 'bin/python'))
        isolated = [python, '-I', '-B']
        env = {key: value for key, value in os.environ.items() if not key.upper().startswith('PIP_')}
        env['PIP_CONFIG_FILE'] = os.devnull
        try:
            subprocess.run([*isolated, '-m', 'pip', '--isolated', '--require-virtualenv', 'install', '--disable-pip-version-check',
                            '--no-input', '--no-cache-dir', '--index-url', 'https://pypi.org/simple', package],
                           stdin=subprocess.DEVNULL, stdout=sys.stdout, env=env, check=True, timeout=300)
            subprocess.run([*isolated, '-c', 'import sys, esptool; from serial.tools.list_ports import comports; '
                            'sys.exit(esptool.__version__ != sys.argv[1])', ESPTOOL_VERSION],
                           stdin=subprocess.DEVNULL, stdout=sys.stdout, check=True, timeout=15)
        except subprocess.SubprocessError as exc:
            raise ValueError(f'could not install or verify {package}; check internet access to PyPI '
                             'and retry. No device accessed.') from exc
        yield isolated


WINDOWS_COM = re.compile(r'COM[1-9][0-9]{0,3}', re.ASCII | re.IGNORECASE)
PORT_LABELS = {'usb': 'USB', 'unidentified': 'Unidentified',
               'bluetooth': 'Bluetooth', 'virtual': 'Virtual'}


def scan_ports(python, windows, timeout=5):
    output = subprocess.check_output([*python, '-c', 'import json; from serial.tools.list_ports import comports; '
                                      'print(json.dumps([(p.device, p.description, p.hwid, p.vid, p.pid) '
                                      'for p in comports()]))'], stdin=subprocess.DEVNULL, timeout=timeout)
    ports = {}
    for device, description, hwid, vid, pid in json.loads(output):
        description = ''.join(c if c.isprintable() else ' ' for c in description or '')[:160].strip()
        kind = 'usb' if vid is not None and pid is not None else 'unidentified'
        selectable = kind == 'usb'
        if windows:
            if not WINDOWS_COM.fullmatch(device):
                continue
            device = device.upper()
            hwid = (hwid or '').upper()
            name = description.upper()
            if hwid.startswith('BTH') or 'BLUETOOTH' in name:
                kind = 'bluetooth'
            elif (hwid.startswith(('SWD\\', 'VMBUS\\', 'ROOT\\', 'COM0COM\\'))
                  or re.search(r'\b(?:COM0COM|VSPE)\b', name)
                  or (kind != 'usb' and not hwid.startswith(('USB', 'FTDIBUS')) and 'VIRTUAL' in name)):
                kind = 'virtual'
            selectable = kind == 'usb' or (kind == 'unidentified' and not hwid.startswith(('ACPI\\', 'PCI\\')))
        entry = dict(device=device, description=description, kind=kind, selectable=selectable)
        if device not in ports or not selectable:
            ports[device] = entry
    return ports


def windows_usb_devices():
    powershell = Path(os.environ.get('SystemRoot', r'C:\Windows'), 'System32', 'WindowsPowerShell', 'v1.0', 'powershell.exe')
    try:
        output = subprocess.check_output([
            str(powershell), '-NoProfile', '-NonInteractive', '-Command',
            r"$ErrorActionPreference='Stop'; $ids=@(Get-PnpDevice -PresentOnly | "
            r"Where-Object { $_.InstanceId -like 'USB\*' } | ForEach-Object { $_.InstanceId }); "
            r'ConvertTo-Json -InputObject $ids -Compress',
        ], stdin=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=8)
        return set(json.loads(output))
    except (OSError, ValueError, subprocess.SubprocessError):
        return None


def detect_replug(scan, report=print):
    report('Checking which USB devices are connected. Keep the display unplugged.')
    before = scan()
    usb_before = windows_usb_devices()
    report('Connect the display with a USB data cable now. Checking for up to 20 seconds. '
           'Leave other USB devices connected.')
    deadline = time.monotonic() + 20
    ports = None
    while (remaining := deadline - time.monotonic()) > 0:
        ports = scan(min(5, remaining))
        if before is not None and ports is not None:
            added = {device for device in ports.keys() - before.keys() if ports[device]['selectable']}
            if added:
                report('A new port appeared. Select it only if it belongs to the display.')
                return ports, added
        time.sleep(max(0, min(1, deadline - time.monotonic())))
    usb_after = windows_usb_devices()
    if usb_before is None or usb_after is None:
        report('Windows USB diagnostics are unavailable. Check Ports and Other devices in Device Manager.')
    elif usb_after - usb_before:
        report('Windows found a new USB device without a selectable serial port. Check its driver in Device Manager.')
    else:
        report('Windows did not find a new USB device. Try another data cable or connect directly to another USB port.')
    return ports or {}, set()


def select_port(python, prompt, structured_prompt=None, report=None):
    windows = os.name == 'nt'

    def scan(timeout=5):
        try:
            return scan_ports(python, windows, timeout)
        except (OSError, ValueError, subprocess.SubprocessError):
            print('Could not read the serial ports. Press R to retry.', flush=True)
            return None

    ports, added = scan() or {}, set()
    while True:
        print('Select only the Waveshare ESP32-S3-Touch-AMOLED-2.16. Verify the USB port belongs to the board. '
              'Press Enter to cancel.')
        choices = []
        answers = {}
        for device in sorted(ports, key=lambda port: (port not in added, int(port[3:]) if windows else port)):
            if not windows and not ports[device]['selectable']:
                continue
            port = ports[device]
            answer = str(len(answers) + 1) if port['selectable'] else None
            if answer is not None:
                answers[answer] = device
            entry = {**port, 'answer': answer, 'new': device in added}
            choices.append(entry)
            if not structured_prompt:
                label = '' if port['kind'] == 'usb' else f" — {PORT_LABELS[port['kind']]}"
                print(f"  {answer or '-'}. {device} ({port['description']}){label}"
                      + (' - newly detected' if device in added else ''))
        manual = windows and not answers
        if not answers:
            print('No selectable USB ports. Connect the data cable directly to your computer. '
                  'If necessary, unplug the display, hold BOOT, reconnect USB, then release BOOT. '
                  'Save the matching manufacturer recovery image before flashing.')
            if windows:
                print('D = Find the display by reconnecting it.')
        question = 'Port number (Enter to cancel): ' if answers and not structured_prompt else 'Enter = Cancel. '
        question += 'R = Refresh' + (', D = Find the display by reconnecting it' if windows else '')
        question += (', M = Enter a confirmed COM port' if manual else '') + ': '
        choice = read_answer(
            (lambda text: structured_prompt('port-selection', text, choices=choices, refresh=True,
                                            manual=manual, detect=windows)) if structured_prompt else prompt,
            question, 'port selection').upper()
        if not choice:
            raise ValueError('port selection cancelled; no device accessed')
        if choice == 'R':
            ports, added = scan() or {}, set()
        elif choice == 'D' and windows:
            answer = read_answer((lambda text: structured_prompt('detect-port', text)) if structured_prompt else prompt,
                                 'Unplug the display, then press Enter. Z = Back: ', 'unplug confirmation')
            if not answer:
                ports, added = detect_replug(scan, report or (lambda text: print(text, flush=True)))
        elif choice == 'M' and manual:
            device = read_answer((lambda text: structured_prompt('manual-port', text)) if structured_prompt else prompt,
                                 'Enter the COM port you verified for the display in Device Manager '
                                 '(for example COM5; Enter = cancel): ', 'manual port selection')
            if not device:
                raise ValueError('port selection cancelled; no device accessed')
            if WINDOWS_COM.fullmatch(device):
                device = device.upper()
                if device not in ports or ports[device]['selectable']:
                    return device
            print('Invalid or unavailable COM port. No device was opened.')
        elif choice in answers:
            return answers[choice]
        else:
            raise ValueError('invalid port selection; no device accessed')


def validate_port(port):
    if os.name == 'nt' and not WINDOWS_COM.fullmatch(port):
        raise ValueError('invalid Windows port; use a COM device name such as COM5')
    if not port or port.startswith(('-', '@')) or any(char.isspace() for char in port) or '://' in port:
        raise ValueError('invalid port; use a device name such as COM5 or /dev/ttyACM0')


def flash_command(python, layout, port, clear_settings=False):
    validate_port(port)
    result = [*python, '-u', '-c', GUARDED_FLASH, '--chip', 'esp32s3', '--port', port, 'write_flash']
    for key, value in SETTINGS.items():
        result.extend((f'--{key}', value))
    for offset, name in LAYOUTS[layout].items():
        result.extend((offset, name))
    if clear_settings:
        if layout not in ('baseline', 'ota'):
            raise ValueError('settings reset requires a supported unprotected layout')
        result.extend((SETTINGS_OFFSET, BLANK_SETTINGS))
    return result


def write_with_progress(cmd, cwd):
    # esptool 4.x reports percentages for each image, not for the entire package.
    with subprocess.Popen(cmd, cwd=cwd, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          text=True, errors='replace') as child:
        assert child.stdout is not None  # opened with PIPE
        watchdog_started = False
        for line in child.stdout:
            match = re.search(r'Writing at 0x[0-9a-fA-F]+.*?\(\s*(\d{1,3})\s*%\)', line)
            if match and (percent := int(match[1])) <= 100:
                filled = percent // 5
                print(f'Image [{"#" * filled}{"-" * (20 - filled)}] {percent:3}%  {line.strip()}', flush=True)
            elif line.strip():
                print(line.rstrip(), flush=True)
            if line.strip() == 'Hard resetting with a watchdog...':
                watchdog_started = True
        if child.wait():
            if not watchdog_started:
                raise subprocess.CalledProcessError(child.returncode, cmd)
            # The USB port can disappear while esptool is acknowledging the watchdog write.
            print('Flash write verified. USB disconnected during restart; check that the display boots.', flush=True)


# Keep authorization and writing on the same open serial connection.
GUARDED_FLASH = '''
import os
import sys
for key in list(os.environ):
    if key.startswith('ESPTOOL_'):
        del os.environ[key]
import esptool
from esptool.util import FatalError
if esptool.__version__ != __ESPTOOL_VERSION__:
    sys.exit('Unexpected esptool version. No firmware was written.')
try:
    port = sys.argv[4]
    print('Reading device security settings on ' + port + ' (no flash write)...')
    esp = esptool.get_default_connected_device([port], port, 3, 115200, chip='esp32s3')
    info = esp.get_security_info()
    flags = info['parsed_flags']
    if (info['chip_id'] != 9 or esp.secure_download_mode or info['flash_crypt_cnt'] != 0
            or flags['SECURE_BOOT_EN'] or flags['SECURE_DOWNLOAD_ENABLE']):
        sys.exit('Not an unprotected ESP32-S3. No firmware was written.')
    # A reset through native USB can leave the latched BOOT pin in download mode.
    reset = 'watchdog_reset' if esp.uses_usb_jtag_serial() else 'hard_reset'
    esptool.main([*sys.argv[1:5], '--after', reset, *sys.argv[5:]], esp=esp)
except (FatalError, OSError) as error:
    sys.exit(str(error))
'''.replace('__ESPTOOL_VERSION__', repr(ESPTOOL_VERSION))


def flash(layout, port, folder, prompt=None, structured_prompt=None, *, clear_settings=False, notify=None):
    if port is not None:
        validate_port(port)
    if prompt is None:
        if not (sys.stdin.isatty() and sys.stdout.isatty()):
            raise ValueError('use an interactive terminal to approve USB tool installation')
        prompt = input
    # Guided setup includes the temporary download in its flash confirmation.
    with flash_python(None if structured_prompt else prompt) as python:
        report = (lambda text: notify('notice', text=text)) if notify else None
        port = select_port(python, prompt, structured_prompt, report) if port is None else port
        cmd = flash_command(python, layout, port, clear_settings)
        if clear_settings:
            (Path(folder) / BLANK_SETTINGS).write_bytes(b'\xff' * SETTINGS_SIZE)
        if notify:
            notify('flash-start')
        print(f'Flashing on {port}. Keep USB connected through verification.', flush=True)
        write_with_progress(cmd, cwd=folder)
    print('Flash complete. Check that the display boots.', flush=True)
    return port


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    source = parser.add_mutually_exclusive_group()
    source.add_argument('--bundle', type=Path)
    source.add_argument('--archive', type=Path, help='companion firmware ZIP from a trusted source')
    parser.add_argument('--sha256', help='independently obtained trusted ZIP SHA-256')
    parser.add_argument('--port', help='e.g. COM5 or /dev/ttyACM0; select interactively if omitted with --flash')
    parser.add_argument('--flash', action='store_true', help='write to the selected board after interactive consent; default validates only')
    parser.add_argument('--stdio-prompts', action='store_true', help=argparse.SUPPRESS)
    parser.add_argument('--structured-prompts', action='store_true', help=argparse.SUPPRESS)
    parser.add_argument('--clear-settings', action='store_true', help=argparse.SUPPRESS)
    args = parser.parse_args()
    if sys.version_info < (3, 10):
        parser.error('Python 3.10 or newer is required')
    if args.stdio_prompts and (not args.archive or not args.flash or sys.stdin.isatty() or sys.stdout.isatty()):
        parser.error('--stdio-prompts requires the guided archive flasher with piped input and output')
    if args.structured_prompts and not args.stdio_prompts:
        parser.error('--structured-prompts requires --stdio-prompts')
    if args.clear_settings and not args.structured_prompts:
        parser.error('--clear-settings requires the guided new-display confirmation')
    try:
        if args.archive is not None:
            layout, files = validate_archive(args.archive, args.sha256)
            print(f'Trusted ZIP SHA-256, image checksums and {layout} layout verified.', flush=True,
                  file=sys.stderr if args.stdio_prompts else sys.stdout)
            if not args.flash:
                print('No device accessed.', flush=True)
                return
            with tempfile.TemporaryDirectory() as folder:
                for name in LAYOUTS[layout].values():
                    destination = Path(folder, name)
                    destination.parent.mkdir(parents=True, exist_ok=True)
                    destination.write_bytes(files[name])
                if args.stdio_prompts:
                    protocol = sys.stdout

                    def prompt(question):
                        sys.stdout.flush()  # Flush the port list before asking Node to read the answer.
                        print(question, file=protocol, flush=True)
                        return input()

                    def structured_prompt(step, question, **options):
                        return prompt(json.dumps(dict(type='prompt', step=step, question=question, **options)))

                    def notify(event, **details):
                        print(json.dumps(dict(type=event, **details)), file=protocol, flush=True)

                    with redirect_stdout(sys.stderr):
                        flashed_port = flash(layout, args.port, folder, prompt,
                                             structured_prompt if args.structured_prompts else None,
                                             clear_settings=args.clear_settings,
                                             notify=notify if args.structured_prompts else None)
                    if args.structured_prompts:
                        print(json.dumps(dict(type='flash-complete', port=flashed_port)), file=protocol, flush=True)
                else:
                    flash(layout, args.port, folder)
            return
        if args.sha256 is not None:
            parser.error('--sha256 requires --archive')
        bundle = (args.bundle or Path(__file__).resolve().parent).resolve(strict=True)
        layout = validate_bundle(bundle)
        print(f'USB package checksums and {layout} layout verified.', flush=True)
        if layout == 'protected':
            if args.flash:
                raise ValueError('protected package is validation-only; separate owner-approved provisioning is required')
            print('No device accessed. Plaintext images are not flashable by this installer.', flush=True)
            return
        if layout == 'ota':
            print('OTA USB flash resets slot selection to the factory image; this is not an in-place update.', flush=True)
        if args.flash:
            flash(layout, args.port, bundle)
        else:
            print('No device accessed. Add --flash only for the Waveshare 2.16-inch board after securing recovery.')
    except KeyboardInterrupt:
        parser.exit(130, '\nInstallation interrupted.\n')
    except subprocess.CalledProcessError as exc:
        parser.exit(1, f'Installation failed: USB tool exited with status {exc.returncode}.\n')
    except (OSError, ValueError, KeyError, TypeError, RuntimeError, zipfile.BadZipFile, subprocess.SubprocessError) as exc:
        parser.exit(1, f'Installation failed: {exc}\n')


if __name__ == '__main__':
    main()
