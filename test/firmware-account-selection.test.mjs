import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import path from "node:path";
import test from "node:test";
import { fileURLToPath } from "node:url";

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const read = (relativePath) => readFile(path.join(root, relativePath), "utf8");

test("firmware accepts optional v1 account lists with a fixed four-account bound", async () => {
  const [model, parser] = await Promise.all([
    read("firmware/main/usage_model.h"),
    read("firmware/main/usage_payload.c"),
  ]);

  assert.match(model, /#define METER_MAX_CODEX_ACCOUNTS 4/);
  assert.match(model, /usage_account_t accounts\[METER_MAX_ACCOUNTS\]/);
  assert.match(parser, /version->valueint != 1/);
  assert.match(parser, /GetObjectItemCaseSensitive\(root, "accounts"\)/);
  assert.match(parser, /if \(!accounts\) \{\s*return true;/s);
  assert.match(parser, /count > METER_MAX_CODEX_ACCOUNTS/);
  assert.match(parser, /GetObjectItemCaseSensitive\(item, "label"\)/);
  assert.doesNotMatch(parser, /GetObjectItemCaseSensitive\(item, "email"\)/);
});

test("stable account selection is reconciled by id and ignores a single account", async () => {
  const [policy, main] = await Promise.all([
    read("firmware/main/meter_account_selection.c"),
    read("firmware/main/main.c"),
  ]);

  assert.match(policy, /strcmp\(selection->selected_id, snapshot->accounts\[index\]\.id\)/);
  assert.match(policy, /snapshot->account_count <= 1/);
  assert.match(policy, /selected \+ count - 1/);
  assert.match(main, /meter_account_selection_reconcile\(&s_account_selection, &s_snapshot\)/);
  assert.match(main, /meter_account_selection_step/);
  assert.match(main, /ESP_LOGI\(TAG, "Selected account %u\/%u", selected, count\)/);
  assert.doesNotMatch(main, /Selected account %u\/%u: %s/);
});

test("reference-board account buttons keep GPIO0 opt-in and GPIO18 safe by default", async () => {
  const [kconfig, buttons] = await Promise.all([
    read("firmware/main/Kconfig.projbuild"),
    read("firmware/main/meter_buttons.c"),
  ]);

  assert.match(
    kconfig,
    /config METER_ACCOUNT_BUTTON_GPIO18[\s\S]*?default y/,
  );
  assert.match(
    kconfig,
    /config METER_EXTERNAL_PREVIOUS_BUTTON_GPIO0[\s\S]*?default n/,
  );
  assert.match(kconfig, /second pole also pulls\s+CHIP_PU low/);
  assert.match(buttons, /ACCOUNT_NEXT_GPIO GPIO_NUM_18/);
  assert.match(buttons, /ACCOUNT_PREVIOUS_GPIO GPIO_NUM_0/);
  assert.match(buttons, /held_ms >= BUTTON_LONG_PRESS_MS[\s\S]*METER_ACCOUNT_BUTTON_PREVIOUS/);
  assert.match(buttons, /#if CONFIG_METER_EXTERNAL_PREVIOUS_BUTTON_GPIO0[\s\S]*pins \|= 1ULL << ACCOUNT_PREVIOUS_GPIO/);
});

test("the full account label is reserved for settings and details show the account position", async () => {
  const ui = await read("firmware/main/meter_ui.c");

  assert.doesNotMatch(ui, /overview_account/);
  assert.match(ui, /set_label_text_fmt\(s_ui\.details_account, "%u\/%u", selected, count\)/);
  assert.match(ui, /snapshot->accounts\[snapshot->selected_account\]\.label/);
  const accountPage = ui.split('case SETTINGS_ACCOUNT:')[1].split('break;')[0];
  assert.match(accountPage, /account_name = settings_text\(s_account_label\[0\] \? s_account_label :/);
  assert.match(accountPage, /lv_label_set_long_mode\(account_name, LV_LABEL_LONG_SCROLL_CIRCULAR\)/);
  assert.match(ui, /set_label_text\(account_name, label\[0\] \? label :/);
});
