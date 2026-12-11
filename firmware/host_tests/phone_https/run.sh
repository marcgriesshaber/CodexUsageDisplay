#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT
python3 - "$build/assets.c" <<'PY'
import pathlib, sys
root = pathlib.Path('../../..').resolve()
with open(sys.argv[1], 'w') as f:
    for name in ['phone_html','phone_js','settings_html','settings_js','styles_css']:
        data = (root/'public'/name.replace('_','.')).read_bytes()+b'\0'
        f.write('const char asset_'+name+'[] asm("_binary_'+name+'_start") = {'+','.join(map(str,data))+'};\n')
PY
cc -std=gnu11 -Wall -Wextra -Wno-missing-field-initializers -Wno-sign-compare \
  -I stubs -I ../../main integration.c ../../main/meter_phone_access.c "$build/assets.c" \
  -Wl,-l:libcjson.so.1 -o "$build/integration"
"$build/integration"
node browser_retry.cjs
