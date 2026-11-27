import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import test from "node:test";

const mainSource = await readFile(
  new URL("../firmware/main/main.c", import.meta.url),
  "utf8",
);
const displaySource = await readFile(
  new URL("../firmware/main/meter_display.c", import.meta.url),
  "utf8",
);
const displayHeader = await readFile(
  new URL("../firmware/main/meter_display.h", import.meta.url),
  "utf8",
);

test("BLE setup recovery configures the touch input owned by meter_display", () => {
  assert.doesNotMatch(mainSource, /bsp_display_get_input_dev\s*\(/);
  assert.match(
    mainSource,
    /ESP_ERROR_CHECK\s*\(\s*meter_display_set_touch_long_press_time\s*\(\s*CONFIG_METER_BLE_SETUP_HOLD_SECONDS\s*\*\s*1000U\s*\)\s*\)/,
  );
  assert.match(
    displayHeader,
    /esp_err_t\s+meter_display_set_touch_long_press_time\s*\(\s*uint32_t\s+milliseconds\s*\)/,
  );
  assert.match(
    displaySource,
    /lv_indev_set_long_press_time\s*\(\s*s_touch_input\s*,/,
  );
  assert.match(
    displaySource,
    /s_touch_input\s*=\s*esp_lv_adapter_register_touch\s*\(/,
  );
});

test("touch long-press configuration rejects invalid lifecycle and timeout states", () => {
  assert.match(
    displaySource,
    /milliseconds\s*==\s*0\s*\|\|\s*milliseconds\s*>\s*UINT16_MAX/,
  );
  assert.match(
    displaySource,
    /if\s*\(\s*!s_touch_input\s*\)\s*{\s*return\s+ESP_ERR_INVALID_STATE;/s,
  );
});
