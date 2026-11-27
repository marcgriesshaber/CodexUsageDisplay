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
SETTINGS = {'flash_mode': 'dio', 'flash_size': '16MB', 'flash_freq': '80m'}


def command(bundle, port):
    args = json.loads((bundle / 'flasher_args.json').read_text(encoding='utf-8'))
    if (args['flash_files'] != FILES or args['flash_settings'] != SETTINGS
            or args['extra_esptool_args']['chip'] != 'esp32s3'):
        raise ValueError('unexpected chip, flash settings or USB layout')
    checksums = {}
    for line in (bundle / 'SHA256SUMS').read_text(encoding='ascii').splitlines():
        digest, name = line.split(maxsplit=1)
        if name in checksums or not re.fullmatch(r'[a-f0-9]{64}', digest):
            raise ValueError('invalid SHA256SUMS')
        checksums[name] = digest
    for name in ['flasher_args.json', *FILES.values()]:
        path = (bundle / name).resolve(strict=True)
        if not path.is_relative_to(bundle):
            raise ValueError(f'file outside package: {name}')
        data = path.read_bytes()
        if not data or hashlib.sha256(data).hexdigest() != checksums.get(name):
            raise ValueError(f'checksum mismatch: {name}')
    result = [sys.executable, '-m', 'esptool', '--chip', 'esp32s3', '--port', port, 'write_flash']
    for key, value in SETTINGS.items():
        result.extend((f'--{key}', value))
    for offset, name in FILES.items():
        result.extend((offset, name))
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--bundle', type=Path, default=Path(__file__).resolve().parent)
    parser.add_argument('--port', required=True, help='Windows: COM5; Linux: /dev/ttyACM0')
    parser.add_argument('--flash', action='store_true', help='write to the specified board; default validates only')
    args = parser.parse_args()
    try:
        bundle = args.bundle.resolve(strict=True)
        cmd = command(bundle, args.port)
        print('USB package checksums and layout verified.', flush=True)
        if args.flash:
            subprocess.run(cmd, cwd=bundle, check=True)
        else:
            print('No device accessed. Add --flash only for the Waveshare 2.16-inch board after securing recovery.')
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f'Installation failed: {exc}\n')


if __name__ == '__main__':
    main()
