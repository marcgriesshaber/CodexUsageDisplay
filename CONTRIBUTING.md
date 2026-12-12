# 🤝 Contributing


Thank you for helping improve CodexMeter. The project spans a cross-platform companion,
a legacy Windows BLE helper, shared firmware policies and UI, and hardware-specific device
integration. Keep contributions focused, reviewable, and verifiable.

## 🧰 Development environment

- Windows, macOS, or Linux and Node.js 20+ for companion changes
- Native Windows Python 3.11+ for BLE changes
- CMake, a compiler, and SDL2 for the UI simulator
- The pinned ESP-IDF 5.5.5 environment for complete firmware builds

The host test suite uses synthetic providers and does not require account credentials.
For owner-operated Windows integration, see the [companion setup guide](docs/COMPANION-SETUP.md).
The legacy Windows BLE helper uses `scripts/prepare-ble-windows.ps1`. Never commit `.runtime/`.

## 🔌 Adding hardware support

The Waveshare ESP32-S3-Touch-AMOLED-2.16 is the current supported reference target.
New hardware support must not overwrite or silently weaken that target's defaults.
A hardware-port contribution should:

- introduce an explicit board target or profile and isolate BSP, display, touch, power,
  sensor, and provisioning adapters;
- reuse the shared usage snapshot, activity policy, UI model, and transport contracts
  where the hardware permits;
- document feature differences, build and flashing steps, and known limitations in English;
- add host/build tests where practical and record physical validation for every feature
  claimed as supported; and
- remain marked experimental until its build, protocol behavior, UI output, and
  physical-device results are documented in the [test report](docs/TEST_REPORT.md) or an equivalent board-specific guide.

## 🌿 Branches and commits

- Branch from the latest `main` using `feat/<topic>`, `fix/<topic>`, or
  `docs/<topic>`.
- Keep each commit focused on one clear concern. Recommended prefixes are
  `feat:`, `fix:`, `docs:`, `test:`, and `refactor:`.
- Do not copy the project into another versioned directory. Maintainers create
  checkpoint tags when a rollback point is useful.
- When a host-protocol change requires a matching firmware change, include both
  in the same pull request and document the compatibility impact.

## Display screens and Screen lineup

A display screen change is not complete until **Device settings → Screen lineup** matches the firmware. When adding, changing, renaming or removing a screen, review the shared editor in the **same PR**. Do not defer the editor or its preview to a follow-up.

- **New or removed swipe page:** add or remove its tile, label and preview in the shared editor (`public/settings.html`, `public/settings.js`, `public/styles.css`, `public/tiles.webp`). Keep the firmware's saved layout and the phone and companion settings APIs in sync. Existing saved layouts must still open a valid page. A setup prompt or confirmation dialog is not a swipe page and does not get its own tile.
- **Changed appearance or behavior:** regenerate the affected preview from the current [SDL simulator](ui-simulator/README.md) with sample data. Update the tile text or controls if their meaning changed. If nothing in the editor needs to change, explain why in the PR rather than making an empty edit.
- **Review before merge:** verify the saved order on the display, that hidden pages are skipped and can be restored, that the last usage page cannot be hidden, and that Settings stays last. Check the shared editor from both entry points (phone and companion). Include a current simulator capture and browser screenshot for visible changes. Use [the swipe test](ui-simulator/check-widget-swipes.py), [browser test](test/phone-settings-browser.py) and [packaged asset comparison](test/shared-settings-assets.py) as applicable.

## ✅ Test matrix

Run the checks that match your changes and record the results in the pull
request:

| Area changed | Minimum check |
| --- | --- |
| Node.js host, protocol, or polling | `npm test` |
| BLE helper | `.\.runtime\ble-venv\Scripts\python.exe -m unittest discover -s ble\tests -p "test_*.py"` |
| Orientation, battery, or pure firmware logic | `cmake -S firmware/host_tests -B firmware/host_tests/build-ci -G Ninja` then build that directory and run `ctest --test-dir firmware/host_tests/build-ci --output-on-failure` |
| LVGL UI | Build and run the SDL simulator; inspect the overview, details, and every affected state |
| BSP, Kconfig, or device transport | Complete target build; add physical verification for every affected hardware target |
| Documentation | `npm run test:docs` and `git diff --check` |

For UI changes, include simulator screenshots. For hardware bugs, state the
board, ESP-IDF version, transport mode, and minimal reproduction steps.

## 🔐 Credentials and privacy

Never commit Wi-Fi passwords, pairing tokens, `host.json`, OAuth credentials,
cookies, personal quota JSON, unredacted logs, or a local Codex runtime. Pay
special attention to these ignored paths and artifacts:

- `.runtime/`
- `.env` and `.env.*`
- `host.json`
- `firmware/sdkconfig` and `firmware/sdkconfig.local`
- `%LOCALAPPDATA%\CodexUsageMeter\`
- Logs and screenshots containing LAN addresses, host IDs, or device identifiers

Do not publish a ZIP of a development working directory or reuse an existing
`firmware/build` binary as a public release artifact. Public firmware must come from a
clean build with empty compile-time Wi-Fi and pairing secrets, followed by a fresh
artifact scan.

Do not open a public issue for a vulnerability. Follow [SECURITY.md](SECURITY.md)
to report it privately.

## 🔎 Pull request checklist

Before submitting, confirm that the code, documentation, and defaults agree;
that you have not introduced rapid retries, unauthenticated control surfaces, or
plaintext credentials; and that no generated artifacts were added accidentally.
A passing CI run does not replace on-device testing for display, touch, BLE, or
power-management changes.

## 🌱 Community standards

Participation in this project is governed by the
[Code of Conduct](CODE_OF_CONDUCT.md). Report sensitive conduct concerns
privately rather than placing personal information in a public issue.

## ⚖️ License

This project is distributed under the [MIT License](LICENSE). By contributing,
you agree to provide your changes under that license. Third-party components and
dependencies remain subject to their respective licenses. Preserve attribution and
update the [third-party notices](THIRD_PARTY_NOTICES.md) when adding distributed dependencies.
