"""Validate an ESP32-S3 USB package before flashing (never erases all flash)."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys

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


def command(bundle, port):
    manifest = read_file(bundle, 'flasher_args.json')
    layout = flash_layout(manifest)
    checksums = {}
    for line in read_file(bundle, 'SHA256SUMS').decode('ascii').splitlines():
        digest, name = line.split(maxsplit=1)
        if name in checksums or not re.fullmatch(r'[a-f0-9]{64}', digest):
            raise ValueError('invalid SHA256SUMS')
        checksums[name] = digest
    files = {'flasher_args.json': manifest}
    for name in ['flasher_args.json', 'flash_args', *LAYOUTS[layout].values()]:
        data = files[name] if name in files else read_file(bundle, name)
        if not data or hashlib.sha256(data).hexdigest() != checksums.get(name):
            raise ValueError(f'checksum mismatch: {name}')
        files[name] = data
    validate_images(layout, files)
    if layout == 'protected':
        return layout, None
    result = [sys.executable, '-m', 'esptool', '--chip', 'esp32s3', '--port', port, 'write_flash']
    for key, value in SETTINGS.items():
        result.extend((f'--{key}', value))
    for offset, name in LAYOUTS[layout].items():
        result.extend((offset, name))
    return layout, result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--bundle', type=Path, default=Path(__file__).resolve().parent)
    parser.add_argument('--port', required=True, help='Windows: COM5; Linux: /dev/ttyACM0')
    parser.add_argument('--flash', action='store_true', help='write to the specified board; default validates only')
    args = parser.parse_args()
    try:
        bundle = args.bundle.resolve(strict=True)
        layout, cmd = command(bundle, args.port)
        print(f'USB package checksums and {layout} layout verified.', flush=True)
        if cmd is None:
            if args.flash:
                raise ValueError('protected package is validation-only; separate owner-approved provisioning is required')
            print('No device accessed. Plaintext images are not flashable by this installer.', flush=True)
            return
        if layout == 'ota':
            print('OTA USB flash resets slot selection to the factory image; this is not an in-place update.', flush=True)
        if args.flash:
            subprocess.run(cmd, cwd=bundle, check=True)
        else:
            print('No device accessed. Add --flash only for the Waveshare 2.16-inch board after securing recovery.')
    except (OSError, ValueError, KeyError, TypeError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f'Installation failed: {exc}\n')


if __name__ == '__main__':
    main()
