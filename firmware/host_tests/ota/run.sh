#!/usr/bin/env bash
# Run inside the pinned ESP-IDF build image. No network, flash or real signing key.
set -euo pipefail
: "${IDF_PATH:?Run in the project ESP-IDF container}"
here=$(cd -- "$(dirname -- "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
work=$(mktemp -d); trap 'rm -rf -- "$work"' EXIT
cd "$work"; mkdir -p fixtures stubs/freertos
cat > stubs/freertos/FreeRTOS.h <<'EOF'
#pragma once
#include <assert.h>
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(p) do { assert(!*(p)); *(p) = 1; } while (0)
#define portEXIT_CRITICAL(p) do { assert(*(p)); *(p) = 0; } while (0)
#define pdMS_TO_TICKS(x) (x)
EOF
printf '#pragma once\nstatic inline void vTaskDelay(unsigned ticks) { (void)ticks; }\n' > stubs/freertos/task.h
for header in esp_app_desc esp_crt_bundle esp_http_client esp_ota_ops esp_app_format esp_timer; do
    printf '#include "ota_host_stubs.h"\n' > "stubs/$header.h"
done
touch stubs/sdkconfig.h stubs/esp_heap_caps.h
printf '#define ESP_LOGI(tag, ...) ((void)(tag))\n#define ESP_LOGW(tag, ...) ((void)(tag))\n' > stubs/esp_log.h
openssl genpkey -algorithm EC -pkeyopt ec_paramgen_curve:P-256 -out private.pem
openssl pkey -in private.pem -pubout -out public.pem
python3 - <<'PY'
from pathlib import Path
img = bytearray(2048)
img[0], img[12] = 0xe9, 9
img[32:36] = bytes.fromhex('3254cdab')
for i, text in ((48, b'1.10.0'), (80, b'codex_usage_meter')):
    img[i:i+len(text)] = text
Path('fixtures/codex_usage_meter.bin').write_bytes(img)
PY
python3 "$root/scripts/ota-manifest.py" sign --directory fixtures --version 1.10.0 --key private.pem
mkdir protected
cp fixtures/codex_usage_meter.bin protected/
python3 "$root/scripts/ota-manifest.py" sign --directory protected --version 1.10.0 --layout protected --key private.pem
mbed="$IDF_PATH/components/mbedtls/mbedtls"
cmake -S "$mbed" -B crypto -DENABLE_TESTING=OFF -DENABLE_PROGRAMS=OFF >/dev/null
cmake --build crypto --target mbedcrypto -j4 >/dev/null
json="$IDF_PATH/components/json/cJSON"
gcc -Wall -Wextra -Werror -I"$here" -Istubs -I"$root/firmware/main" -I"$IDF_PATH/components/esp_common/include" -I"$json" -I"$mbed/include" "$here/ota_host_test.c" "$json/cJSON.c" crypto/library/libmbedcrypto.a -o test-core
./test-core
touch stubs/{esp_system,esp_netif_sntp}.h stubs/freertos/semphr.h
for hours in 6 24; do
    gcc -Wall -Wextra -Werror -DCONFIG_METER_OTA_CHECK_INTERVAL_HOURS="$hours" -I"$here" -Istubs -I"$root/firmware/main" -I"$IDF_PATH/components/esp_common/include" "$here/discovery_test.c" -o test-discovery
    ./test-discovery
done
