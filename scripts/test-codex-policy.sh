#!/usr/bin/env bash
# Run inside the pinned ESP-IDF container. Tests use synthetic data, never an account.
set -euo pipefail
cd "$(dirname "$0")/.."
t=$(mktemp -d); trap 'rm -rf -- "$t"' EXIT
j="${IDF_PATH:?ESP-IDF environment required}/components/json/cJSON"
tests=firmware/host_tests/codex
flags=(-std=c11 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all -Ifirmware/main)
cc "${flags[@]}" -I"$j" firmware/main/meter_codex_usage.c "$j/cJSON.c" "$tests/usage_test.c" -o "$t/parser"
"$t/parser" "$tests/full.json" "$tests/partial.json"
cc "${flags[@]}" firmware/main/meter_codex_poll.c "$tests/poll_test.c" -o "$t/poll"
"$t/poll"
cc "${flags[@]}" -I"$j" firmware/main/meter_codex_{fetch,poll,usage}.c "$j/cJSON.c" \
  "$tests/fetch_test.c" -o "$t/fetch"
"$t/fetch" "$tests/full.json"
cc "${flags[@]}" firmware/main/meter_codex_{retry_after,poll}.c "$tests/retry_after_test.c" -o "$t/retry_after"
"$t/retry_after"
