# CodexDeskDisplay: technical specification for standalone mode

Version 1.0 | November 27, 2026 | Historical development brief, not shipping firmware

The [released companion workflow](GETTING-STARTED.md) is separate. This specification describes the original no-host goal and does not establish that it was delivered.

## 1. Goal and requirements

A standalone desk display using the ordered Waveshare ESP32-S3-Touch-AMOLED-2.16 (480 × 480). It shows actual Codex subscription quota, not API costs or estimated token counts. After setup it uses only USB-C power and a 2.4 GHz Wi-Fi connection to the internet. No PC, home server, cloud relay, or extra service during operation. Initial setup may use a PC or smartphone.

**Required:** Direct Codex reads, dynamic windows (typically five hours and seven days), remaining percentage, reset time, last successful refresh, error status, automatic reconnection, persistent configuration, separate OAuth sign-in, token refresh, secure storage, and USB installation with documented recovery. Prefer the existing UI and provide actual simulator screenshots before redesigning it.

**Desired:** Local web setup with physical confirmation, manual refresh, brightness and night mode, AMOLED burn-in protection, and OTA with rollback in the first stable release. Prefer a device-code flow; a secure import from a separate session was an acceptable fallback only if authorized. Claude may be added later; it is not required for Codex acceptance. No usage history, multiple users, or Home Assistant in standalone v1.

## 2. Sources and feasibility review (Gate 0)

- Baseline: https://github.com/waveshareteam/codex-meter for hardware drivers, UI, and simulator.
- Reference: https://github.com/hudsonbrendon/ai-usage-monitor for direct usage reads, refresh, and provisioning.
- Official Codex source: https://github.com/openai/codex for auth, data, and CLI options.
- Hardware: https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-2.16
- SDK: https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/
- Codex auth: https://developers.openai.com/codex/auth/

These planning links were not rechecked when the original brief was written. Before implementation, prove reachability, actual features, license texts, commit SHAs, hardware revision, build commands, SDK/BSP/LVGL versions, and API contracts. ESP-IDF 5.5.x and LVGL were initial assumptions; pin upstream-compatible versions. Do not invent API fields or build results. If a source is missing, justify the replacement and leave Gate 0 open. Do not bypass safeguards or service restrictions. Report unsupported direct access as a blocker.

## 3. Repository and workflow

The original plan used a private GitHub repository named CodexDeskDisplay, with Actions and agents granted only necessary access. Preserve the imported repository history and the `upstream` remote. Clone references outside the working repository. Check license compatibility, retain license and copyright notices, and do not relicense third-party work wholesale. Recheck licenses and branding before publication.

Historical PowerShell example; adapt URLs and branch to the verified repository, not a release instruction:

```powershell
mkdir C:\Development\CodexDeskDisplay
cd C:\Development\CodexDeskDisplay
git clone https://github.com/waveshareteam/codex-meter.git firmware-base
git clone https://github.com/hudsonbrendon/ai-usage-monitor.git reference-usage
cd firmware-base
git remote rename origin upstream
git remote add origin https://github.com/<OWNER>/CodexDeskDisplay.git
git push -u origin HEAD
```

Use feature branches and reviewed PRs; protect `main` and require CI. Keep personal credentials, `auth.json`, Wi-Fi passwords, dumps, private keys, and real HTTP responses out of Git, CI, prompts, and logs. Configure `.gitignore` and secret scanning where available.

Proposed layout, retaining upstream structure where possible:

```text
AGENTS.md                  # agent rules
README.md                  # project overview
LICENSE / THIRD_PARTY_NOTICES.md
firmware/                  # ESP-IDF, BSP, and UI
simulator/                 # existing SDL preview, where available
tests/                     # fixtures and unit/integration tests
scripts/                   # build, flash, release
docs/                      # specification, architecture, security, setup, and testing
.github/workflows/         # CI build and tests
```

## 4. Architecture and data

OpenAI → HTTPS over Wi-Fi → ESP32 Usage Provider → Usage Service → LVGL UI. Network and authentication run on device with no incoming internet exposure. Run network activity in a FreeRTOS task; send UI updates through a queue or thread-safe LVGL mechanism. Do not block the UI thread on HTTPS. Keep existing drivers and power management where possible.

Modules: NetworkManager (Wi-Fi, reconnection, SNTP), HttpClient (TLS, timeouts), CredentialStore (encrypted NVS), AuthManager (sign-in/refresh), CodexProvider (HTTP and JSON), UsageService (polling, snapshots, backoff), DisplayController (UI), Provisioning (local setup), and UpdateManager (OTA and rollback). Leave room for a future Claude provider without building a general-purpose framework.

`UsageSnapshot`: provider, optional `planType`, `windows[]`, `fetchedAtUtc`, status, and `lastErrorCategory`. `UsageWindow`: label/identifier, optional `usedPercent`, `durationSeconds`, and `resetAtUtc`. Validate ranges and show unknown as N/A, never as 0%. Remaining equals 100 minus `usedPercent`. Compute the countdown from a synchronized clock, not the number of polls. Do not fabricate values for an expired window before it refreshes. Use local time zones for display only.

## 5. Codex data and authentication

The original brief cited `GET https://chatgpt.com/backend-api/wham/usage` as an observed internal implementation, not a stable third-party contract. Establish an authorized contract using current sources before any live testing. A developer-platform API key is not a substitute for subscription quota.

Example fields, not guaranteed: `rate_limit.primary_window.used_percent`, `limit_window_seconds`, `reset_at`, and analogous fields in `secondary_window`. Use synthetic fixtures with complete, absent, unknown, and invalid fields. Tolerate unknown fields and bound response size.

Preferred sign-in: the display initiates a separate approved device-code flow and shows a provider URL and short-lived code. The owner approves on a phone or PC. Follow server polling instructions and handle pending, expiration, and denial. CLI support alone does not authorize an independent firmware client. Never ask for the account password on the display or use another OAuth client without permission.

A fallback was considered only if the provider authorized transferring a separate isolated `CODEX_HOME` session through a protected local USB channel. Do not use LAN HTTP or share a refresh token between the CLI and display. The owner performs sign-in; agents receive no real tokens. Until authorization is documented, use synthetic fixtures only.

Serialize refresh, persist rotated token pairs consistently, and account for power loss before commit. Require new sign-in on `invalid_grant`. After HTTP 401, retry at most once after refresh; do not bypass 403. Honor `Retry-After` on 429 and back off with jitter on network failures. Default to five minutes, configurable from 5 to 15. Mark the last good data as stale or offline after failures.

## 6. UI and setup

Use the existing design as reference. Capture actual 480×480 simulator screenshots with mock data, not generated images. Show Codex, remaining percentages, countdown per window, Wi-Fi status, and last success. Proposed thresholds: green above 40%, yellow 21–40%, red at or below 20%. Add non-color cues and distinguish used from remaining. Touch controls: refresh, settings, connection, brightness, sign-out, and device information. Hide absent windows or show N/A. No invented live values. Use night mode, idle dimming, and pixel shifting where supported.

First boot opens a time-limited, randomly password-protected hotspot only after physical activation. Select Wi-Fi, connect, set the clock, then sign in separately. Close the hotspot afterward. Change settings by touch or a time-limited local UI. No persistent unauthenticated admin portal. Optional mDNS: `codex-display.local`; show the IP on screen. Authenticate sensitive changes and updates and never offer token export. A physically confirmed factory reset removes credentials and Wi-Fi settings.

## 7. Security and privacy

Require TLS CA and hostname verification with trusted time. No insecure flags. Encrypt credentials in NVS and document key and flash protection. Hardware fuses and Secure Boot changes require a hardware test, a recovery plan, and explicit owner approval. Do not use real credentials in the simulator or CI. Log only status codes and error categories. No third-party telemetry or port forwarding. Defend setup against CSRF, unauthorized access, and replay; if a secure web channel is unavailable, use USB or touch for sensitive settings. Signing out clears local tokens. Revoke them server-side only if supported, otherwise direct the owner to account security settings.

## 8. Builds, installation, and updates

On Windows, install Git, VS Code, and the official ESP-IDF extension. Pin the exact SDK version from the baseline. Build the original firmware first, save recovery images and instructions, connect via USB-C data cable, and identify the correct COM port in Device Manager. Example from the firmware directory:

```powershell
idf.py set-target esp32s3
idf.py build
idf.py -p COM5 flash monitor
```

Replace `COM5`; follow upstream build and partition instructions. Exit the monitor with `Ctrl+]`. Test display, touch, and networking before flashing a new build. Do not use `erase-flash` without deliberate approval. Verify boot/reset steps against the exact board documentation. After installation, disconnect the PC and use a 5 V USB supply.

OTA needs two suitable app partitions, `otadata`, and enough flash. Use an authenticated upload or signed HTTPS release. Verify compatibility, signature or integrity, and version. Write the inactive partition, reboot, run self-tests, and only then confirm the boot. Roll back on failure. Interruptions must not damage the active firmware. Version configuration migrations and keep them backward compatible. Retain USB recovery. Releases include the OTA app BIN, full USB bundle with offsets and manifest, checksums, release notes, and instructions. Do not put secrets in builds.

## 9. Development phases

- **P0, analysis:** Review sources, licenses, hardware, SDK, and auth contract. Record decisions and build steps. Stop on incompatible licensing or unsupported direct auth or usage. Deliver a verified `PLAN.md` and upstream SHAs.
- **P1, firmware baseline:** Build original firmware and simulator; define mock provider and data model and capture the UI. No redesign. Record actual owner hardware results separately.
- **P2, network/auth:** Wi-Fi, SNTP, TLS, authorized direct reads, separate sign-in, refresh, and protected storage. Prove real data without a host before extending UI or OTA. Keep evidence secret-free.
- **P3, UI/integration:** Connect the live provider, add status/countdown and touch/brightness/night controls, and provide simulator captures and tested build.
- **P4, release:** USB scripts, OTA layout and rollback, CI, packages, setup, and recovery. Deliver a reproducible release pipeline.
- **P5, test and independent review:** Unit, integration, and physical tests, plus security, licensing, and error handling. State blockers and tests not run. Integrate after gates pass; coordinate concurrent changes to the same auth or UI interfaces.

## 10. Acceptance criteria (definition of done)

- AC01: A clean build reproduces with pinned dependencies; CI passes.
- AC02: The 480×480 UI boots, touch works, and real screenshots are available.
- AC03: Quota matches the authorized reference for the same account and time, including rounding and absent windows.
- AC04: At least 24 hours on a USB power adapter and Wi-Fi with the PC off, no relay or home server, and refreshed data.
- AC05: Independent refresh after expiry or during a controlled test; invalid refresh requires sign-in without a loop.
- AC06: Exercise Wi-Fi outage, DNS/TLS errors, HTTP 401/403/429/5xx, invalid JSON, and missing windows; mark old data stale.
- AC07: Power loss and reboot retain configuration and valid credentials; factory reset removes them.
- AC08: No secrets in Git, logs, CI artifacts, or web responses; TLS checks and protected setup are active.
- AC09: Test successful OTA, rejected wrong or corrupted image, interruption, rollback, and documented USB recovery.
- AC10: Test night mode, manual refresh, and burn-in mitigation; network operations do not block UI.
- AC11: README, architecture, security, flashing guide, license notices, release assets, and test report are complete.
- AC12: The owner verifies physical hardware and real authentication. Simulator or mock-only testing is insufficient.

## 11. Handoff

`AGENTS.md` points to requirements, architecture boundaries, secret-handling rules, build/test commands, and acceptance criteria. The lead opens dependency-ordered issues and every PR explains summary, tests, risks, and open items. Do not publish, burn eFuses, delete production data, or access real accounts without approval.

The owner authorizes repository access, prepares the Windows toolchain, connects a data cable, flashes the baseline, performs hardware tests, confirms OpenAI sign-in personally, and reviews the UI. After acceptance, use USB power and turn off the PC.

The lead reviews Gate 0 and upstream sources, documents the baseline and pinned dependencies, and prioritizes P1 and P2. Prove direct quota without an external host before extending the UI. Treat absent hardware or authorization as blockers, not passing tests.

## 12. Risks and open decisions

The combined standalone design was not a tested product. Main risk: supported direct OAuth/quota access on the ESP32 and stability of the internal interface. Other risks: board and SDK compatibility, memory usage, secure storage, and the OTA layout. If direct reads are technically unsupported or not allowed, tell the owner rather than silently adding a server. Simulator and hardware approval are required before finalizing the design. Expected cost: the display, optional cable, 5 V supply, and stand; no ongoing service was planned. Do not estimate delivery before Gate 0 and an auth prototype.
