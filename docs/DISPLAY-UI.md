# Display controls and validation

The target is the Waveshare ESP32-S3 Touch AMOLED 2.16 with a 480 × 480
rounded-square panel, as shown in [the device reference](assets/hardware-reference-natural.png).
The circle in the UI is the quota indicator, not a cutout. The layout keeps
touch controls out of the rounded corners and uses the width of the middle of
the screen for the Wi-Fi keyboard. Settings controls are at least 46 pixels tall;
the Wi-Fi keyboard's densest rows have 44 × 49-pixel cells before touch slop.
These are display pixels, not a claim of WCAG certification.

- **Usage:** tap the overview to see details, including the transport, snapshot age
  and Settings button. Steps **2/3** and **3/3** show an animated bar while the meter
  connects to Wi-Fi and finds the companion. A quota
  whose known reset time has passed shows **Awaiting refresh** and stops drawing
  that window's old percentages and bar; another window can stay visible. An
  exhausted but still current allowance shows **0%**. On standalone
  builds without a Codex provider, quota is unavailable even when Wi-Fi is
  connected. There is no manual quota refresh or device login to initiate.
  Settings → Account shows the active account label when available.
- **Widgets:** choose rings, bars, or both in either order. Settings stays last.
  On a phone or computer, drag a tile, tap its up or down arrow, or focus a tile control
  and press ↑ or ↓. Keyboard focus follows the moved widget after confirmation.
- **System → Wi-Fi (standalone):** choose **Set up with phone** to start the display's
  temporary hotspot. On the phone, join the hotspot shown on the display, then
  use Espressif's **ESP SoftAP Provisioning** iOS app (not Safari). Choose manual
  setup, Security 2, username `meter`, and the proof of possession shown on the
  display. Enter the 2.4 GHz network name manually and its password. The hotspot
  expires after three minutes; start it again if needed. A candidate replaces
  the saved network only after obtaining an IPv4 address.
  **Cancel** stops phone setup and returns to the Wi-Fi menu. It prevents saving
  before the new network obtains IPv4; it cannot undo a save already in progress.
  When the hotspot
  stops, the display removes its connection details; **Close** returns to Wi-Fi
  status. **Use device keyboard** is the fallback and does not start the hotspot.
  This menu does not set up a Codex account and is separate from the paired-PC
  preview's local setup.
- **Appearance:** choose Light or Dark for the display and its settings editor.
  The display saves the choice. Existing displays start in Dark. Update the companion
  before the firmware so it can read the extended settings report. On the display,
  tap the current theme to switch. Brightness is independent of the theme. **Auto-dim**
  controls whether the usage pages dim on inactivity and is on by default.
  Its value is saved across restarts. Night mode independently caps active
  brightness at 20%. A touch that wakes a dimmed screen does not also press a
  control. Pixel shifting for burn-in mitigation still runs with Auto-dim off.
- **System → Factory reset:** reads the scope before a separate **Reset** tap.
  **Cancel** leaves storage alone. Reset records a durable request and restarts.
  Before the network starts, it restores display defaults and removes the active
  build's saved connection: protected Wi-Fi in the standalone build, or saved
  Wi-Fi and host pairing (including the old setup password) in companion firmware.
  It keeps firmware, data not owned by that connection path, and encryption
  settings. It does not erase a flash partition or revoke an online account.
  If the boot-time reset cannot finish, networking stays paused and **System**
  explains how to retry.
- **System → Software update:** an offered update opens a confirmation page before an
  install request. Builds without OTA direct users to the USB installer.

## Action button (GPIO18)

Open **Settings → Button** on the companion or phone. With the screen facing you and USB-C on the right, +/KEY is the top button on the left, nearest the speaker grille. **Show arrow on display** points to it for ten seconds after the request reaches the device. Tap the screen or press +/KEY to dismiss without running a shortcut. The arrow follows display rotation. Power and Boot are not configurable.

Choose a single press, double press and hold (at least 700 ms), then **Save shortcuts**. **Restore defaults** stages next account, no double press and previous account; save to apply. A double press requires two short releases less than 350 ms apart. Only when assigned does it delay the single press. Account switching requires multiple accounts. Hidden widgets cannot be opened directly. Shortcuts are suspended during setup and most settings submenus.

Verify the locator with USB-C **right, bottom, left, top** in turn. The arrow should point **left (upper), up (right), right (lower), down (left)** respectively. Check both while turning the device with the arrow visible and after opening it again.

The device saves all three choices together and clears them on factory reset. Older displays without a signed V3 bindings report keep their existing controls. The phone reads the same settings locally. See the [board dimensions and rear labels](https://www.waveshare.com/img/devkit/ESP32-S3-Touch-AMOLED-2.16/ESP32-S3-Touch-AMOLED-2.16-details-size.jpg).

[Desktop](images/settings/button-dark.png) · [Phone](images/settings/button-light.png) · [Simulator locator](images/settings/arrow.png) (synthetic fixtures, not a physical board test).

## Settings previews

[Desktop widgets](images/settings/desktop-dark-widgets.png) · [Phone appearance](images/settings/phone-light-appearance.png) · [Device menu](images/settings/device-dark-settings.png) · [Device appearance](images/settings/device-light-appearance.png). Browser and simulator captures use synthetic accounts and readings.

## Local evidence

The review captures are under `ui-simulator/screenshots/readiness/` (ignored by
Git): `before/` is the unmodified simulator at `99f77d8`; `after/` is the changed
companion view; `standalone/` shows combined Wi-Fi and OTA fixtures with real
SDL mouse interactions in `interactions/`; `burn-in/` shows the measured pixel
shift. `review.png` is the contact sheet; the PNG originals in each directory
are 480 × 480. Reproduction commands are in the [simulator README](../ui-simulator/README.md).

The standalone simulator also supports `--page wifi-phone --screenshot phone.bmp`.
This frame uses synthetic values and the same instruction format as the device. The SDL pointer check covers starting, canceling,
reopening, automatic removal of hotspot details, closing, and the keyboard fallback.

The checks do not verify a physical touchscreen, panel brightness or wear, real
Wi-Fi or Codex login, OTA downloads/restarts, or persistence across physical
power loss. The host Wi-Fi test exercises the scoped credential erase and NVS
failure/retry with mocked IDF calls. Physical acceptance is still required.
