"""Build or verify the detached signature for a stable CodexUsageDisplay OTA image."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess

IMAGE = 'codex_usage_meter.bin'
BOARD = 'waveshare-esp32-s3-touch-amoled-2.16'
MANIFEST = 'ota-manifest.json'
SIGNATURE = 'ota-manifest.sig'
VERSION = r'(?:0|[1-9][0-9]{0,5})(?:\.(?:0|[1-9][0-9]{0,5})){2}'


def openssl(*args, **kwargs):
    return subprocess.run(['openssl', *map(str, args)], check=True, **kwargs)


def manifest(folder, version, layout):
    if not re.fullmatch(VERSION, version):
        raise ValueError('expected stable MAJOR.MINOR.PATCH')
    path = folder / IMAGE
    size = path.stat().st_size
    if not 0 < size < 4 * 1024 * 1024:
        raise ValueError('image does not fit the OTA slot')
    with path.open('rb') as image:
        if image.read(1) != b'\xe9':
            raise ValueError('expected an ESP image')
        image.seek(12)
        if image.read(2) != (9).to_bytes(2, 'little'):
            raise ValueError('expected ESP32-S3 chip ID')
        image.seek(32)
        desc = image.read(80)
        if (len(desc) != 80 or desc[:4] != b'\x32\x54\xcd\xab'
                or desc[48:80].split(b'\0', 1)[0] != b'codex_usage_meter'
                or desc[16:48].split(b'\0', 1)[0] != version.encode('ascii')):
            raise ValueError('embedded firmware version does not match')
        image.seek(0)
        digest = hashlib.file_digest(image, 'sha256').hexdigest()
    result = dict(schema=2, board=BOARD, layout=layout, version=version, image=IMAGE, size=size, sha256=digest)
    return (json.dumps(result, sort_keys=True, separators=(',', ':')) + '\n').encode('ascii')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mode', choices=('sign', 'verify'))
    parser.add_argument('--directory', type=Path, required=True)
    parser.add_argument('--version', required=True)
    parser.add_argument('--layout', choices=('ota', 'protected'), default='ota')
    parser.add_argument('--key', type=Path, required=True, help='PEM private key for sign; PEM public key for verify')
    args = parser.parse_args()
    folder = args.directory
    key_flags = ('-pubin',) if args.mode == 'verify' else ()
    try:
        key = args.key.resolve(strict=True)
        if key.is_relative_to(folder.resolve()):
            raise ValueError('keep keys outside the artifact directory')
        public = openssl('pkey', *key_flags, '-in', key, '-pubout', stdout=subprocess.PIPE).stdout
        result = openssl('ec', '-pubin', '-text', '-noout', input=public, stdout=subprocess.PIPE)
        if b'ASN1 OID: prime256v1' not in result.stdout.splitlines():
            raise ValueError('expected a P-256 key')
        data = manifest(folder, args.version, args.layout)
        path, sig = folder / MANIFEST, folder / SIGNATURE
        if args.mode == 'sign':
            if path.exists() or sig.exists():
                raise ValueError('refusing to overwrite existing manifest or signature')
            path.write_bytes(data)
            openssl('dgst', '-sha256', '-sign', key, '-out', sig, path)
        else:
            if path.read_bytes() != data:
                raise ValueError('manifest does not match the image, board, layout or version')
            openssl('dgst', '-sha256', '-verify', key, '-signature', sig, path)
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f'OTA artifact error: {exc}\n')


if __name__ == '__main__':
    main()
