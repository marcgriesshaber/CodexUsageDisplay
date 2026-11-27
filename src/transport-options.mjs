const TRANSPORT_MODES = new Set(["wifi", "ble", "both", "auto"]);

export function parseTransportMode(value) {
  const mode = String(value ?? "wifi").trim().toLowerCase();
  if (!TRANSPORT_MODES.has(mode)) {
    throw new Error(
      `Invalid transport mode: ${value}. Expected wifi, ble, both, or auto`,
    );
  }
  return mode;
}

export function transportCapabilities(mode) {
  const parsed = parseTransportMode(mode);
  return {
    mode: parsed,
    wifi: parsed !== "ble",
    ble: parsed !== "wifi",
  };
}

export function resolveTransportBind(mode, requestedBind) {
  const transport = transportCapabilities(mode);
  const bind = String(requestedBind ?? "").trim();
  if (!bind) {
    throw new Error("Bind address must not be empty");
  }
  if (transport.mode === "ble") {
    return "127.0.0.1";
  }
  if (transport.wifi && transport.ble && bind !== "0.0.0.0") {
    throw new Error(
      "Transport auto/both requires --bind=0.0.0.0 so the BLE helper can use loopback while the ESP32 can use Wi-Fi",
    );
  }
  return bind;
}
