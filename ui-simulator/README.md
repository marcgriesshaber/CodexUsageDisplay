# 🖼️ UI Simulator


The UI simulator renders the device's production LVGL interface in a fixed
`480 × 480` SDL2 window. It compiles the same
[`meter_ui.c`](../firmware/main/meter_ui.c) and battery-presentation policy as the
firmware. The compatibility layer in `ui-simulator/compat` supplies only the desktop
stubs required by ESP-IDF, FreeRTOS, BSP timing, and brightness calls.

The simulator does **not** contact the host service, open a serial port, scan for BLE,
or emulate the QMI8658, AXP2101, touch controller, or AMOLED display driver. It is a
layout and interaction preview, not a complete board emulator.

## 📦 Prerequisites

- CMake 3.20 or newer
- Ninja (recommended)
- A C/C++ compiler
- SDL2 2.0 or newer and `pkg-config`

On Debian or Ubuntu, install `cmake`, `ninja-build`, `build-essential`,
`libsdl2-dev`, and `pkg-config`. On macOS, the corresponding packages are available
through Homebrew. On Windows, use an MSYS2 UCRT64 or MinGW64 environment with CMake,
Ninja, GCC, SDL2, and `pkgconf` installed for the same toolchain.

## 🛠️ Build

Run from the repository root:

```text
cmake -S ui-simulator -B ui-simulator/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build ui-simulator/build
```

CMake fetches the pinned LVGL `v9.5.0` commit, independently of the firmware build.
For an offline build, supply a checkout of that exact commit using
`-DFETCHCONTENT_SOURCE_DIR_LVGL_SOURCE=/path/to/lvgl`.

To rule out stale build files without deleting an existing build, configure a new
directory such as `ui-simulator/build-check`.

## ▶️ Run and controls

Launch the executable produced by the build:

```text
ui-simulator/build/codex_meter_ui_simulator
```

On Windows with the Ninja build shown above:

```powershell
.\ui-simulator\build\codex_meter_ui_simulator.exe
```

Tap the quota page or use the left and right arrow keys to open **Usage details**.
The second page has **Overview** and **Settings** buttons. Press `C`
to toggle the charging state.

| Key | Scenario |
| --- | --- |
| `1` | Healthy allowance |
| `2` | Attention threshold |
| `3` | Critical allowance |
| `4` | Offline link |
| `5` | Five-hour primary window |
| `6` | Low model-specific allowance |
| `7` | Low battery |
| `8` | No separate model limit |
| `9` | Five-hour allowance exhausted |
| `0` | Weekly allowance exhausted |
| `S` | Cached/stale snapshot |
| `Y` | Syncing link |
| `F` | Finding the paired host |
| `P` | Pairing required |
| `C` | Toggle charging |
| `←` / `→` | Overview / details page |

## 📸 Capture deterministic screenshots

Export a `480 × 480` BMP without interacting with the window:

```powershell
New-Item -ItemType Directory -Force .\ui-simulator\screenshots | Out-Null
.\ui-simulator\build\codex_meter_ui_simulator.exe `
  --scenario model-low --page details `
  --screenshot .\ui-simulator\screenshots\model-low.bmp
```

Supported scenarios are `healthy`, `attention`, `critical`, `cached`, `offline`,
`five-hour`, `model-low`, `battery-low`, `no-secondary`, `five-hour-zero`,
`weekly-zero`, `syncing`, `finding`, `pairing`, and `setup` (legacy setup status with
synthetic credentials), plus `primary-expired`, `extra-expired`, and `long-labels`.
Two-provider overviews use `parallel` (Codex and Claude) and `parallel-edge` (Codex
full, Claude without data); `claude` shows a Claude-only host.
Supported pages are `overview` and
`details`, plus `settings`, `wifi`, `account`, `display`, `update`, and `system` for
the device menu, and `reset` for the factory reset confirmation. `--reset-fails`
injects a storage-request failure at the confirmation step; the simulator never
touches the device or its storage.

Use deterministic screenshots to compare layout changes in a review. The command above
stores them under `ui-simulator/screenshots/`, which is ignored by Git.

For the [project gallery](../docs/SCREENSHOTS.md), use the actual packaged companion
with synthetic provider processes. From the repository root on Linux after building:

```bash
out=$(mktemp -d)
python3 scripts/package-setup.py "$out/package"
python3 -m zipfile -e "$out/package/CodexMeter-Setup.zip" "$out/runtime"
METER_TEST_PACKAGE="$out/runtime" METER_TEST_FRAMES="$out" \
  METER_TEST_SIMULATOR="$PWD/ui-simulator/build/codex_meter_ui_simulator" \
  node --test test/companion-providers.test.mjs
SDL_VIDEODRIVER=dummy ui-simulator/build/codex_meter_ui_simulator \
  --scenario setup --page overview --screenshot "$out/wifi-setup.bmp"
```

Convert the BMPs to PNG without resizing. The fixture's `codex.bmp` shows both
providers. `codex-only.bmp` and `codex-only-details.bmp` are the Codex-only overview
and details; `claude-only.bmp` and `claude-details.bmp` show the Claude views.
The Wi-Fi screenshot encodes only the demo network.

**Standalone Wi-Fi and OTA fixture**

Build with `-DMETER_SIMULATOR_STANDALONE=ON` in a different build directory to
exercise the device's standalone Wi-Fi and OTA sections together. Both sections
render production `meter_ui.c`. Wi-Fi simulates rejected credentials after
local validation. The OTA fixture offers an update after a check, then simulates
failure after confirmed installation; a new check can offer it again. There
are no sockets, downloads, signature checks, storage writes or device reboots.
Usage stays unavailable in this variant, even after Wi-Fi input.

On Linux with Xvfb, SDL2, libXtst, Pillow with XCB and Tesseract, run real X11
pointer interactions alongside deterministic SDL captures:

```sh
xvfb-run -a -s '-screen 0 480x480x24' python3 ui-simulator/check-interactions.py \
  ui-simulator/build/codex_meter_ui_simulator ui-simulator/screenshots/readiness/after
xvfb-run -a -s '-screen 0 480x480x24' python3 ui-simulator/check-interactions.py \
  ui-simulator/build-standalone/codex_meter_ui_simulator \
  ui-simulator/screenshots/readiness/standalone --standalone
```

For the production one-minute pixel-shift check, use the first command with a
different output directory and `--burn-in`. This verifies the framebuffer moves,
not the panel, brightness, or effective burn-in prevention.

## 🧭 Interpret simulator results

- If both SDL pages render correctly but the board shows only part of a page, inspect
  the firmware build, serial output, display initialization, and rotation path. SDL
  does not exercise those hardware layers.
- If SDL also shows clipping or overlap, fix the shared `meter_ui.c` layout first and
  verify both pages across the relevant scenarios before flashing.
- Battery values and connection states are deterministic fixtures. They do not reflect
  the computer, account, or attached board.

See the [troubleshooting guide](../docs/troubleshooting.md#screen-output)
for a board-side checklist.

## 🧩 Source of truth

The board and SDL target share [`firmware/main/meter_ui.c`](../firmware/main/meter_ui.c).
Change layout, color, thresholds, and battery presentation in the firmware UI, then
use SDL to review the result. Do not create a simulator-only version of the interface.

### Companion Phone settings fixture

Configure with `-DMETER_SIMULATOR_PHONE_SETTINGS=ON` to enable the production
`CONFIG_METER_PHONE_SETTINGS` page. `--page phone` captures its synthetic QR;
Settings also exposes the physical Phone settings button. This fixture uses only
`192.0.2.1` and PIN `1234`, expires after eight seconds, and opens no sockets.

After building, run:

```sh
python3 ui-simulator/check-phone.py ui-simulator/build-phone/codex_meter_ui_simulator ui-simulator/screenshots/phone/check
```

This needs Pillow, Tesseract and libzbar. It scans actual framebuffers, checks the
quiet zone, drives SDL mouse presses/releases through LVGL, and verifies the PIN,
expiry, reopening, cancellation on navigation, and rejected remote open/approve actions. The QR contains only `http://192.0.2.1/phone`,
with no PIN or other secret. Type the four ASCII digits shown beside the QR into
the phone form. A successful claim opens settings immediately; there is no
comparison, display approval button, or browser status polling.
It works with SDL's dummy driver without X11. The simulator's
`--interaction-script FILE` accepts timed lines `MILLISECONDS down X,Y`, `move X,Y`, `up X,Y`,
`shot PATH`, `remote ACTION`, `page NUMBER`, and `end done` for repeatable fixture
interactions. Phone status is polled every 500 ms independently of usage updates.
Leaving Phone settings explicitly ends its server session, including after a phone connects.

## Software update progress fixtures

Build with `-DMETER_SIMULATOR_STANDALONE=ON`. Run `python3 ui-simulator/check-ota-progress.py /path/to/codex_meter_ui_simulator /path/to/output` with Pillow. The interaction script accepts `ota connecting`, `ota writing`, `ota verifying`, `ota restarting`, `ota failed` and `ota success` as timestamped test events. These inject synthetic snapshots into the production renderer without accessing a network or device. For the actual byte accounting and boot decisions, run `firmware/host_tests/ota/run.sh` inside the project ESP-IDF container.
