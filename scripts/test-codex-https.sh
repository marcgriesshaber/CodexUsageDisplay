#!/usr/bin/env bash
# Host tests against the pinned IDF HTTP parser; no provider or real credentials.
set -euo pipefail
cd "$(dirname "$0")/.."
t=$(mktemp -d); trap 'rm -rf -- "$t"' EXIT
parser="${IDF_PATH:?ESP-IDF environment required}/components/http_parser"
tests=firmware/host_tests/codex_https
flags=(-std=c11 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all
  -Ifirmware/main -I"$tests/stubs" -I"$parser" '-DMETER_CODEX_HTTPS_HOST="localhost"'
  '-DMETER_CODEX_HTTPS_PATH="/fixture/quota"' -DMETER_CODEX_HTTPS_PORT=18443)
post=(-DMETER_CODEX_HTTPS_POST_TEST_PORT=18443 -DMETER_CODEX_OAUTH_APPROVED=1
  '-DMETER_CODEX_OAUTH_DEVICE_URL="https://localhost/fixture/challenge"'
  '-DMETER_CODEX_OAUTH_TOKEN_URL="https://localhost/fixture/exchange"')
sources=(firmware/main/meter_codex_{https,retry_after}.c "$parser/http_parser.c")
# IDF's parser intentionally falls through in its state machine.
for unsafe in MBEDTLS_DEBUG MBEDTLS_DYNAMIC_BUFFER ESP_TLS_SKIP_SERVER_CERT_VERIFY ESP_COREDUMP_ENABLE; do
  if cc "${post[@]}" "${flags[@]}" -UMETER_CODEX_HTTPS_HOST "-DCONFIG_$unsafe" -c "${sources[0]}" -o "$t/insecure.o" 2>"$t/insecure.log"; then
    printf 'Unsafe setting unexpectedly allowed: %s\n' "$unsafe" >&2
    exit 1
  fi
  grep -Fq 'Codex HTTPS requires verified mbedTLS' "$t/insecure.log"
done
cc "${flags[@]}" "${post[@]}" -Wno-implicit-fallthrough "${sources[@]}" "$tests/stub_test.c" -o "$t/stub"
"$t/stub"
if [[ ${1:-} == --stub-only ]]; then
  exit 0
fi
cc "${flags[@]}" "${post[@]}" -Wno-implicit-fallthrough "${sources[@]}" "$tests/openssl_test.c" -lssl -lcrypto -o "$t/tls"
cc "${flags[@]}" "${post[@]}" -UMETER_CODEX_HTTPS_HOST '-DMETER_CODEX_HTTPS_HOST="wrong.invalid"' \
  -UMETER_CODEX_OAUTH_TOKEN_URL '-DMETER_CODEX_OAUTH_TOKEN_URL="https://wrong.invalid/fixture/exchange"' \
  -Wno-implicit-fallthrough "${sources[@]}" "$tests/openssl_test.c" -lssl -lcrypto -o "$t/wrong-host"
cc "${flags[@]}" -UMETER_CODEX_HTTPS_HOST -UMETER_CODEX_HTTPS_PATH -UMETER_CODEX_HTTPS_PORT \
  -Wno-implicit-fallthrough "${sources[@]}" "$tests/openssl_test.c" -lssl -lcrypto -o "$t/no-origin"
"$t/no-origin" - 0 0
"$t/no-origin" - 0 0 challenge
"$t/no-origin" - 0 0 exchange
openssl req -new -x509 -nodes -newkey ec -pkeyopt ec_paramgen_curve:P-256 -days 2 \
  -subj /CN=fixture-ca -addext 'basicConstraints=critical,CA:TRUE' -addext 'keyUsage=critical,keyCertSign' \
  -keyout "$t/ca.key" -out "$t/ca.pem" 2>/dev/null
openssl req -new -nodes -newkey ec -pkeyopt ec_paramgen_curve:P-256 \
  -subj /CN=localhost -addext 'subjectAltName=DNS:localhost' -keyout "$t/tls.key" -out "$t/tls.csr" 2>/dev/null
openssl x509 -req -in "$t/tls.csr" -CA "$t/ca.pem" -CAkey "$t/ca.key" -CAcreateserial \
  -days 1 -copy_extensions copy -out "$t/tls.pem" 2>/dev/null
python3 "$tests/loopback.py" "$t/tls" "$t/wrong-host" "$t/ca.pem" "$t/tls.pem" "$t/tls.key"
