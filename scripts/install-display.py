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
        if flash_layout(archive.read('flasher_args.json')) != 'baseline' or 'ota_data_initial.bin' in names:
            raise ValueError('only the baseline USB layout is supported; protected/OTA packages are not flashable here')
        return validated_files(archive.read)[1]


def read_answer(prompt, question, step):
    try:
        return prompt(question).strip()
    except EOFError as exc:
        raise ValueError(f'input closed before {step}; no device accessed') from exc


@contextmanager
def flash_python(prompt):
    package = f'esptool=={ESPTOOL_VERSION}'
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


def select_port(python, prompt):
    output = subprocess.check_output([*python, '-c', 'import json; from serial.tools.list_ports import comports; '
                                      'print(json.dumps(sorted((p.device, p.description) for p in comports() '
                                      'if p.vid is not None and p.pid is not None)))'], stdin=subprocess.DEVNULL, timeout=15)
    ports = json.loads(output)
    if not ports:
        raise ValueError('no USB serial ports found; check the USB data cable and boot mode, or specify --port')
    print('Select the port of your Waveshare ESP32-S3-Touch-AMOLED-2.16. USB entries are not board identification.')
    for number, (device, description) in enumerate(ports, start=1):
        print(f'  {number}. {device} ({description})')
    choice = read_answer(prompt, 'Port number (Enter to cancel): ', 'port selection')
    if not choice:
        raise ValueError('port selection cancelled; no device accessed')
    for number, (device, _) in enumerate(ports, start=1):
        if choice == str(number):
            return device
    raise ValueError('invalid port selection; no device accessed')


def validate_port(port):
    if not port or port.startswith(('-', '@')) or any(char.isspace() for char in port) or '://' in port:
        raise ValueError('invalid port; use a device name such as COM5 or /dev/ttyACM0')


def flash_command(python, layout, port):
    validate_port(port)
    result = [*python, '-u', '-c', GUARDED_FLASH, '--chip', 'esp32s3', '--port', port, 'write_flash']
    for key, value in SETTINGS.items():
        result.extend((f'--{key}', value))
    for offset, name in LAYOUTS[layout].items():
        result.extend((offset, name))
    return result


def write_with_progress(cmd, cwd):
    # esptool 4.x reports percentages for each image, not for the entire package.
    with subprocess.Popen(cmd, cwd=cwd, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          text=True, errors='replace') as child:
        assert child.stdout is not None  # opened with PIPE
        for line in child.stdout:
            match = re.search(r'Writing at 0x[0-9a-fA-F]+.*?\(\s*(\d{1,3})\s*%\)', line)
            if match and (percent := int(match[1])) <= 100:
                filled = percent // 5
                print(f'Image [{"#" * filled}{"-" * (20 - filled)}] {percent:3}%  {line.strip()}', flush=True)
            elif line.strip():
                print(line.rstrip(), flush=True)
        if child.wait():
            raise subprocess.CalledProcessError(child.returncode, cmd)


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
    esptool.main([*sys.argv[1:5], '--after', 'hard_reset', *sys.argv[5:]], esp=esp)
except (FatalError, OSError) as error:
    sys.exit(str(error))
'''.replace('__ESPTOOL_VERSION__', repr(ESPTOOL_VERSION))


def flash(layout, port, folder, prompt=None):
    if port is not None:
        validate_port(port)
    if prompt is None:
        if not (sys.stdin.isatty() and sys.stdout.isatty()):
            raise ValueError('use an interactive terminal to approve USB tool installation')
        prompt = input
    with flash_python(prompt) as python:
        port = select_port(python, prompt) if port is None else port
        cmd = flash_command(python, layout, port)
        print(f'Flashing on {port}. Keep USB connected through verification.', flush=True)
        write_with_progress(cmd, cwd=folder)
    print('Flash complete. Check that the display boots.', flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    source = parser.add_mutually_exclusive_group()
    source.add_argument('--bundle', type=Path)
    source.add_argument('--archive', type=Path, help='baseline ZIP from a trusted source')
    parser.add_argument('--sha256', help='independently obtained trusted ZIP SHA-256')
    parser.add_argument('--port', help='e.g. COM5 or /dev/ttyACM0; select interactively if omitted with --flash')
    parser.add_argument('--flash', action='store_true', help='write to the selected board after interactive consent; default validates only')
    parser.add_argument('--stdio-prompts', action='store_true', help=argparse.SUPPRESS)
    args = parser.parse_args()
    if sys.version_info < (3, 10):
        parser.error('Python 3.10 or newer is required')
    if args.stdio_prompts and (not args.archive or not args.flash or sys.stdin.isatty() or sys.stdout.isatty()):
        parser.error('--stdio-prompts requires the guided archive flasher with piped input and output')
    try:
        if args.archive is not None:
            files = validate_archive(args.archive, args.sha256)
            print('Trusted ZIP SHA-256, image checksums and baseline layout verified.', flush=True,
                  file=sys.stderr if args.stdio_prompts else sys.stdout)
            if not args.flash:
                print('No device accessed.', flush=True)
                return
            with tempfile.TemporaryDirectory() as folder:
                for name in FILES.values():
                    destination = Path(folder, name)
                    destination.parent.mkdir(parents=True, exist_ok=True)
                    destination.write_bytes(files[name])
                if args.stdio_prompts:
                    protocol = sys.stdout

                    def prompt(question):
                        sys.stdout.flush()  # Flush the port list before asking Node to read the answer.
                        print(question, file=protocol, flush=True)
                        return input()

                    with redirect_stdout(sys.stderr):
                        flash('baseline', args.port, folder, prompt)
                else:
                    flash('baseline', args.port, folder)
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
