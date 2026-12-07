# 📟 CodexMeter

See how much Codex and Claude Code subscription usage you have left, and when it resets, on a dedicated desk display.

## Features

- **Both providers at a glance:** Show Codex and Claude Code together, or use either one on its own. Tap the display for quota windows and reset times.
- **Local companion:** Runs on Windows, macOS, or Linux and sends quota data over home Wi-Fi. Account credentials stay on the companion computer, which must be awake for fresh readings.
- **Signed firmware updates:** Check for updates on the display and install them when you confirm.

CodexMeter is an independent project. It shows subscription limits, not API spend.

## Installation

You need a **Waveshare ESP32-S3-Touch-AMOLED-2.16**, a USB data cable for initial setup, and 2.4 GHz Wi-Fi. Run the launcher in an interactive terminal as your normal user with **Python 3.10+** and **Node.js 20+**.

**Windows (PowerShell 5.1 or 7)**

```powershell
irm https://raw.githubusercontent.com/marcgriesshaber/CodexUsageDisplay/main/install.ps1 -UseBasicParsing -TimeoutSec 30 -ErrorAction Stop | iex
```

**Linux, Ubuntu on WSL, and macOS (Bash)**

```bash
curl -qfsSL --max-time 30 https://raw.githubusercontent.com/marcgriesshaber/CodexUsageDisplay/main/install.sh | bash
```

Choose **Install the companion service only** or **Set up a new display**. New-display setup flashes the board and clears saved Wi-Fi, pairing, and display settings. See the [installation guide](docs/GETTING-STARTED.md) for platform requirements, recovery, and advanced options.

## Screenshots

<img src="docs/assets/companion/parallel.png" width="260" alt="Codex and Claude Code quotas on the same display"> <img src="docs/assets/companion/claude-details.png" width="260" alt="Claude Code details with five-hour and seven-day allowances and reset times">

Simulator captures with sample data. See the [full gallery](docs/SCREENSHOTS.md) for single-provider views and Wi-Fi setup.

[Documentation](docs/README.md) · [Releases](https://github.com/marcgriesshaber/CodexUsageDisplay/releases) · [Contributing](CONTRIBUTING.md) · [Security](SECURITY.md) · [MIT License](LICENSE)
