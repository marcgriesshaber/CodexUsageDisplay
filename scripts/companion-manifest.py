"""Write canonical bytes for offline signing; never open a signing key."""
import argparse
import hashlib
from pathlib import Path
import runpy


if __name__ == '__main__':
    api = runpy.run_path(str(Path(__file__).with_name('release-install.py')))
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('tag')
    parser.add_argument('archive', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    if (not api['semver'](args.tag) or args.archive.name != api['RUNTIME']
            or not 0 < args.archive.stat().st_size <= api['MAX_DOWNLOAD']):
        parser.error('Expected an exact semantic release tag and bounded CodexMeter-Setup.zip')
    data = args.archive.read_bytes()
    with args.output.open('xb') as out:
        out.write(api['manifest_bytes'](args.tag, hashlib.sha256(data).hexdigest(), len(data)))
