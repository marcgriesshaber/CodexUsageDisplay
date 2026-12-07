# Waveshare baseline test report

See the [acceptance audit](AC-AUDIT.md) for requirements AC01–AC12 and the USB installer. This page contains historical results. See [display controls](DISPLAY-UI.md) for the later factory-reset flow.

| Check | Result |
| --- | --- |
| Clean original build in the ESP-IDF 5.5.5 container | Exit 0. App BIN: 1,817,904 bytes; bootloader: 22,272 bytes. No hardware connected. |
| SDL simulator, CMake 3.28.3, SDL 2.30.0 | Release build and four real screenshots using synthetic fixtures. Each is 480×480 and was visually checked. No layout changes. |
| C policy tests | 7 of 7 passed. |
| BLE protocol tests | 18 of 18 passed (Python). |
| Documentation | `npm run test:docs` checked the 14 bilingual upstream documents at the time. |
| Legacy host (Node.js 22, Linux) | 90 passed, 0 failed, 1 skipped. The native named-pipe test runs on Windows; the unsupported-platform rejection test also runs on Linux. |

## Standalone development build (separate from the USB beta)

- The combined ESP32-S3 build linked protected Wi-Fi, signed OTA, and Codex parsing with ESP-IDF 5.5.5. This did not prove sign-in or live data. The USB package from that build passed its layout and checksum checks. The installer rejected `--flash` before accessing a port. It is not installable on an unprepared board; see [provisioning](PROVISIONING.md).
- `bash firmware/host_tests/ota/run.sh` in the pinned SDK container reported 23 successful checks. Device code used real signature verification with test HTTP, clocks, tasks, and flash. Checks included chunked responses, early end, timeout, board mismatch, corrupted image, and boot-slot selection. Background checks must not install. Reboot and physical rollback were not verified.
- The hardware reference shows a square panel with rounded corners. The quota ring is a graphic, not the boundary of the touch surface. These captures show the original UI, not acceptance of the later controls.

## Original UI before changes

| Five-hour overview | Details with a model-specific limit |
| --- | --- |
| ![Five-hour overview with mock quota](baseline/five-hour-overview.png) | ![Details for the five-hour simulation](baseline/five-hour-details.png) |

| Stale mock snapshot | No separate model limit |
| --- | --- |
| ![Cached overview](baseline/cached-overview.png) | ![Details without a separate limit](baseline/no-secondary-details.png) |

`LIVE`, the example address, and all percentages are synthetic. `no-secondary` means no separate **model** limit here, not a missing second standard window. The BLE hints reflect the original firmware; the standalone design does not use a host.

## Standalone acceptance

Use the [device checklist](OWNER-ACCEPTANCE.md) for a later hardware run.

- AC01: Original baseline built; a reproducible standalone firmware build was not established.
- AC02: Simulator screenshots available; physical display and touch tests pending.
- AC03–AC10: Live quota, 24-hour operation, refresh, errors, protected persistence, OTA, night mode, and burn-in protection not accepted for the target firmware.
- AC11: Baseline and test documents available; target firmware release artifacts not available at the time.
- AC12: Owner device and account checks still pending. No flashing, authentication, or irreversible changes took place.

Baseline checks are not approval to use real credentials or publish a release.

## USB preview settings menu

The SDL simulator uses the same LVGL UI as firmware. At 480×480, mouse tests opened settings, visited all five pages, went back and closed the menu, changed brightness from 65% to 55% and back, and enabled night mode. The ESP32-S3 build passed with ESP-IDF 5.5.5 and an unchanged lockfile. NVS persistence and actual panel brightness need physical testing and reboot. Local host setup appears only in firmware built for it. Standalone Wi-Fi, device-code login, OTA, and factory reset were not available in this preview.
