#!/usr/bin/env bash
set -euo pipefail
build=$(cd -- "${1:?Pass a configured and built ui-simulator directory}" && pwd)
lvgl=${2:-"$build/_deps/lvgl_source-src"}
cd -- "$(dirname -- "$0")/.."
# SDL2 pkg-config emits a list of compiler and linker flags.
# shellcheck disable=SC2046
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror -pedantic \
    -DLV_CONF_INCLUDE_SIMPLE -Iui-simulator -Iui-simulator/compat -Ifirmware/main \
    -isystem "$lvgl" -isystem "$build/_deps/lvgl_source-build" $(pkg-config --cflags sdl2) \
    ui-simulator/device-login-preview.c firmware/main/meter_codex_login.c \
    "$build/_deps/lvgl_source-build/lib/liblvgl.a" $(pkg-config --libs sdl2) -lm \
    -o "$build/codex_meter_device_login_preview"
exec "$build/codex_meter_device_login_preview"
