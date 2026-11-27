"""Package an ESP-IDF baseline build for the USB installer."""
import argparse
import hashlib
import json
from pathlib import Path
import zipfile

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    manifest = args.build / 'flasher_args.json'
    settings = json.loads(manifest.read_text(encoding='utf-8'))
    flash_files = {
        '0x0': 'bootloader/bootloader.bin',
        '0x8000': 'partition_table/partition-table.bin',
        '0x10000': 'codex_usage_meter.bin',
    }
    if settings['flash_files'] != flash_files:
        parser.error('unexpected flash layout')
    paths = [(name, path) for name, path in {
        **{name: args.build / name for name in ['flasher_args.json', 'flash_args', *flash_files.values()]},
        'install-display.py': ROOT / 'scripts/install-display.py',
        'README.md': ROOT / 'docs/INSTALLATION.md',
        'LICENSE': ROOT / 'LICENSE',
        'THIRD_PARTY_NOTICES.md': ROOT / 'THIRD_PARTY_NOTICES.md',
    }.items()]
    contents = {name: path.read_bytes() for name, path in paths}
    if not all(contents.values()):
        parser.error('empty package file')
    sums = ''.join(f'{hashlib.sha256(data).hexdigest()}  {name}\n' for name, data in contents.items())
    with zipfile.ZipFile(args.output, 'w', zipfile.ZIP_DEFLATED) as bundle:
        for name, data in contents.items():
            bundle.writestr(name, data)
        bundle.writestr('SHA256SUMS', sums)


if __name__ == '__main__':
    main()
