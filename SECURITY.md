# Security policy

## Supported versions

| Version | Security fixes |
| --- | --- |
| `main` | Fixes land here first |
| [Latest stable release](https://github.com/marcgriesshaber/CodexUsageDisplay/releases/latest) | Update to the latest stable release when a fix ships |
| Older releases and previews | Not maintained separately |

## Report a vulnerability privately

Use [Report a vulnerability](https://github.com/marcgriesshaber/CodexUsageDisplay/security/advisories/new) on this repository. Do not open a public issue or post credentials, pairing tokens, personal quota data, or unredacted logs. For a finding that affects only the original Waveshare project, use its upstream reporting channel instead.

Include the affected release or commit, operating system, firmware and board versions, affected component, impact, and the minimum information needed to reproduce the issue. Use synthetic data wherever possible. Maintainers will triage the report and coordinate disclosure and upgrade guidance; no fixed response time is promised.

## Deployment boundaries

- **Keep the companion on a trusted LAN.** The current stable firmware uses Wi-Fi. Device requests and responses are authenticated with a shared pairing secret and HMAC-SHA256, but the HTTP payload is not encrypted. Do not forward the service port or expose it to the internet. Use the dashboard and local diagnostics only on the companion computer.
- **Account credentials stay on the companion.** The display receives quota snapshots, not provider sign-in credentials. Treat the pairing secret and temporary Wi-Fi setup credentials as passwords. Keep them out of source, logs, screenshots, and reports. If a real credential is exposed, revoke or rotate it before treating deletion as remediation.
- **Use official release assets.** The normal companion launcher checks the signed companion manifest. The display checks signed OTA manifests and verifies firmware before switching slots. A standalone USB checksum detects corruption, not provenance; use trusted packages and follow the [recovery guide](docs/INSTALLATION.md).
- **Legacy builds differ.** The earlier BLE baseline authenticates the link but does not encrypt usage JSON. Development provisioning and standalone builds have separate constraints. See the [security and transport references](docs/README.md).
