#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT
cc -std=c11 -Wall -Wextra -Werror -pthread -I stubs -I ../../main \
  test.c ../../main/meter_phone_trust.c -lcrypto -o "$build/test"
"$build/test" all "$build/nvs"
"$build/test" seed "$build/nvs"
"$build/test" resume "$build/nvs"
"$build/test" cleared "$build/nvs"
