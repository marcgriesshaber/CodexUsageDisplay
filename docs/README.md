# CodexMeter documentation

[Project overview](../README.md) · [Screenshots](SCREENSHOTS.md)

## Set up and use

- [Install CodexMeter (Deutsch)](GETTING-STARTED.md) — Windows, macOS, Linux and installer options.
- [Configure and verify the companion (Deutsch)](BEGLEITDIENST.md) · [Connect Claude Code (Deutsch)](CLAUDE-COMPANION.md).
- [Pair a display](PAIR-DISPLAY.md) · [Display controls](DISPLAY-UI.md).
- [USB firmware and recovery (Deutsch)](INSTALLATION.md) · [Migrate an existing companion (Deutsch)](COMPANION-MIGRATION.md).

## Develop and release

- [Contributing](../CONTRIBUTING.md) · [Simulator](../ui-simulator/README.md) · [Test report](TEST_REPORT.md).
- [Security](SECURITY.md) · [Firmware releases](RELEASING.md) · [Signed companion releases](COMPANION-RELEASE.md).

## Earlier builds and reference material

- **Upstream Windows/BLE baseline:** [Original reference guide (English)](https://github.com/marcgriesshaber/CodexUsageDisplay/blob/99f77d89e15102845f23545c700b2eb0496ea73d/README.md#compatibility-and-validation) · [原版参考指南（简体中文）](https://github.com/marcgriesshaber/CodexUsageDisplay/blob/99f77d89e15102845f23545c700b2eb0496ea73d/README.zh-CN.md#compatibility-and-validation) · [Transport protocols](transport.md) · [Troubleshooting](troubleshooting.md). The reference guides preserve hardware validation, resource measurements, and the synthetic protocol example. They describe the older baseline, not the current Wi-Fi-only release firmware.
- **Standalone development:** [Provisioning](PROVISIONING.md) · [Codex account-access limitations](CODEX-PROVIDER.md) · [Device acceptance](OWNER-ACCEPTANCE.md) · [Architecture](ARCHITECTURE.md). These builds do not provide live Codex quotas without a supported account connection. Do not import tokens or use a preview to flash a factory-new board.
