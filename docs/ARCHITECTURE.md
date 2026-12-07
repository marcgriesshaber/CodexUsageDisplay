# Standalone architecture: baseline and target

**Baseline:** The imported firmware receives snapshots from the Windows host over Wi-Fi/HTTP or BLE, decodes them in `firmware/main/usage_payload.c`, and renders them with `meter_ui.c`. The SDL simulator links the same UI code against mock data. Neither the baseline nor the simulator is intended for real OpenAI credentials.

**Target after Gate 0:** Reconnect Wi-Fi and synchronize time with SNTP before the first HTTPS request. One dedicated FreeRTOS worker owns transport, authentication, refresh, polling, backoff, and all credential writes. LVGL receives snapshots through a queue and continues handling touch during network operations. Retain the BSP and shared UI code.

A Codex snapshot contains the provider, optional plan, actual quota windows, time of the last successful read, and status. Window duration and reset time come from the response. The countdown uses the synchronized clock. Unknown is not 0%. Mark stale data and stop showing an expired window's old value. Account identities and tokens do not enter the UI snapshot. The standalone v1 target has no host fallback, history, or additional providers. The [released companion workflow](GETTING-STARTED.md) is a separate architecture.

See [Gate 0](GATE-0.md) for source evidence and decisions and [security](SECURITY.md) for development constraints.
