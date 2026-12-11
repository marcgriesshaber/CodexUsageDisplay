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
    data = (root/'public/tiles.webp').read_bytes()
    assert b'\0' in data, 'binary fixture must exercise embedded NUL'
    f.write('const char asset_tiles_webp[] asm("_binary_tiles_webp_start") = {'+','.join(map(str,data))+'};\n')
    f.write('asm(".global _binary_tiles_webp_end\\n.set _binary_tiles_webp_end, _binary_tiles_webp_start + '+str(len(data))+'");\n')
PY
cc -std=gnu11 -Wall -Wextra -Wno-missing-field-initializers -Wno-sign-compare \
  -I stubs -I ../../main integration.c ../../main/meter_phone_access.c "$build/assets.c" \
  -Wl,-l:libcjson.so.1 -o "$build/integration"
"$build/integration" "$PWD/../../../public/tiles.webp"
node browser_retry.cjs
