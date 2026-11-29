#!/usr/bin/env python3
"""Run the companion setup wizard from a verified public GitHub release."""

import argparse
import hashlib
import http.client
import json
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import sys
import tempfile
from urllib.error import HTTPError
from urllib.parse import quote, urlsplit
from urllib.request import HTTPRedirectHandler, Request, build_opener
import zipfile
import zlib

REPO = 'marcgriesshaber/CodexUsageDisplay'
API = f'https://api.github.com/repos/{REPO}/releases'
DOWNLOAD = f'https://github.com/{REPO}/releases/download'
RUNTIME = 'CodexMeter-Setup.zip'
MAX_DOWNLOAD = 32 * 1024 * 1024
MAX_EXPANDED = 128 * 1024 * 1024
MAX_ENTRIES = 1024
WINDOWS_DEVICE = re.compile(r'(?i)(?:CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])')


class ReleaseRedirects(HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        destination = urlsplit(newurl)
        if (urlsplit(req.full_url).netloc == 'api.github.com' or destination.scheme != 'https'
                or destination.netloc not in ('release-assets.githubusercontent.com', 'objects.githubusercontent.com')):
            if fp is not None:
                fp.close()
            raise ValueError('Unexpected GitHub release redirect')
        return super().redirect_request(req, fp, code, msg, headers, newurl)


urlopen = build_opener(ReleaseRedirects()).open


def api_json(suffix):
    request = Request(API + suffix, headers={'Accept': 'application/vnd.github+json',
                                            'X-GitHub-Api-Version': '2022-11-28'})
    with urlopen(request, timeout=30) as response:
        data = response.read(8 * 1024 * 1024 + 1)
        if len(data) > 8 * 1024 * 1024:
            raise ValueError('GitHub release metadata exceeds size limit')
        return json.loads(data), 'rel="next"' in response.headers.get('Link', '')


def select_release(preview):
    channel = 'published' if preview else 'stable'
    missing = f'No {channel} release found at {REPO}.'
    if not preview:
        missing += ' To allow a prerelease, explicitly rerun with --preview.'
    try:
        if preview:
            newest = None
            page, more = 1, True
            while more:
                releases, more = api_json(f'?per_page=100&page={page}')
                for release in releases:
                    if not release.get('draft') and release.get('published_at') and (
                            newest is None or release['published_at'] > newest['published_at']):
                        newest = release
                page += 1
            if newest is not None:
                return newest
        else:
            release, _ = api_json('/latest')
            if not release.get('draft') and not release.get('prerelease') and release.get('published_at'):
                return release
    except HTTPError as error:
        if error.code != 404:
            raise
        error.close()
    raise ValueError(missing)


def release_asset(release, *names):
    for name in names:
        matches = [asset for asset in release['assets'] if asset['name'] == name]
        if not matches:
            continue
        if len(matches) != 1 or matches[0].get('state') != 'uploaded':
            raise ValueError(f'Expected one uploaded asset named {name}')
        asset = matches[0]
        digest = re.fullmatch(r'sha256:([0-9a-fA-F]{64})', asset.get('digest') or '')
        if not digest:
            raise ValueError(f'GitHub did not supply a valid SHA-256 for {name}')
        if type(asset.get('size')) is not int or not 0 < asset['size'] <= MAX_DOWNLOAD:
            raise ValueError(f'Unexpected GitHub asset size for {name}')
        return name, digest[1].lower(), asset['size']
    raise ValueError(f"Release {release['tag_name']} is missing {' or '.join(names)}")


def download(tag, asset, folder):
    name, expected, size = asset
    target = folder / name
    url = f'{DOWNLOAD}/{quote(tag, safe="")}/{quote(name, safe="")}'
    digest = hashlib.sha256()
    remaining = size
    with urlopen(url, timeout=30) as response, target.open('xb') as output:
        while chunk := response.read(min(65536, remaining + 1)):
            remaining -= len(chunk)
            if remaining < 0:
                raise ValueError(f'Download exceeds GitHub asset size: {name}')
            digest.update(chunk)
            output.write(chunk)
    if remaining or digest.hexdigest() != expected:
        raise ValueError(f'Download did not match GitHub size and SHA-256: {name}')
    return target


def extract_runtime(archive, destination):
    # Track implied directories too: case aliases can collide on Windows and macOS.
    paths = {}
    seen = set()
    with zipfile.ZipFile(archive) as zipped:
        members = zipped.infolist()
        if len(members) > MAX_ENTRIES or sum(m.file_size for m in members) > MAX_EXPANDED:
            raise ValueError('Runtime ZIP exceeds extraction limits')
        for member in members:
            name = member.orig_filename
            directory = name.endswith('/')
            parts = (name[:-1] if directory else name).split('/')
            mode = stat.S_IFMT(member.external_attr >> 16)
            if (len(parts) > 16 or any(not re.fullmatch(r'[A-Za-z0-9_.+ -]{1,128}', part)
                                       or part.startswith(' ') or part.endswith(('.', ' '))
                                       or WINDOWS_DEVICE.fullmatch(part.split('.')[0].rstrip())
                                       for part in parts)
                    or mode not in (0, stat.S_IFDIR if directory else stat.S_IFREG)
                    or (directory and member.file_size)
                    or member.flag_bits & 1
                    or member.compress_type not in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED)):
                raise ValueError(f'Unsafe runtime ZIP entry: {name!r}')
            for depth in range(1, len(parts) + 1):
                path = '/'.join(parts[:depth])
                key = path.lower()
                entry = (path, directory or depth < len(parts))
                if paths.setdefault(key, entry) != entry:
                    raise ValueError(f'Conflicting runtime ZIP entry: {name!r}')
            key = '/'.join(parts).lower()
            if key in seen:
                raise ValueError(f'Duplicate runtime ZIP entry: {name!r}')
            seen.add(key)
            target = destination.joinpath(*parts)
            if directory:
                target.mkdir(parents=True, exist_ok=True)
            else:
                target.parent.mkdir(parents=True, exist_ok=True)
                with zipped.open(member) as source, target.open('xb') as output:
                    shutil.copyfileobj(source, output, 65536)
    if not (destination / 'scripts' / 'setup.mjs').is_file():
        raise ValueError(f'{RUNTIME} is missing scripts/setup.mjs')


def owner_directory():
    if os.name == 'nt':
        home = Path.home()
    else:
        from pwd import getpwuid
        home = Path(getpwuid(os.getuid()).pw_dir)
    folder = home / '.codex-meter-releases'
    folder.mkdir(mode=0o700, exist_ok=True)
    info = folder.lstat()
    if (not stat.S_ISDIR(info.st_mode)
            or getattr(info, 'st_file_attributes', 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT
            or (os.name != 'nt' and (info.st_uid != os.getuid() or info.st_mode & 0o077))):
        raise ValueError(f'Refusing to use a non-private runtime directory: {folder}')
    return folder


def run(args):
    release = select_release(args.preview)
    tag = release['tag_name']
    if not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9._+-]{0,127}', tag):
        raise ValueError('Unsupported GitHub release tag')
    firmware = None if args.skip_flash else release_asset(
        release, f'CodexUsageDisplay-{tag}-USB-baseline.zip', f'CodexUsageDisplay-{tag}-USB-preview.zip')
    runtime = release_asset(release, RUNTIME)
    executable = 'node.exe' if os.name == 'nt' else 'node'
    node = next((found for entry in os.get_exec_path() if Path(entry).is_absolute()
                 if (found := shutil.which(str(Path(entry) / executable)))), None)
    if not node:
        raise ValueError('Install Node.js 20+ and put it on PATH')
    if not args.dry_run:
        if not (sys.stdin.isatty() and sys.stdout.isatty()):
            raise ValueError('Run setup in an interactive terminal or use --dry-run')
        if not args.flash_only and os.name != 'nt' and os.getuid() == 0:
            raise ValueError('Run setup as the signed-in Codex owner, not root or sudo')
    with tempfile.TemporaryDirectory(prefix='codex-meter-download-') as temp:
        temp = Path(temp)
        runtime_zip = download(tag, runtime, temp)
        wizard_args = [f'--{flag}' for flag in ('dry-run', 'skip-flash', 'flash-only', 'skip-pairing')
                       if getattr(args, flag.replace('-', '_'))]
        if args.port is not None:
            wizard_args.append(f'--port={args.port}')
        if firmware is not None:
            bundle = download(tag, firmware, temp)
            wizard_args.extend(['--bundle', str(bundle), '--sha256', firmware[1]])
        root = Path(tempfile.mkdtemp(prefix=f'{tag}-', dir=temp if args.dry_run else owner_directory()))
        try:
            extract_runtime(runtime_zip, root)
        except BaseException:
            shutil.rmtree(root)
            raise
        if not args.dry_run:
            print(f'Verified companion runtime: {root}', flush=True)
        blocked = {'NODE_OPTIONS', 'NODE_PATH'}
        if os.name == 'nt':
            blocked |= {'PYLAUNCHER_ALLOW_INSTALL', 'PYLAUNCHER_ALWAYS_INSTALL', 'PYTHON_MANAGER_AUTOMATIC_INSTALL'}
        env = {key: value for key, value in os.environ.items() if key.upper() not in blocked}
        if os.name == 'nt':
            env['PYTHON_MANAGER_AUTOMATIC_INSTALL'] = 'false'
        return subprocess.run([node, str(root / 'scripts' / 'setup.mjs'), *wizard_args],
                              cwd=root, env=env, check=False).returncode


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument('--preview', action='store_true', help='allow the newest published release, including prereleases')
    parser.add_argument('--dry-run', action='store_true', help='verify the selected release and run setup without installing')
    flash = parser.add_mutually_exclusive_group()
    flash.add_argument('--skip-flash', action='store_true')
    flash.add_argument('--flash-only', action='store_true')
    parser.add_argument('--skip-pairing', action='store_true')
    parser.add_argument('--port', metavar='USB_PORT')
    args = parser.parse_args(argv)
    if args.skip_flash and args.port is not None:
        parser.error('--port cannot be used with --skip-flash')
    try:
        return run(args)
    except (OSError, ValueError, TypeError, KeyError, RuntimeError, http.client.HTTPException,
            zipfile.BadZipFile, zlib.error) as error:
        print(f'Release setup stopped: {error}', file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        return 130


if __name__ == '__main__':
    sys.exit(main())
