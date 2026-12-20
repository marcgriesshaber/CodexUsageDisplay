# 🧰 Troubleshooting


Use this guide from the repository root on Windows. Diagnose the system in order:
host snapshot, selected transport, then device rendering. This prevents a display or
radio symptom from hiding an earlier host-service failure.

Hardware-specific steps currently describe the supported Waveshare reference target.
Future ports should provide their own board-specific diagnostics without replacing
these validated steps.

## 🩺 Quick triage

Check the three local endpoints before changing firmware:

```powershell
curl.exe -i http://127.0.0.1:8787/healthz
curl.exe -i http://127.0.0.1:8787/api/usage
curl.exe -i http://127.0.0.1:8787/api/transports
```

| Result | Meaning | Next check |
| --- | --- | --- |
| Port 8787 refuses the connection | The host is not listening on that port | [Host process and autostart](#host-autostart) |
| `/api/usage` returns 503 | No usable quota snapshot exists yet; `/healthz` is 200 while starting and 503 after a terminal read error | [Host 503 or no snapshot](#host-503) |
| `/api/usage` returns 200 but the board is stale | The host cache exists; isolate Wi-Fi or BLE | [Wi-Fi](#wifi) or [BLE](#ble) |
| SDL is correct but the board is not | The shared layout is valid; inspect the hardware path | [Screen output](#screen-output) |

`/healthz` intentionally exposes only protocol, service, and coarse transport state.
`/api/usage` and `/api/transports` are local-only diagnostics.

<a id="host-503"></a>

## 🧯 Host 503 or no snapshot

`/api/usage` returns HTTP 503 until the first successful quota read. Its JSON still
contains `service.status`, `service.lastError`, `lastPollAt`, `nextPollAt`, and the
failure count. Read that error before restarting anything:

```powershell
curl.exe -i http://127.0.0.1:8787/api/usage
```

Relevant service states are:

- `starting`: the initial read has not completed.
- `refreshing`: a new read is in progress while an older snapshot remains usable.
- `ok`: the latest read succeeded.
- `stale`: the latest read failed, but an earlier snapshot remains available.
- `error`: the read failed and no snapshot is available; `/healthz` returns 503.

If the prepared runtime is missing or no longer valid, prepare it again, then start the
host in the foreground so the exact error remains visible:

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\prepare-windows.ps1
powershell -ExecutionPolicy Bypass -File .\scripts\start-host.ps1
```

Do this only when another instance is not already running. A hidden sign-in instance
writes its output here:

```powershell
Get-Content "$env:LOCALAPPDATA\CodexUsageMeter\host.log" -Tail 100
```

The host reads immediately at startup. After a failed default read it waits 2, 4, 8,
then 15 minutes, capped at 15 minutes. `nextPollAt` is the authoritative next attempt.
Repeatedly restarting the process defeats that backoff and creates additional reads;
restart once only after correcting the reported cause.

## ⏱️ Upstream polling versus local refresh

There are separate timers by design:

| Activity | Default | Contacts the Codex runtime? |
| --- | ---: | --- |
| Host global scheduling tick; at most one due account | 60 seconds plus 0–5 seconds of jitter | Yes |
| ESP32 Wi-Fi read of `/api/device` | 5 seconds | No; reads the host cache |
| BLE helper check of `/api/device` | 2 seconds | No; reads the host cache |
| AXP2101 battery sample | 5 seconds | No; board-local I²C |

With N healthy accounts, each account is normally refreshed about every N host ticks;
startup and newly changed profiles are warmed serially. The Wi-Fi interval is
configurable from 2–60 seconds, but it does not alter the host quota-read interval.
BLE pushes only a changed snapshot generation. A countdown or a
fast local check therefore does not create another OpenAI/Codex request.

The supported host interval is 60 seconds through 24 hours. Avoid using process
restarts as a manual refresh button because each new host start performs an immediate
read.

## 👥 Account registration and device selection

Register each additional account through its own isolated login:

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\add-account.ps1 `
  -Name work -Label "WORK" -PlanLabel "PRO 20X"
```

Do not repair a missing account by copying `%USERPROFILE%\.codex\auth.json` or
another profile's authentication file. Each profile has a separate `CODEX_HOME`, and
the meter reads only file metadata to detect a credential/configuration change; it
does not parse, copy, or log the credential. The explicit account list is capped at
four. Extra valid profile directories are ignored rather than partially transmitted.

If an account is missing or stale, inspect the loopback-only responses:

```powershell
curl.exe http://127.0.0.1:8787/api/usage
curl.exe http://127.0.0.1:8787/api/device
```

Check the expected stable ID and display label under `accounts`, then inspect that
account's `status`, `lastError`, `lastPollAt`, `nextPollAt`, and failure count. An
invalid or changed login restarts only that account's app-server and keeps its last
good snapshot as stale while the other accounts continue. Repeated failures follow
that account's normal backoff; do not repeatedly restart the whole daemon to bypass
it. An invalid profile directory or a fifth profile is reported in the host
diagnostics and is not sent to the device.

If all registered accounts are awaiting authentication or have no quota yet, the new
firmware still receives their IDs, labels, and states and can display the list without
reusing another account's numbers. Legacy single-account firmware keeps its last good
snapshot because it cannot interpret a no-data account list.

The device shows the complete email returned by `account/read` by default. An explicit
privacy-safe `-Label` replaces that email on the display. Authentication tokens,
cookies, and auth-file contents are never displayed or sent. With two or more accounts,
the default shortcuts are a short press of GPIO18/the onboard Key3 for the next
account and a long press for the previous account. The selection wraps at both ends
and is preserved by stable account ID when a new list arrives. With one account, both
account actions are intentionally ignored. Check **Settings → Button** for custom shortcuts.

The onboard Key2 is not a usable GPIO0 selector: it pulls GPIO0 and `CHIP_PU` low
together, resets the ESP32-S3, and may enter the download path. Leave
`CONFIG_METER_EXTERNAL_PREVIOUS_BUTTON_GPIO0` disabled unless a separate external
button is wired directly from GPIO0 to ground. The firmware does not initialize GPIO0
as a runtime input by default.

## 🧵 Duplicate host instance or occupied port

The host uses a Windows named-pipe lock for its state directory. A second copy reports
`Glancivo is already running` (`CodexMeter` on older versions) before it can issue another quota read. Inspect
the existing process and listener:

```powershell
Get-CimInstance Win32_Process |
  Where-Object { $_.CommandLine -like '*src\daemon.mjs*' } |
  Select-Object ProcessId,CommandLine

Get-NetTCPConnection -LocalPort 8787 -State Listen -ErrorAction SilentlyContinue |
  Select-Object LocalAddress,LocalPort,OwningProcess
```

If the existing process answers the diagnostics, use it instead of starting another.
If it is the verified stale meter process, end that exact PID through Task Manager
before restarting it. If port 8787 belongs to unrelated software, choose another
`-Port` consistently on the host and device rather than terminating an unknown
process.

<a id="host-autostart"></a>

## 🔄 Host process and autostart

Autostart is a **current-user Windows sign-in entry**, not a system service that runs
before sign-in. Inspect it with:

```powershell
Get-ItemProperty `
  -Path 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Run' `
  -Name CodexUsageMeter `
  -ErrorAction SilentlyContinue
```

If the entry exists but the health endpoint is unavailable, inspect `host.log` as shown
above. A moved repository or BLE virtual environment leaves absolute paths in the old
entry. Prepare the required runtime at the new location and run the installer again;
it updates the existing value:

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\prepare-windows.ps1
powershell -ExecutionPolicy Bypass -File .\scripts\prepare-ble-windows.ps1
powershell -ExecutionPolicy Bypass -File .\scripts\install-autostart.ps1 `
  -Transport auto -IntervalMs 60000
```

Validate manually before the next sign-in. To remove the entry:

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\install-autostart.ps1 -Uninstall
```

The log rotates at sign-in when it exceeds 2 MiB, retaining one
`host.previous.log`.

<a id="wifi"></a>

## 📡 Wi-Fi, mDNS, and firewall

For LAN delivery, the host must listen beyond loopback:

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\start-host.ps1 `
  -Bind 0.0.0.0 -Transport wifi
```

`auto` may be used instead after BLE preparation. Then:

1. Confirm `wifi.state` is `listening` and `wifi.mdns` is `advertising` in the local
   `/api/transports` response.
2. Use `ipconfig` to find the PC's current LAN IPv4 address.
3. From another device on the same trusted LAN, open
   `http://<PC-IP>:8787/healthz`. A remote request to `/api/usage` returning 403 is
   expected because that endpoint is local-only.
4. Keep the ESP32 on a 2.4 GHz network that can reach the PC. Guest-network or access
   point isolation can block peer traffic even when both devices have internet access.
5. If Windows Firewall prompts, allow port 8787 only on **Private** networks. Do not
   expose it on the public internet.

mDNS advertises `_codex-meter._tcp.local`. The host ignores link-local, common VPN,
and virtual adapters by default. With multiple physical adapters, select the intended
Windows interface for that launch:

```powershell
Get-NetAdapter | Select-Object Name,Status,InterfaceDescription
$env:METER_MDNS_INTERFACE = 'Wi-Fi'
powershell -ExecutionPolicy Bypass -File .\scripts\start-host.ps1 `
  -Bind 0.0.0.0 -Transport wifi
```

Use the actual adapter name, not necessarily `Wi-Fi`. If the network blocks mDNS, set
the PC's LAN address as the manual host through the protected device setup page. The
development `configure-firmware.ps1` values are migration defaults and do not replace
configuration already stored in device NVS.

The firmware also opens the protected recovery portal after six consecutive host
discovery/request failures or eight Wi-Fi disconnects by default, while continuing to
retry the saved connection. An authenticated, signed HTTP 401/403 opens recovery
immediately; a normal old-token mismatch cannot be authenticated and therefore reaches
recovery through the six-failure threshold. Use the credentials shown on the display;
these limits are configurable in `menuconfig`.

<a id="ble"></a>

## 🔵 BLE does not reach `synced`

Prepare the pinned native-Windows Bleak environment and start a BLE-capable mode:

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\prepare-ble-windows.ps1
powershell -ExecutionPolicy Bypass -File .\scripts\start-host.ps1 -Transport ble
```

Use `-Bind 0.0.0.0 -Transport auto` for both links. Then inspect:

```powershell
curl.exe http://127.0.0.1:8787/api/transports
```

| BLE state | Interpretation |
| --- | --- |
| `unavailable` | The native Python/Bleak runtime is missing or incompatible; read `lastError` |
| `scanning` / `not_found` | No matching meter advertisement was found; check Windows Bluetooth and BLE-enabled firmware |
| `connecting` / `connected` / `sending` | The helper found a device and is progressing through GATT |
| `synced` | The device authenticated and acknowledged the latest snapshot |
| `host_unavailable` | The helper could not read its loopback host endpoint |
| `error` / `restarting` | Read `lastError`; the supervisor retries with bounded backoff |

A 503 from `/api/device` means no snapshot is ready, so a connected helper waits rather
than sending invalid data. Check `/api/usage` first.

The protocol does not use Windows Bluetooth bonding, so pairing the meter manually in
Windows Settings is not required. “Pairing” here means that the device and host store
the same HMAC token. A `device hello proof does not match` error indicates a token
mismatch. This commonly follows deletion or regeneration of
`%LOCALAPPDATA%\CodexUsageMeter\host.json`; do not delete that file as a routine fix.
Use the physical recovery flow to install the current host token on the device.

For a custom virtual environment, pass its full `python.exe` path through
`-BlePython` both when starting manually and when installing autostart.

## 🛟 BLE-only recovery and re-pairing

On BLE-only firmware, hold either UI page continuously for five seconds by default.
This physical gesture opens the password-protected `Codex-Meter-XXXXXX` setup AP; the
duration is configurable from 3–10 seconds. It cannot be triggered remotely over BLE
and does not erase the old token.

If an old host still supplies a `LIVE` snapshot, the usage page can remain in front of
the setup credentials. Stop that old host or temporarily disable its Bluetooth link,
then read the AP name and generated key from the display. Connect to the AP, open
`http://192.168.4.1/`, enter the current pairing token, and save. In BLE-only mode,
Wi-Fi and host fields are optional. The device restarts and keeps its Wi-Fi data link
off after pairing.

Read the token only from the local dashboard or `/api/host`; never paste that endpoint's
full response into a public issue.

## 🔌 COM port changes and flashing

Windows may assign a different COM number after reconnecting the board or entering the
bootloader. The firmware does not contain a fixed COM port. List ports immediately
before every flash:

```powershell
Get-CimInstance Win32_SerialPort |
  Select-Object DeviceID,Name,PNPDeviceID
```

Pass the current value explicitly:

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\flash-firmware.ps1 -Port COM8
```

Replace `COM8` with the detected port. The script builds, flashes, and opens the
ESP-IDF monitor; press `Ctrl+]` to leave it. If no serial port appears, hold **BOOT**,
connect the USB data cable, release **BOOT**, and list the ports again. Recheck after
any unplug/replug instead of assuming the previous number remains valid.

<a id="screen-output"></a>

## 🖼️ Partial or corrupted screen output

First determine whether the defect is in the shared UI or the board path. Build SDL in
a new directory and capture both pages:

```powershell
cmake -S ui-simulator -B ui-simulator/build-check -G Ninja `
  -DCMAKE_BUILD_TYPE=Release
cmake --build ui-simulator/build-check
.\ui-simulator\build-check\codex_meter_ui_simulator.exe `
  --scenario healthy --page overview --screenshot overview.bmp
.\ui-simulator\build-check\codex_meter_ui_simulator.exe `
  --scenario healthy --page details --screenshot details.bmp
```

If SDL also clips or overlaps content, correct the shared
[`meter_ui.c`](../firmware/main/meter_ui.c) and check the other scenarios described in
the [simulator guide](../ui-simulator/README.md). If SDL is correct, verify that the
board actually runs the new image: current startup output contains
`Using 10-line internal-RAM draw buffer`. Re-list the COM port, flash again, and retain
the monitor output around panel initialization and rotation.

Current firmware invalidates and immediately refreshes the full active screen after a
successful hardware rotation. If corruption appears only after rotation, include the
`Display and touch rotation ...` or `Could not rotate display ...` messages in the
report. Do not erase flash/NVS merely to investigate a layout issue; that also removes
device provisioning.

## 🧭 QMI8658 orientation

Automatic rotation is enabled by default. Hold the device upright and still for about
600 ms. Flat, rapidly moving, near-diagonal, or actively touched states intentionally
keep the last confirmed orientation. The first stable sample after boot establishes
the direction.

Useful monitor messages include:

```text
Auto rotation enabled (31.25 Hz IMU, 50 ms sample, 600 ms stability)
Stable gravity orientation: sensor=..., display=... degrees
Display and touch rotation initialized to ... degrees
```

`QMI8658 init failed`, `QMI8658 read failed`, or repeated no-fresh-sample warnings
identify the sensor path rather than the UI. The board mapping intentionally applies a
90° clockwise sensor-to-display correction, and the display adapter swaps the BSP's
90°/270° commands for the tested panel. If all four physical directions remain
consistently wrong, record physical direction, logged sensor direction, and logged
display direction for each side before changing that mapping.

The policy tests can be run without the board:

```powershell
cmake -S firmware/host_tests -B firmware/host_tests/build
cmake --build firmware/host_tests/build
ctest --test-dir firmware/host_tests/build --output-on-failure
```

For a fixed-orientation diagnostic build, disable `Rotate display automatically with
QMI8658` under `CodexMeter > Display and appearance` in `menuconfig`, rebuild,
and compare. That separates rotation from general display corruption.

## 🔋 AXP2101 battery display

At the default five-second sample interval:

- A battery percentage is the AXP2101 fuel-gauge value.
- A lightning symbol means charging.
- `USB` means external power is present but no battery is detected.
- `--%` means the reading is unavailable or older than six sample intervals; it is not
  reported as 0%.

The monitor should first report `AXP2101 detected; sampling every 5 seconds`, followed
by state changes such as `Battery ...` or `Battery not detected ...`. Messages such as
`Unexpected PMIC chip ID`, `AXP2101 sample failed`, or
`Battery monitor unavailable; quota display continues` isolate the PMIC/I²C path. The
quota display is expected to continue even when battery monitoring fails.

The firmware enables battery detection and battery-voltage measurement but does not
rewrite charging current or termination-voltage policy. The SDL simulator uses fixture
values and cannot validate the attached battery or AXP2101 hardware.

## 🔐 Share diagnostics safely

Never publish these files or raw responses:

- `%LOCALAPPDATA%\CodexUsageMeter\host.json`
- `http://127.0.0.1:8787/api/host`
- `firmware/sdkconfig`, `firmware/sdkconfig.local`, or `firmware/sdkconfig.old`
- a setup-screen screenshot that shows the temporary AP key

They may contain the HMAC pairing token, Wi-Fi credentials, or other device setup
values. `/api/usage` and `/api/device` may contain the complete account email when no
explicit `-Label` overrides it, as well as plan and quota data; treat both as private.
Neither endpoint should contain authentication tokens, cookies, or auth-file contents.
`/api/transports` may reveal a BLE address, and logs may contain
local usernames, paths, IP addresses, SSIDs, or error context.

For a public issue, the `/healthz` response is the safest starting point. Before adding
other output, replace account emails, usernames, local paths, host IDs, pairing tokens,
Wi-Fi names and passwords, IP addresses, BLE addresses, quota values, and setup keys with clear
placeholders. Keep timestamps and state names when they are relevant to ordering.
