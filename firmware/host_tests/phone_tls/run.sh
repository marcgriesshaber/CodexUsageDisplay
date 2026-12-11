#!/usr/bin/env bash
# Native host test; run in the pinned ESP-IDF 5.5.5 image (see README).
set -euo pipefail
: "${IDF_PATH:?Set IDF_PATH to ESP-IDF 5.5.5 (see README.md)}"
here=$(cd -- "$(dirname -- "$0")" && pwd)
root=$(cd -- "$here/../../.." && pwd)
python3 - "$IDF_PATH" <<'PY'
import pathlib, re, sys
version = (pathlib.Path(sys.argv[1]) / 'tools/cmake/version.cmake').read_text()
for part, value in [('MAJOR', '5'), ('MINOR', '5'), ('PATCH', '5')]:
    if not re.search(r'set\(IDF_VERSION_' + part + r'\s+' + value + r'\)', version):
        sys.exit('Requires pinned ESP-IDF 5.5.5')
PY
umask 077
ulimit -c 0
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
mbed="$IDF_PATH/components/mbedtls/mbedtls"
# Use the SDK's real mbedTLS sources and upstream native configuration.
# This tests certificate generation, not ESP32 hardware/PSA integration.
cmake -S "$mbed" -B crypto -DENABLE_TESTING=OFF -DENABLE_PROGRAMS=OFF >build.log 2>&1 || { cat build.log; exit 1; }
cmake --build crypto --target mbedx509 mbedcrypto -j4 >>build.log 2>&1 || { cat build.log; exit 1; }
cc -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -pthread \
    -I"$here/stubs" -I"$root/firmware/main" -I"$mbed/include" \
    "$here/test.c" "$root/firmware/main/meter_phone_tls.c" \
    crypto/library/libmbedx509.a crypto/library/libmbedcrypto.a -o test
./test
python3 - <<'PY'
import subprocess

def openssl(*args):
    p = subprocess.run(['openssl', *args], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if p.returncode:
        raise SystemExit('FAIL OpenSSL: ' + ' '.join(args))
    return p.stdout

def reject(*args):
    p = subprocess.run(['openssl', *args], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    if not p.returncode:
        raise SystemExit('FAIL OpenSSL accepted invalid identity/purpose/trust')

for name, ip in [('first', '192.0.2.10'), ('moved', '192.0.2.11'),
                 ('other', '192.0.2.10'), ('reset', '192.0.2.11')]:
    leaf, ca, key = [f'{name}-{part}.pem' for part in ('leaf', 'ca', 'key')]
    trust = ['verify', '-CAfile', ca, '-no-CApath', '-no-CAstore']
    openssl(*trust, '-check_ss_sig', ca)
    openssl(*trust, '-purpose', 'sslserver', '-verify_ip', ip, leaf)
    reject(*trust, '-purpose', 'sslserver', '-verify_ip', '192.0.2.99', leaf)
    reject(*trust, '-purpose', 'sslclient', leaf)
    san = openssl('x509', '-in', leaf, '-noout', '-ext', 'subjectAltName')
    eku = openssl('x509', '-in', leaf, '-noout', '-ext', 'extendedKeyUsage')
    if f'IP Address:{ip}'.encode() not in san or b'TLS Web Server Authentication' not in eku:
        raise SystemExit('FAIL explicit SAN/EKU extensions')
    cert_pub = openssl('x509', '-in', leaf, '-pubkey', '-noout')
    key_pub = openssl('pkey', '-in', key, '-pubout')
    if cert_pub != key_pub:
        raise SystemExit('FAIL TLS certificate/key mismatch')
    openssl('pkey', '-in', key, '-check', '-noout')
for name in ('moved', 'other', 'reset'):
    reject('verify', '-CAfile', 'first-ca.pem', '-no-CApath', '-no-CAstore', f'{name}-leaf.pem')
print('PASS OpenSSL CA signatures, chains, IP SAN, server EKU, key match, old/wrong trust rejection')
PY
