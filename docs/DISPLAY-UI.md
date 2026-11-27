# Display controls and validation

The target is the Waveshare ESP32-S3 Touch AMOLED 2.16 with a 480 × 480
rounded-square panel, as shown in [the device reference](assets/hardware-reference-natural.png).
The circle in the UI is the quota indicator, not a cutout. The layout keeps
touch controls out of the rounded corners and uses the width of the middle of
the screen for the Wi-Fi keyboard. Settings controls are at least 46 pixels tall;
the Wi-Fi keyboard's densest rows have 44 × 49-pixel cells before touch slop.
These are display pixels, not a claim of WCAG certification.

- **Usage:** the companion view names the transport and snapshot age. A quota
  whose known reset time has passed shows **Awaiting refresh** and stops drawing
  that window's old percentages and bar; another window can stay visible. An
  exhausted but still current allowance shows **0% / Exhausted**. On standalone
  builds without a Codex provider, quota is unavailable even when Wi-Fi is
  connected. There is no manual quota refresh or device login to initiate.
  The Account screen directs users to `/status` in an active Codex CLI session.
- **Display:** the screen shows the effective active brightness. Night mode
  caps it at 20%; the usage pages dim on inactivity. A touch that wakes a dimmed
  screen does not also press a control. The UI moves by three pixels around its
  nominal position once a minute without animating or moving while pressed.
  Long companion account labels retain their scrolling presentation.
- **System → Factory reset:** reads the scope before a separate **Reset** tap.
  **Cancel** leaves storage alone. Reset records a durable request and restarts.
  Before the network starts, it restores display defaults and removes the active
  build's saved connection: protected Wi-Fi in the standalone build, or saved
  Wi-Fi and host pairing (including the old setup password) in companion firmware.
  It keeps firmware, data not owned by that connection path, and encryption
  settings. It does not erase a flash partition or revoke an online account.
  If the boot-time reset cannot finish, networking stays paused and **System**
  explains how to retry.
- **Software update:** an offered update opens a confirmation page before an
  install request. Builds without OTA direct users to the USB installer.

## Local evidence

The review captures are under `ui-simulator/screenshots/readiness/` (ignored by
Git): `before/` is the unmodified simulator at `99f77d8`; `after/` is the changed
companion view; `standalone/` shows combined Wi-Fi and OTA fixtures with real
SDL mouse interactions in `interactions/`; `burn-in/` shows the measured pixel
shift. `review.png` is the contact sheet; the PNG originals in each directory
are 480 × 480. Reproduction commands are in the [simulator README](../ui-simulator/README.md).

The checks do not verify a physical touchscreen, panel brightness or wear, real
Wi-Fi or Codex login, OTA downloads/restarts, or persistence across physical
power loss. The host Wi-Fi test exercises the scoped credential erase and NVS
failure/retry with mocked IDF calls. Physical acceptance is still required.