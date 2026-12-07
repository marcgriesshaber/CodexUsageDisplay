# CodexMeter screenshots

[Project overview](../README.md) · [Installation](GETTING-STARTED.md) · [Documentation](README.md)

## Companion display

These 480×480 captures come from the [SDL simulator](../ui-simulator/README.md), which renders the firmware UI. They use synthetic accounts and quota data. The overview shows both providers when connected, or just the connected provider. The details show each quota window and its reset time.

<img src="assets/companion/parallel.png" width="280" alt="Codex and Claude remaining allowances shown together on one screen"> <img src="assets/companion/claude-details.png" width="280" alt="Claude Code details showing five-hour and seven-day allowances and reset times">

[Codex only](assets/companion/codex.png) · [Claude Code only](assets/companion/claude.png) · [Display controls](DISPLAY-UI.md)

## Wi-Fi setup

<img src="assets/companion/wifi-setup.png" width="280" alt="First Wi-Fi setup step with an English instruction and a QR code for the demo access point">

The QR code and network details are demo values, not a live setup network. See [pairing a display](PAIR-DISPLAY.md).

## Reference hardware

<img src="assets/hardware-reference-natural.png" width="360" alt="Physical Waveshare ESP32-S3-Touch-AMOLED-2.16 showing the earlier Codex quota ring">

Physical Waveshare reference board running the earlier BLE baseline. The display uses the simulator's synthetic 73% / 6d 3h fixture. The background is retouched; this is not the current firmware UI. For the earlier simulator UI, see [overview](assets/ui-overview.png) and [details](assets/ui-details.png).
