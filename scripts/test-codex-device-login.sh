#!/usr/bin/env bash
set -euo pipefail
cd -- "$(dirname -- "$0")/.."
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -pedantic "$@" \
    -Ifirmware/main -Iui-simulator/compat \
    firmware/main/meter_codex_login.c firmware/host_tests/codex/login_test.c \
    -o "$work/device-login-test"
output=$("$work/device-login-test" 2>&1)
test "$output" = 'Codex device login: all synthetic checks passed'
printf '%s\n' "$output"
