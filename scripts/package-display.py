"""Package a fixed-layout ESP-IDF build for the USB installer."""
import argparse
import hashlib
import json
from pathlib import Path
import runpy
import zipfile

ROOT = Path(__file__).resolve().parents[1]
INSTALLER = ROOT / 'scripts/install-display.py'


def validate_protected_config(config):
    enabled = ('METER_WIFI_STANDALONE', 'METER_OTA_ENABLED', 'BOOTLOADER_APP_ROLLBACK_ENABLE',
               'MBEDTLS_CERTIFICATE_BUNDLE', 'SECURE_FLASH_ENC_ENABLED', 'SECURE_FLASH_ENCRYPTION_MODE_RELEASE',
               'SECURE_FLASH_CHECK_ENC_EN_IN_APP', 'NVS_ENCRYPTION', 'NVS_SEC_KEY_PROTECT_USING_FLASH_ENC',
               'ESP_COREDUMP_ENABLE_TO_NONE')
    disabled = ('SECURE_BOOT', 'ESP_COREDUMP_ENABLE_TO_FLASH', 'ESP_COREDUMP_ENABLE_TO_UART', 'EFUSE_VIRTUAL')
    for values, expected in ((enabled, True), (disabled, False)):
        for flag in values:
            if config.get(flag, False) is not expected:
                raise ValueError(f'unexpected resolved protected config: {flag}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--layout', choices=('baseline', 'ota', 'protected'), default='baseline')
    args = parser.parse_args()
    installer = runpy.run_path(str(INSTALLER))
    try:
        build = args.build.resolve(strict=True)
        manifest = installer['read_file'](build, 'flasher_args.json')
        layout = installer['flash_layout'](manifest, args.layout)
        if layout == 'protected':
            validate_protected_config(json.loads(installer['read_file'](build, 'config/sdkconfig.json')))
        contents = {'flasher_args.json': manifest}
        contents.update({name: installer['read_file'](build, name)
                         for name in ['flash_args', *installer['LAYOUTS'][layout].values()]})
        installer['validate_images'](layout, contents)
    except (OSError, ValueError, KeyError, TypeError) as exc:
        parser.error(str(exc))
    contents.update({name: path.read_bytes() for name, path in {
        'install-display.py': INSTALLER,
        'README.md': ROOT / 'docs' / ('PROVISIONING.md' if layout == 'protected' else 'INSTALLATION.md'),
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
