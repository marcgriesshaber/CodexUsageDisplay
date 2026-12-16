# Third-party notices

The imported [Waveshare CodexMeter source and simulator](https://github.com/waveshareteam/codex-meter/tree/7c6db73b923ce842ca4746ca735220ed9794d5e7) retain the upstream [`LICENSE`](LICENSE), MIT, Copyright (c) 2026 CodexMeter contributors, and all original source notices.

| Component | Source of versions and notices |
| --- | --- |
| GitHub Octicons | [Primer Octicons](https://github.com/primer/octicons) `mark-github`, `git-pull-request`, `code-review`, `issue-opened` (24px SVG and derived display masks), [MIT](LICENSE-Octicons), Copyright (c) 2026 GitHub Inc. |
| ESP-IDF, Waveshare BSP, and other firmware components | [Firmware lockfile](firmware/dependencies.lock) and each resolved component's license and notices |
| Simulator LVGL and cJSON | [Simulator dependency pins](ui-simulator/CMakeLists.txt), [LVGL license](https://github.com/lvgl/lvgl/blob/85aa60d18b3d5e5588d7b247abf90198f07c8a63/LICENCE.txt), and [cJSON license](https://github.com/DaveGamble/cJSON/blob/c859b25da02955fef659d658b8f324b5cde87be3/LICENSE) |
| Optional legacy Windows BLE helper dependencies | [Windows requirements](ble/requirements-windows.txt) and each installed package's license; fetched separately, not bundled as Python wheels |

The root MIT license does not relicense these dependencies. For each binary release, inspect the exact dependency and link outputs; retain the copyright and license texts required by the components actually distributed, including transitive components. This table is a starting point, not a complete binary bill of materials.

`hudsonbrendon/ai-usage-monitor` (MIT, Copyright (c) 2026 Hudson Brendon) and `openai/codex` (Apache-2.0) were inspected separately; neither repository was vendored or used as source code for this baseline.
