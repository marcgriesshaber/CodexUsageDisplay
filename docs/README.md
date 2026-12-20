# Glancivo documentation

[Project overview](../README.md) · [Screenshots](SCREENSHOTS.md)

## Set up and use

- [Install Glancivo](GETTING-STARTED.md) — Windows, macOS, Linux and installer options.
- [Upgrading from CodexMeter](GLANCIVO.md) — existing installations and update compatibility.
- [Configure and verify the companion](COMPANION-SETUP.md) · [Connect Claude Code](CLAUDE-COMPANION.md).
- [Pair a display](PAIR-DISPLAY.md) · [Display controls](DISPLAY-UI.md).
- [USB firmware and recovery](INSTALLATION.md) · [Migrate an existing companion](COMPANION-MIGRATION.md).

## Develop and release

- [Contributing](../CONTRIBUTING.md) · [Simulator](../ui-simulator/README.md) · [Test report](TEST_REPORT.md).
- [Security](SECURITY.md) · [Firmware releases](RELEASING.md) · [Signed companion releases](COMPANION-RELEASE.md).

## Earlier builds and reference material

- **Upstream Windows/BLE baseline:** [Original reference guide](https://github.com/marcgriesshaber/CodexUsageDisplay/blob/99f77d89e15102845f23545c700b2eb0496ea73d/README.md#compatibility-and-validation) · [Transport protocols](transport.md) · [Troubleshooting](troubleshooting.md). The guide preserves hardware validation, resource measurements, and the synthetic protocol example. It describes the older baseline, not the current Wi-Fi-only release firmware.
- **Standalone development:** [Provisioning](PROVISIONING.md) · [Codex account-access limitations](CODEX-PROVIDER.md) · [Device acceptance](OWNER-ACCEPTANCE.md) · [Architecture](ARCHITECTURE.md). These builds do not provide live Codex quotas without a supported account connection. Do not import tokens or use a preview to flash a factory-new board.
