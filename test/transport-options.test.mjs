import assert from "node:assert/strict";
import test from "node:test";

import {
  parseTransportMode,
  resolveTransportBind,
  transportCapabilities,
} from "../src/transport-options.mjs";

test("parses all supported transport modes", () => {
  assert.equal(parseTransportMode(" WiFi "), "wifi");
  assert.deepEqual(transportCapabilities("ble"), {
    mode: "ble",
    wifi: false,
    ble: true,
  });
  assert.deepEqual(transportCapabilities("both"), {
    mode: "both",
    wifi: true,
    ble: true,
  });
  assert.deepEqual(transportCapabilities("auto"), {
    mode: "auto",
    wifi: true,
    ble: true,
  });
});

test("rejects unknown transport modes", () => {
  assert.throws(() => parseTransportMode("usb"), /Invalid transport mode/);
});

test("keeps BLE local and rejects ambiguous dual-transport binds", () => {
  assert.equal(resolveTransportBind("ble", "0.0.0.0"), "127.0.0.1");
  assert.equal(resolveTransportBind("wifi", "192.168.1.10"), "192.168.1.10");
  assert.equal(resolveTransportBind("auto", "0.0.0.0"), "0.0.0.0");
  assert.throws(
    () => resolveTransportBind("both", "127.0.0.1"),
    /requires --bind=0\.0\.0\.0/,
  );
});
