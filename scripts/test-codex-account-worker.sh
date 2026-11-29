#!/usr/bin/env bash
# Host account lifecycle against an authorized synthetic origin, never production.
set -euo pipefail
cd "$(dirname "$0")/.."
t=$(mktemp -d); trap 'rm -rf -- "$t"' EXIT
sdk="${IDF_PATH:?point IDF_PATH to the pinned ESP-IDF tree}/components"
parser="$sdk/http_parser"
json="$sdk/json/cJSON"
tests=firmware/host_tests
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -Wno-implicit-fallthrough \
  -fsanitize=undefined -fno-sanitize-recover=all -Ifirmware/main -I"$tests/codex_https/stubs" \
  -Iui-simulator/compat -I"$parser" -I"$json" '-DMETER_CODEX_HTTPS_HOST="localhost"' \
  '-DMETER_CODEX_HTTPS_PATH="/fixture/quota"' -DMETER_CODEX_HTTPS_PORT=18443 \
  firmware/main/meter_codex_{account_worker,login,fetch,poll,usage,https,retry_after}.c \
  "$parser/http_parser.c" "$json/cJSON.c" "$tests/codex/account_worker_test.c" -lssl -lcrypto -o "$t/worker"
openssl req -new -x509 -nodes -newkey ec -pkeyopt ec_paramgen_curve:P-256 -days 2 \
  -subj /CN=fixture-ca -addext 'basicConstraints=critical,CA:TRUE' -addext 'keyUsage=critical,keyCertSign' \
  -keyout "$t/ca.key" -out "$t/ca.pem" 2>/dev/null
openssl req -new -nodes -newkey ec -pkeyopt ec_paramgen_curve:P-256 \
  -subj /CN=localhost -addext 'subjectAltName=DNS:localhost' -keyout "$t/tls.key" -out "$t/tls.csr" 2>/dev/null
openssl x509 -req -in "$t/tls.csr" -CA "$t/ca.pem" -CAkey "$t/ca.key" -CAcreateserial \
  -days 1 -copy_extensions copy -out "$t/tls.pem" 2>/dev/null
python3 "$tests/codex/account_worker_loopback.py" "$t/worker" "$t/ca.pem" "$t/tls.pem" "$t/tls.key" "$t"
