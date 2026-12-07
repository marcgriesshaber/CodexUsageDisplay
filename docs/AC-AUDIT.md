# CodexUsageDisplay standalone acceptance audit

**November 29, 2026; commit `d144cc57e721a3d6706b9d608da4c95c74ef72cb`.** The USB beta used a Windows host. The protected development build had standalone Wi-Fi, but no direct quota. This audit used [specification §10](SPECIFICATION.md#10-acceptance-criteria-definition-of-done), the [owner checklist](OWNER-ACCEPTANCE.md), and issues `#2`–`#7` in `marcgriesshaber/CodexUsageDisplay`. Later USB and UI changes are not evidence for the audited commit.

## What the follow-up PR changed and checked

- **USB:** The new ZIP installer validates without a COM port. `--flash` lists USB serial ports, requires deliberate selection even when only one is present, and shows esptool write progress per image. It reports success only after successful process exit. Tests cover COM selection, cancellation, failure after 100%, corrupt images, and refusal to write a protected package. No physical USB run was made. Published beta.2 still used the older installer.
- **UI:** The actual 480×480 SDL renderer showed larger controls, better contrast, distinct normal and effective night brightness, and SSID correction without re-entry. Mouse and keyboard tests covered companion and standalone fixtures, not real account access, touch, or panel brightness.
- **Failure handling:** A failed first connection from an already-started Wi-Fi station no longer blocks the worker. After a rejected switch, a recovered network again displays as connected. An incomplete factory reset rejects a pending OTA boot immediately, while already-confirmed firmware stays in the local error state. Host tests prove the connection and boot decisions, not radio, reset, or flash behavior.
- **Builds:** ESP32-S3 baseline and protected candidate built locally with ESP-IDF 5.5.5. The protected installer refused `--flash` without a device. Final CI jobs, including Windows, were recorded in the PR. Direct quota, login, refresh, and device acceptance remained open.

## Baseline findings on `d144cc5`

| Criterion | Evidence at the audited commit | Remaining checks |
| --- | --- | --- |
| AC01 — Build and CI (`#3`, `#6`) | Green baseline, OTA, protected, host/policy, and `draft` jobs. ESP-IDF image digest and component lockfile pinned; CI requires an unchanged lockfile. | Verify the final SHA, exact shipped profile, and package. No byte-for-byte independent rebuild or standalone v1 proof. |
| AC02 — UI, touch, screenshots (`#3`, `#5`) | Shared LVGL, [baseline SDL screenshots](TEST_REPORT.md#original-ui-before-changes), [interaction evidence](DISPLAY-UI.md#local-evidence), and CI smoke. | Confirm board revision, boot, and physical touch at edges, keyboard, Back, and Close. Render new UI separately; local review images are not tracked. |
| AC03 — Quota parity (`#2`, `#4`, `#5`) | `meter_codex_usage.c` and `host_tests/codex/usage_test.c` handle synthetic dynamic windows, missing fields, valid 0%, and expired windows. Standalone build compiled but `app_main` does not feed live data to the UI. | Gate 0/P2 needs authorized reads and integration. Then owner compares the same account and time, including windows and rounding. |
| AC04 — 24 hours without a host (`#7`) | `main.c:362–372` separates standalone Wi-Fi from host transport, but provides no live quota. | Establish a provider, then run at least 24 hours on USB power and 2.4 GHz, PC off, no relay, with fresh snapshots. |
| AC05 — Refresh and sign-in (`#2`, `#4`) | `meter_codex_poll.c:34–92` distinguishes 401/403 and stops polling. No device login, refresh, or credential lifecycle. | Establish authorized session and refresh contract, then serialize refresh and persist rotated pairs. Require sign-in on invalid refresh, and retry at most once after 401. Owner confirms on device. |
| AC06 — Errors and stale state (`#4`, `#5`) | Offline parser and polling tests cover synthetic HTTP results, invalid or missing quota, backoff, and stale policy. Status `0` collapses transport errors; no production transport or wire `Retry-After` parser. | After gate: separate Wi-Fi, DNS, and TLS errors and exercise 401/403/429/5xx, `Retry-After` as seconds/date, invalid JSON, missing windows, and stale UI end to end. Test outage and recovery without invented values on device. |
| AC07 — Persistence and reset (`#4`, `#7`) | Encrypted Wi-Fi store, driver RAM, save only after IPv4, and missing-key, bad switch, reconnect, and erase tests. `main.c:215–287` persists display options and reset intent, then erases scoped data before networking. | Address startup error and recovery; no account store or deletion. Verify power loss, bad switch, canceled and confirmed reset on hardware; account testing follows gate. |
| AC08 — Secrets, TLS, setup (`#4`, `#7`) | Touch setup without AP in the audited standalone build; rejects missing release Flash Encryption or NVS key. OTA uses HTTPS with certificate bundle (`meter_ota_core.c:124–134`). Signed OTA is not Secure Boot; USB beta is not for real credentials. | Separate Codex TLS and time still absent. Review redacted logs and responses, Git, CI, and exact artifacts. Verify fail-closed storage and approved provisioning on the board. No blanket claim that secrets are absent. |
| AC09 — OTA and rollback (`#6`) | Signed manifest, version/board/hash checks, inactive-slot download, slot selection only after verification, and explicit install confirmation. `host_tests/ota` uses real signature verification with mock HTTP/flash/boot. | Fix boot-confirmation failure; no approved stable feed or protected USB recovery path at that commit. After approval, verify valid update, rejection, interruption, forced-failure rollback, and USB recovery on hardware. |
| AC10 — Night mode, refresh, burn-in (`#5`) | `meter_ui.c:397–417,511–542` caps brightness, dims on idle, and shifts pixels; SDL mouse/pixel evidence. Wi-Fi/OTA use separate tasks. | Manual quota refresh unavailable while live path is blocked. Measure UI response under network faults and verify brightness, dimming, wake without activation, and pixel shift on the display. |
| AC11 — Docs and release (`#6`, `#7`) | README, architecture, security, installation, license, and report existed. `v0.1.0-beta.2` was published November 28, 2026, with USB preview ZIP and checksum, not a stable standalone package. | Align [delivery](V1-DELIVERY.md) and [test evidence](TEST_REPORT.md) with each profile. The provider notes still described an existing CMake change as future work. Stable ZIP, OTA, and approved recovery were outstanding. |
| AC12 — Owner acceptance (`#7`) | No owner proof for the actual board or standalone login. Upstream hardware results, simulation, and CI do not count. | Record exact revision, SHA, profile/package, steps, and results without secrets. Do live and 24-hour tests only after P2. |
| Windows USB without source build (`#6`) | The Python installer required `--port`, checked hashes/layout before USB writes, wrote only with `--flash`, and refused protected writes. CI validated the ZIP and rejected corruption without hardware. | Validate without a port, test selection, cancellation, explicit port and progress, and use the exact ZIP on Windows. The chip type cannot distinguish the intended board from another ESP32-S3; identify the port before confirming. Owner tests physical flash, boot, and recovery. Not a protected standalone flow. |

## Bugs before owner acceptance

1. **Wi-Fi could stay locked after a startup error (AC06/07).** `meter_wifi_standalone.c:136–167` propagated load or initial `esp_wifi_connect()` errors. `meter_wifi_setup.c:42–48` then skipped starting the worker, leaving `LOCKED` and an inaccurate storage error. A rejected network switch could leave `REJECTED` after fallback succeeded (`:23–37`). Test storage faults and connection faults separately: fail closed on storage but allow recovery from connection errors.
2. **A failed factory reset skipped the OTA boot decision (AC09).** `main.c:358–379` returned before `meter_ota_confirm_boot()` on reset or NVS error. A `PENDING_VERIFY` image could run with networking paused until reboot; returning early alone did not make a bootloader decision.[8] `host_tests/ota/discovery_test.c:21–23` stubbed image state as an error. Add offline tests distinguishing factory boot and `PENDING_VERIFY`; observe the OTA approval gate for any code change.

Before the account gate: validate the Windows ZIP and synthetic failures at the final SHA; keep software, board, and release evidence separate. No import, live integration, change to OTA/protection rules, or flashing was part of this audit.

## Official sources on quota and refresh

- **Codex CLI:** Documents beta device-code sign-in and transfer to a machine running Codex, not token import or refresh by independent firmware.[1]
- **Codex App Server:** Device-code login, refresh functions, and `account/rateLimits/read` are RPCs of a running Codex process, not a direct device API.[2]
- **Sign in with ChatGPT:** Documents renewable OAuth sessions for supported models/Responses inference, and explicitly excludes internal ChatGPT APIs for that path.[3][4]
- **Other sources:** Workspace Analytics provides aggregate activity, not personal remaining quota and reset.[5] For combined Plus, Pro, and Business limits beginning December 2026 OpenAI names **Settings → Usage**.[6] The pinned official client test shows an internal detail, not third-party authorization.[7]

**Gate 0 stayed open.** No source established that the same authorized firmware session can directly read and independently refresh access to the matching quota. This does not establish a general prohibition. Ask OpenAI to confirm endpoint, data contract, scope, client registration, and refresh. Only then have the owner verify P2. No production API or account credentials were used.

## Sources

[1] https://learn.chatgpt.com/docs/auth
[2] https://learn.chatgpt.com/docs/app-server
[3] https://developers.openai.com/siwc/token-sharing-open-source/profiles-and-sessions
[4] https://developers.openai.com/siwc/token-sharing-open-source/models-and-inference
[5] https://learn.chatgpt.com/docs/enterprise/analytics-api
[6] https://help.openai.com/en/articles/20001625-understanding-chatgpt-and-codex-usage-limits
[7] https://github.com/openai/codex/blob/57b493a648aa44547f5debf6e3344fcd2b2af529/codex-rs/backend-client/src/client/rate_limit_resets_tests.rs
[8] https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32s3/api-reference/system/ota.html
