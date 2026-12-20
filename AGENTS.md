# CodexUsageDisplay

Read [the specification](docs/SPECIFICATION.md), [Gate 0](docs/GATE-0.md) and [the test report](docs/TEST_REPORT.md) before changing firmware. The development repository is `marcgriesshaber/Glancivo`; `marcgriesshaber/CodexUsageDisplay` is only a legacy update mirror; Waveshare is `upstream`.

- Target: the ESP32-S3-Touch-AMOLED-2.16, 480×480, USB power and 2.4 GHz Wi-Fi only during operation. Show subscription quota, never API costs or guessed data. No host, cloud relay, Claude or history in v1.
- Keep the production LVGL UI shared with the SDL simulator. Show real fixture-based screenshots before changes. No live UI integration or OTA ahead of the authorized on-device P2 proof.
- When adding or changing a display screen, follow the [Screen lineup review requirement](CONTRIBUTING.md#display-screens-and-screen-lineup) in the same PR. Do not ship a new swipe page without its phone and companion settings tile.
- No real tokens, `auth.json`, Wi-Fi credentials, response bodies or signing keys in agent inputs, repository, logs, simulator, or CI. Account login is performed by the owner. No TLS bypass, service restriction evasion, flash erase or eFuse operations without the specified approvals.
- Build and host checks: [installation](docs/INSTALLATION.md) and [test report](docs/TEST_REPORT.md). Work on a feature branch and open a PR with evidence and explicit gaps. Do not merge without permission. AC01–AC12 in the specification define done; build and simulator do not substitute for hardware, account and 24-hour tests.
