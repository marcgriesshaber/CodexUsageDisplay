"""Package a fixed-layout ESP-IDF build for the USB installer."""
import argparse
import hashlib
from pathlib import Path
import runpy
import zipfile

ROOT = Path(__file__).resolve().parents[1]
INSTALLER = ROOT / 'scripts/install-display.py'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--layout', choices=('baseline', 'ota'), default='baseline')
    args = parser.parse_args()
    installer = runpy.run_path(str(INSTALLER))
    try:
        build = args.build.resolve(strict=True)
        manifest = installer['read_file'](build, 'flasher_args.json')
        layout = installer['flash_layout'](manifest, args.layout)
        contents = {'flasher_args.json': manifest}
        contents.update({name: installer['read_file'](build, name)
                         for name in ['flash_args', *installer['LAYOUTS'][layout].values()]})
        installer['validate_images'](layout, contents)
    except (OSError, ValueError, KeyError, TypeError) as exc:
        parser.error(str(exc))
    contents.update({name: path.read_bytes() for name, path in {
        'install-display.py': INSTALLER,
        'README.md': ROOT / 'docs/INSTALLATION.md',
        'LICENSE': ROOT / 'LICENSE',
        'THIRD_PARTY_NOTICES.md': ROOT / 'THIRD_PARTY_NOTICES.md',
    }.items()})
    if not all(contents.values()):
        parser.error('empty package file')
    sums = ''.join(f'{hashlib.sha256(data).hexdigest()}  {name}\n' for name, data in contents.items())
    with zipfile.ZipFile(args.output, 'w', zipfile.ZIP_DEFLATED) as bundle:
        for name, data in contents.items():
            bundle.writestr(name, data)
        bundle.writestr('SHA256SUMS', sums)


if __name__ == '__main__':
    main()
