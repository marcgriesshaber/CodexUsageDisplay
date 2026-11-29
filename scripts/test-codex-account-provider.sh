#!/usr/bin/env bash
# Exercise the RFC 8628 adapter through the real worker with offline HTTP fixtures.
set -euo pipefail
cd "$(dirname "$0")/.."
t=$(mktemp -d); trap 'rm -rf -- "$t"' EXIT
json="${IDF_PATH:?point IDF_PATH to the pinned ESP-IDF tree}/components/json/cJSON"
common=(-std=c11 -O2 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all
    -Ifirmware/main -Iui-simulator/compat -I"$json"
    firmware/main/meter_codex_{account_provider,account_worker,login,fetch,poll,usage}.c
    "$json/cJSON.c" firmware/host_tests/codex/account_provider_test.c)
"${CC:-cc}" "${common[@]}" -o "$t/disabled"
"$t/disabled" disabled
oauth=(-DMETER_CODEX_OAUTH_APPROVED=1 '-DMETER_CODEX_OAUTH_CLIENT_ID="meter+test&="'
    '-DMETER_CODEX_OAUTH_SCOPE="quota.read offline_access"')
"${CC:-cc}" "${common[@]}" "${oauth[@]}" \
    '-DMETER_CODEX_OAUTH_DEVICE_URL="https://issuer.example/device"' \
    '-DMETER_CODEX_OAUTH_TOKEN_URL="https://issuer.example/token"' \
    '-DMETER_CODEX_OAUTH_VERIFICATION_URI="https://issuer.example/activate"' -o "$t/provider"
"$t/provider"

# Pass --tls on a host with OpenSSL headers to exercise the actual injected POST.
if [[ ${1:-} == --tls ]]; then
    parser="$IDF_PATH/components/http_parser"
    tests=firmware/host_tests
    "${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Wno-implicit-fallthrough \
        -fsanitize=undefined -fno-sanitize-recover=all -Ifirmware/main -I"$tests/codex_https/stubs" \
        -Iui-simulator/compat -I"$parser" "${oauth[@]}" \
        -DMETER_CODEX_HTTPS_POST_TEST_PORT=18443 \
        '-DMETER_CODEX_OAUTH_DEVICE_URL="https://localhost/fixture/device"' \
        '-DMETER_CODEX_OAUTH_TOKEN_URL="https://localhost/fixture/token"' \
        '-DMETER_CODEX_OAUTH_VERIFICATION_URI="https://localhost/fixture/verify"' \
        firmware/main/meter_codex_{account_provider,https,retry_after}.c "$parser/http_parser.c" \
        "$tests/codex/account_provider_https_test.c" -lssl -lcrypto -o "$t/loopback"
    openssl req -new -x509 -nodes -newkey ec -pkeyopt ec_paramgen_curve:P-256 -days 1 \
        -subj /CN=localhost -addext 'subjectAltName=DNS:localhost' \
        -keyout "$t/tls.key" -out "$t/tls.pem" 2>/dev/null
    python3 "$tests/codex/account_provider_loopback.py" "$t/loopback" "$t/tls.pem" "$t/tls.pem" "$t/tls.key"
fi
