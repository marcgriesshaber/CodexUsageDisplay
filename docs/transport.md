# 📡 Transport Architecture and Protocols

**English** | [简体中文](transport.zh-CN.md)

The host reads quota data only from local Codex app-server processes and stores
a minimized account-list snapshot in a local cache. Up to four isolated account
profiles feed that list. Wi-Fi and BLE deliver the same complete generation to
the device; neither transport queries OpenAI independently:

```text
isolated CODEX_HOME ─┐
isolated CODEX_HOME ─┤── serial global scheduler ── Windows account-list cache
isolated CODEX_HOME ─┤                                      │
isolated CODEX_HOME ─┘                     ┌─────────────┴─────────────┐
                                          │                           │
                                   Wi-Fi HTTP pull                BLE GATT push
                                   mDNS + HMAC v2          Bleak central/client
                                          │                           │
                                          └──── transport manager ────┘
                                                       │
                                                usage_snapshot_t
                                                       │
                                                       ▼
                                                       UI
```

The firmware transport manager accepts only complete, authenticated snapshots
and uses the host-generated `capturedAt` value to select the newest generation.
When both sources carry the same timestamp, the current source is retained so
the UI does not switch needlessly between Wi-Fi and BLE. The overall connection
remains `LIVE` while either source is live. If both sources fail, the device
retains the last snapshot and displays `STALE`.

`-IntervalMs` controls one global scheduling tick—60 seconds by default, with an
allowed range from 60 seconds to 24 hours—plus 0–5 seconds of random jitter.
Initial, newly added, or changed profiles are warmed serially. In steady state,
one tick polls at most one due account in round-robin order, never every account
in parallel. A successful account becomes eligible again after at least the
configured interval. Consecutive failures for that account wait 2, 4, 8, then
15 minutes under the default configuration, independently of healthy accounts.
The ESP32 polls the host cache over Wi-Fi every 5 seconds by default, while the
BLE helper checks the loopback cache every 2 seconds. Neither local read
increases the number of OpenAI requests.

`account/rateLimits/read` is a documented local Codex app-server RPC, not a
standalone public REST quota endpoint for ChatGPT users. The current official
app-server implementation fetches primary usage and detailed reset-credit data
in parallel, so one local RPC may correspond to more than one backend GET.
OpenAI publishes neither a safe cadence for periodic or multi-account polling
nor a guarantee against rate limiting or abuse safeguards; this project therefore
cannot promise that a `429`, automated restriction, or other control will never
occur. A hard minimum interval, serial execution, and per-account failure backoff
limit request amplification. OpenAI's Pro usage guidance also warns that
abusive automated or programmatic data extraction may trigger abuse controls;
this personal quota display has no official exception. The 60-second default,
60-second hard floor, success jitter, single-flight behavior, and backoff are an
engineering trade-off—not an officially approved safe frequency.

For comparison,
[Clawdmeter commit `4c8f109`](https://github.com/HermannBjorgvin/Clawdmeter/tree/4c8f109dbb1878eceb59f938ba35c73be823bedd)
also uses a nominal 60-second cycle. Its Windows daemon updates `last_poll` only
after both its API request and BLE write succeed, however, so a failure can be
retried on the next 5-second tick. Its current `main` obtains response headers by
sending a `/v1/messages` model request with `max_tokens: 1`. This project copies
neither behavior. A
[Clawdmeter PR #29 discussion](https://github.com/HermannBjorgvin/Clawdmeter/pull/29#issuecomment-4529772728)
records public rate limiting with another API query approach and later identifies
[5-second retries as an amplifier](https://github.com/HermannBjorgvin/Clawdmeter/pull/29#issuecomment-4529796805).
No public report of an account ban caused by polling was found, but that absence
does not establish a safe threshold for this RPC or for multiple accounts.

This document describes the BLE v1 byte protocol and runtime behavior in the
current code. Discovery, mutual proof of key possession, fragmentation, parsing,
and acknowledgement have been verified end to end on Windows with a Waveshare
ESP32-S3-Touch-AMOLED-2.16.

## 👥 Isolated account registry

Create each explicit profile through the registration script:

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\add-account.ps1 `
  -Name work -Label "WORK" -PlanLabel "PRO 20X"
```

`-Name` is required, must be a 1–32-character non-email ASCII slug, and becomes
the stable account ID. `-Label` is optional, accepts 1–32 printable ASCII
characters supported by the device font, and is a privacy-safe display override.
Without it, the identity sent to the device is the complete email returned by
`account/read`, for example `user@example.com`. `-PlanLabel` is an optional
per-account plan override. The default layout is:

```text
%LOCALAPPDATA%\CodexUsageMeter\accounts\<Name>\
├── profile.json       display label and optional plan label only
└── codex-home\       isolated CODEX_HOME and file credential store
```

The script builds a temporary profile, forces file-backed credentials in that
isolated home, and runs the official `codex login`. It publishes the profile only
after login succeeds. It never copies the default/global `auth.json`, the ChatGPT
desktop application's authentication state, or another profile's credentials.
The registration script rejects a fifth profile. At runtime, only the first four
valid profiles are accepted; additional valid directories are reported and
ignored.

On every global scheduling tick, the host reconciles the registry. It reads
`profile.json` but only stats `auth.json` and `config.toml`; credential contents
are not parsed, copied, or logged. A new profile joins the request list
automatically. A metadata, credential, or configuration fingerprint change
restarts only that profile's app-server and schedules a fresh serial read. This
means changes inside a registered isolated `CODEX_HOME` are detected, while a
switch in the unrelated global login is never silently copied into the explicit
list. Only an empty account registry uses the legacy default `CODEX_HOME` as one
account. A present but invalid explicit profile fails closed and is reported
instead of silently falling back to global credentials.

An explicit privacy-safe label takes precedence. Without one, the host stores and
sends the complete email returned by `account/read`, such as `user@example.com`.
Authentication tokens, cookies, and auth-file contents are never normalized as
display identity or sent to the device. The stable slug, display identity, status,
captured time, plan label, preferred limit, and extras are carried in each
`accounts[]` entry. A failed account may remain `stale` with its last good usage
while healthy accounts continue to refresh.

Firmware shows that account identity below both page titles. Multiple accounts add a
position such as `WORK | 2/3`; one account shows only the label and disables list
switching. GPIO18/the onboard Key3 selects next on a short press and previous on
a long press of at least 700 ms. The onboard Key2 cannot serve as a GPIO0 input
because it also pulls `CHIP_PU` low and resets the chip. The default-disabled
`CONFIG_METER_EXTERNAL_PREVIOUS_BUTTON_GPIO0` option is only for a separate
external button wired directly from GPIO0 to ground.

## 🔀 Transport modes

The Windows host selects a path with `start-host.ps1 -Transport <mode>`. The
ESP32 makes an independent choice under
`menuconfig > CodexMeter > Network and host > Usage data transport`.
Both sides must enable at least one transport in common.

| Mode | Windows host | ESP32 firmware |
| --- | --- | --- |
| `wifi` / `Wi-Fi only` | HTTP; advertises mDNS only when bound to a non-loopback address, and does not start the Bleak helper | Starts Wi-Fi pull only |
| `ble` / `BLE only` | Starts the helper and forces HTTP to listen on loopback only | Starts the NimBLE peripheral only |
| `both` / `Wi-Fi + BLE` | Runs both transports | Runs both transports |
| `auto` / `Auto` | Currently equivalent to `both` | Currently equivalent to `Both`; the manager selects the newest snapshot |

`auto` is currently a semantic entry point reserved for future power and
priority policies; it does not mean that only one transport is started today.
The host script defaults to `wifi`, while the firmware defaults to `Auto`.

The BLE helper may access `/api/host` and `/api/device` only at
`http://127.0.0.1:<port>`. It explicitly ignores Python environment and system
HTTP proxies so a loopback response containing the pairing token is never sent
to a proxy accidentally. Consequently, `ble` mode forces the local HTTP service
back to loopback even when `-Bind 0.0.0.0` is supplied. To use Wi-Fi in
`both`/`auto`, explicitly pass `-Bind 0.0.0.0`.

### 🪟 Prepare BLE on Windows

BLE requires native Windows Python 3.11+ and Bleak. Do not use WSL Python; it
cannot directly access the Windows Bluetooth/WinRT backend required here.

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\prepare-ble-windows.ps1
powershell -ExecutionPolicy Bypass -File .\scripts\start-host.ps1 `
  -Transport ble
```

The preparation script checks `pip` and `venv`, creates
`.runtime/ble-venv`, and installs the pinned Bleak version; pip resolves its
transitive dependencies. Use `-PythonPath` and `-VenvPath` to choose another
interpreter or virtual environment. At host startup, `-BlePython` can point to
another Windows Python installation that already has the dependencies.

Dual-transport example:

```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\start-host.ps1 `
  -Bind 0.0.0.0 -Transport auto
```

The local diagnostics endpoint, `GET /api/transports`, reports Wi-Fi and BLE
state separately, including the BLE helper's most recently connected device,
last ACK time, and latest error. Like the full-usage endpoint, it is accessible
only from loopback.

A new device must first obtain the host pairing token. A clean public firmware
image temporarily opens a password-protected setup portal. `BLE only` requires
only a token; the Wi-Fi fields, host ID, and manual address may remain empty.
`Auto`/`Both` still requires Wi-Fi plus either a host ID or manual address.
Development firmware may instead receive migration defaults from
`configure-firmware.ps1`. Without a token, the BLE backend stays disabled and
never requests a key automatically through plaintext advertising.

### ♻️ BLE-only pairing and physical recovery

After saving the token and rebooting, `BLE only` no longer starts the Wi-Fi data
transport. If Windows `host.json` is lost, the computer changes, or the token is
replaced, the device needs a recovery path independent of the old token. That
path must not be an unauthenticated BLE command. The current reference board's BSP declares
`BSP_CAPS_BUTTONS=0`, so the firmware uses a local touch gesture: press and hold
any page for 5 seconds to reopen the password-protected setup AP. Configure the
hold time from 3–10 seconds with `CONFIG_METER_BLE_SETUP_HOLD_SECONDS`.

Recovery does not erase the previous configuration; it only reopens the existing
setup portal. The portal still validates the random WPA2 password, page setup
key, AP subnet, and Host/Origin. No BLE characteristic can open or clear the
configuration. If another BLE session remains `LIVE`, the manager continues to
show the newest quota and caches the new AP credentials. When that session ends,
`SETUP` takes priority over the cached snapshot and the UI then displays the AP
name and password. This prevents an old `STALE` snapshot from hiding setup and
avoids downgrading an active data page incorrectly.

## 🌐 Wi-Fi + HTTP v2

- Windows advertises `_codex-meter._tcp.local` over mDNS. TXT records include
  the protocol version, host ID, endpoint path, and authentication type, but not
  the pairing token.
- The device accepts only advertisements that match its target host ID in NVS;
  it falls back to a manual address only when mDNS discovery fails.
- Every `/api/device` request uses a fresh 128-bit nonce. HMAC-SHA256
  authenticates the request and exact response bytes.
- `/api/usage`, `/api/host`, the dashboard, and transport diagnostics are
  loopback-only. The LAN receives only the device endpoint and minimized health
  information.

The byte-level convention follows. Nonces and signatures use lowercase
hexadecimal, and each newline is a single LF byte:

```text
request  = HMAC-SHA256(token,
           "codex-meter-v2\nrequest\n<nonce>\nGET\n/api/device")

bodyHash = SHA256(exactResponseBody)
response = HMAC-SHA256(token,
           "codex-meter-v2\nresponse\n<nonce>\n<status>\n<bodyHash>")
```

The request headers are `X-Meter-Nonce` and
`Authorization: Meter-HMAC <request>`. The response header is
`X-Meter-Signature: <response>`. The response digest covers the exact JSON bytes
sent on the wire, including the trailing LF added by the host.

HMAC provides authentication and integrity, but the HTTP payload remains
plaintext. Expose the Wi-Fi path only on a trusted private network. A passive
observer may see quota data, while a man in the middle may block or relay
requests. Client isolation, VLAN boundaries, captive hotel networks, and strict
firewalls may prevent mDNS or HTTP. The recovery AP always uses
`192.168.4.0/24`. If the normal LAN uses the same subnet, disconnect from that
network before opening the setup portal to avoid APSTA routing conflicts.

## 🔵 BLE v1

### ↔️ Roles and data flow

The ESP32-S3 is the BLE peripheral, advertiser, and GATT server. The Windows
Bleak helper is the central and GATT client. Advertising provides discovery,
not data transport:

1. The ESP32 advertises the service UUID and supplies the name
   `Codex Meter-XXXX` in its scan response. Neither quota data, token, nor an
   authentication digest appears in the advertisement.
2. Windows scans for the service UUID, establishes a BLE connection, and
   subscribes to ACK notifications.
3. Windows reads the ACK characteristic's device hello and verifies the
   `deviceProof` over the current 16-byte challenge. The challenge rotates on
   connection, disconnection, and after every complete message. Until then,
   repeated reads return the same challenge.
4. Windows reads raw minimized JSON from loopback `/api/device`, then binds the
   challenge and sequence into an HMAC stream.
5. The helper fragments the stream for the negotiated ATT MTU and writes the RX
   characteristic sequentially with response. Only after complete reassembly
   does the device verify the signature, parse the JSON, and submit it to the
   transport manager. The manager uses `capturedAt` to decide whether to replace
   the snapshot.
6. The device reports the result for that sequence through an ACK notification
   and rotates the challenge. The helper records a successful synchronization
   only when the status is `ok`.

Within one connection, the helper checks the local cache every 2 seconds and
pushes only when `capturedAt`, service state, or `nextPollAt` changes. The
second-by-second countdown is excluded from the deduplication key. A new
connection sends the current cache once immediately. Each snapshot is attempted
at most three times by default. Scanning and reconnection continue indefinitely
with exponential backoff starting at 1 second and capped at 30 seconds. These
operations do not change the configured app-server refresh interval. The current
firmware accepts at most one BLE connection.

### 🆔 UUIDs

| Purpose | UUID | Properties |
| --- | --- | --- |
| Codex Meter service | `7c2fcb91-2b88-4d46-8c7a-94f91628d101` | Primary service + advertisement |
| RX | `7c2fcb91-2b88-4d46-8c7a-94f91628d102` | Write with response |
| ACK / device hello | `7c2fcb91-2b88-4d46-8c7a-94f91628d103` | Read + notify |

### 🤝 Device hello and mutual proof of key possession

All integers are little-endian. Reading the ACK characteristic returns 52 bytes:

| Offset | Length | Content |
| ---: | ---: | --- |
| 0 | 2 | ASCII `CH` |
| 2 | 1 | Protocol version `1` |
| 3 | 1 | Reserved; currently `0` |
| 4 | 16 | Random challenge |
| 20 | 32 | Device proof |

```text
deviceProof = HMAC-SHA256(token,
              "codex-meter-ble-device-v1\n" || challenge)
```

Windows must verify the device proof before sending quota data, preventing a
spoofed peripheral that does not know the token from receiving a snapshot. The
authenticated stream sent to the device is then:

```text
payloadMac = HMAC-SHA256(token,
             "codex-meter-ble-v1\n" || challenge ||
             uint32_le(sequence) || exactJsonBytes)

stream = payloadMac || exactJsonBytes
```

The device locks the current challenge when the first fragment arrives. After
complete reassembly, it validates the payload HMAC, fragment sequence, UTF-8,
and JSON schema. The challenge rotates after every complete message is handled,
so a completed authenticated stream cannot pass HMAC validation again under the
new challenge. The sequence enforces fragment consistency within one message and
correlates its ACK; the firmware does not currently maintain a monotonic
sequence window across messages. The ACK is a status receipt, not a third
independent HMAC. Security derives from the preceding mutual proof of key
possession and snapshot HMAC.

### 🧩 Fragmentation

The first 12 bytes of every RX write form a fixed header:

| Offset | Length | Content |
| ---: | ---: | --- |
| 0 | 2 | ASCII `CM` |
| 2 | 1 | Protocol version `1` |
| 3 | 1 | Flags: `0x01` first, `0x02` last |
| 4 | 4 | Sequence |
| 8 | 2 | Current data offset within the stream |
| 10 | 2 | Complete stream length |
| 12 | Variable | Stream data |

Fragments must be contiguous, offsets must increase exactly, and the first/last
flags must match the boundaries. The device accepts a complete stream of at most
**2048 bytes**, including the 32-byte HMAC. The current JSON limit is therefore
2016 bytes. An oversized stream returns `too_large` without truncation. The
helper prefers `MTU - 3` from the negotiated MTU as the ATT payload size; when
the MTU is unavailable, it falls back to the 20 bytes usable with MTU 23.

An ACK is always 8 bytes:

```text
"AK" || version_u8 || status_u8 || uint32_le(sequence)
```

Status values are `0 ok`, `1 bad_frame`, `2 auth_failed`, `3 replay` (reserved),
`4 json_invalid`, `5 too_large`, and `6 busy`. The host retries timeouts or
rejections only a bounded number of times; it never writes indefinitely at high
frequency.

After three consecutive failures to read the local cache, the helper actively
ends the GATT session. Firmware immediately drops from `LIVE` to cached/offline,
then the helper resumes scanning with 1/2/4… second backoff capped at 30 seconds.
The reconnect delay resets to 1 second only after at least one valid snapshot is
acknowledged. A spoofed UUID, wrong token, or orphaned helper therefore cannot
produce an indefinite false `LIVE` state.

### 👁️ BLE privacy boundary

The firmware does not currently enable NimBLE link-layer security, OS pairing,
or bonding. The pairing token is an application-layer shared secret; it is not
the same as a device marked “paired” in Windows Bluetooth settings. Mutual HMAC
proves that both parties know the token and prevents a party without it from
forging a valid snapshot. Rotating the challenge after each complete message
prevents a finished authenticated stream from being replayed verbatim; the
sequence alone is not independent replay protection. HMAC does **not encrypt**
JSON, however. A nearby passive observer may still read quota data after a
connection is established, and an active interferer may block the connection.

Both BLE and plaintext HTTP are therefore intended for environments where the
physical area and LAN are reasonably trusted. Do not treat BLE as an encrypted
channel when the quota itself is sensitive. If LE Secure Connections is added
later, retain the application-layer HMAC: link confidentiality and
device/message identity serve different purposes.

## 🏷️ Plan-label boundary

`account/read` exposes `planType` (for example, `pro`), but it does not distinguish
Pro 5x from Pro 20x. `account/rateLimits/read` may expose an optional
`individualLimit`, documented as an effective monthly credit limit; that field is not
a plan entitlement or multiplier. The host maps `planType` to `PRO`/`PLUS` by default
and never guesses the multiplier from percentages, window lengths, monthly credit
limits, or history. After confirming the subscription, override the display using
either approach:

```powershell
$env:METER_PLAN_LABEL = "PRO 20X"
powershell -ExecutionPolicy Bypass -File .\scripts\start-host.ps1 `
  -Transport auto -Bind 0.0.0.0

# Or
powershell -ExecutionPolicy Bypass -File .\scripts\start-host.ps1 `
  -Transport auto -Bind 0.0.0.0 -PlanLabel "PRO 20X"
```

`-PlanLabel` takes precedence, and the autostart script accepts the same option.
The override is uppercased, limited to 20 ASCII characters, must begin and end
with a letter or digit, and is sent to the device in the `/api/device`
`planLabel` field. For an explicit profile, `add-account.ps1 -PlanLabel` is
stored in safe profile metadata and takes precedence over this host-wide
fallback only for that account.

## 🗺️ Roadmap priorities

1. **USB CDC fallback:** discover by VID/PID and chip ID instead of relying on a
   dynamic COM port.
2. **Device-button refresh:** add an authenticated control message, with host-side
   debounce, cooldown, and request coalescing so a button cannot poll the
   app-server rapidly.
3. **Local tray and diagnostics:** consolidate upstream refresh, transport, ACK,
   reconnect, and log-export state.
4. **Trend and burn rate:** retain sparse local history on the host and show
   forecasting on the detail page without adding clutter to the overview.
5. **Signed OTA:** validate the board, version, and signature while preserving
   rollback on failure and serial recovery.
6. **Multiple device bindings:** give every device an independent key,
   allowlist entry, revocation path, and last-seen state.

Before multi-device binding exists, the helper must not send to arbitrary devices
based only on a shared service UUID. Before OTA exists, the autostart service must
not download and install unsigned firmware.
