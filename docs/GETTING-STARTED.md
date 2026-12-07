# CodexMeter installieren

[Projektübersicht](../README.md) · [Screenshots](SCREENSHOTS.md) · [Dokumentation](README.md)

## Voraussetzungen

- **Display:** Waveshare ESP32-S3-Touch-AMOLED-2.16, USB-Datenkabel und ein 2,4-GHz-Heim-WLAN. Sichere vor der Neueinrichtung das passende [Hersteller-Recovery-Image](INSTALLATION.md).
- **Rechner:** Python 3.10+ und Node.js 20+. Starte den Installer als normaler Benutzer unter dem Konto, das Codex oder [Claude Code](CLAUDE-COMPANION.md) nutzt. Der Rechner mit dem Begleitdienst muss für neue Werte eingeschaltet und wach sein.

Der Starter prüft das signierte Begleitdienstpaket aus einem [GitHub-Release](https://github.com/marcgriesshaber/CodexUsageDisplay/releases). Du brauchst keinen Git-Checkout, aber für die Einrichtung ein interaktives Terminal. Wenn du das Skript zuerst prüfen willst, lade [`install.sh`](../install.sh) oder [`install.ps1`](../install.ps1) herunter und führe es erst danach lokal aus.

## Linux, Ubuntu unter WSL und macOS (Bash)

Du brauchst `curl`. Unter Linux und WSL muss für die Dienstinstallation ein systemd-Benutzermanager laufen, unter macOS startet der Dienst bei der grafischen Anmeldung. Für einen USB-Flash aus WSL muss das Gerät dort als serieller Anschluss verfügbar sein; alternativ flashe aus Windows.

```bash
curl -qfsSL --max-time 30 https://raw.githubusercontent.com/marcgriesshaber/CodexUsageDisplay/main/install.sh | bash
```

## Windows (PowerShell)

Öffne Windows PowerShell 5.1 oder PowerShell 7 als normaler Benutzer. Der Dienst startet über eine geplante Aufgabe bei deiner Anmeldung.

```powershell
irm https://raw.githubusercontent.com/marcgriesshaber/CodexUsageDisplay/main/install.ps1 -UseBasicParsing -TimeoutSec 30 -ErrorAction Stop | iex
```

## Einrichten und koppeln

Wähle mit **↑/↓**, bestätige mit **Enter** oder brich mit **Esc** ab:

- **Install the companion service only:** Richtet nur den Dienst auf diesem Rechner ein, ohne USB oder Kopplung. Der Zugriff aus dem Heimnetz erfordert deine Zustimmung.
- **Set up a new display:** Schreibt die Begleitfirmware per USB und führt durch die weitere Einrichtung. **Gespeichertes WLAN, Kopplung und Geräteeinstellungen werden dabei gelöscht.** Bestätige den Flash nur für das richtige Board und wähle den USB-Anschluss deines Displays. Wird er nicht angezeigt, wähle **Scan ports again**. Falls das Board im Download-Modus bleibt, drücke kurz **RESET**, ohne **BOOT** zu halten. Für einen neuen Dienst fragt der Assistent separat nach LAN-Zugriff.

- **Windows:** Lass das Display per USB verbunden, damit der Assistent die Kopplungsdaten übertragen kann. Scanne den QR-Code auf Seite **1/3** mit der Handykamera, tritt dem temporären Display-WLAN bei und wähle auf der Einrichtungsseite dein 2,4-GHz-Heim-WLAN.
- **Linux und macOS:** Folge den Hinweisen im Assistenten zur [geschützten lokalen Kopplung](PAIR-DISPLAY.md).

Sobald die Quoten auf dem Display erscheinen, kannst du es an einem USB-Netzteil betreiben. Der Begleitdienst bleibt im Heimnetz erreichbar.

## Erweitert: Vorab prüfen, Version wählen und getrennte Rechner

Release und Dienstpaket prüfen, ohne zu installieren oder auf ein USB-Gerät zuzugreifen:

```bash
curl -qfsSL --max-time 30 https://raw.githubusercontent.com/marcgriesshaber/CodexUsageDisplay/main/install.sh | bash -s -- --service-only --dry-run
```

```powershell
& ([scriptblock]::Create((irm 'https://raw.githubusercontent.com/marcgriesshaber/CodexUsageDisplay/main/install.ps1' -UseBasicParsing -TimeoutSec 30 -ErrorAction Stop))) --service-only --dry-run
```

| Option | Wann verwenden? |
| --- | --- |
| `--service-only` | Direkt zur Dienstinstallation, ohne Gerätefragen. |
| `--advanced` | Releasereihe und Version im Terminal auswählen. |
| `--version TAG` | Genau diesen veröffentlichten Tag verwenden. Für einen Vorab-Tag zusätzlich `--preview`; ohne Tag erlaubt `--preview` auch die automatische Auswahl von Vorabversionen. |
| `--dry-run` | Pakete prüfen, nichts installieren. Mit `--flash-only` das USB-Paket prüfen. |
| `--flash-only` / `--skip-flash` | Am USB-Rechner nur flashen; am Dauerrechner den Dienst einrichten und koppeln, ohne erneut zu schreiben. Der USB-Rechner darf nach dem Koppeln aus sein. |
| `--skip-pairing` | Kopplung auf später verschieben. Die Verbindung gilt dann nicht als geprüft. |
| `--update-companion` | Einen verwalteten Dienst bewusst aktualisieren. Ohne Tag prüft der Updater GitHub **Latest**. Kein USB, keine erneute Kopplung. |

**Bereits geflasht?** Bei einem Abbruch nach erfolgreichem Flash mit `--skip-flash` fortsetzen. Wenn du vorher einen Tag angegeben hast, verwende denselben `--version TAG`. Wenn der Download hängt, brich mit **Strg+C** ab und beginne mit dem Trockenlauf.

## Updates, Migration und Hilfe

- **Firmware:** Von 1.0.0 auf 1.1.0 einmal die [USB-OTA-Migration](INSTALLATION.md) verwenden; sie behält WLAN und Kopplung. Signierte Folgeupdates findest du am Display unter **Settings → Software update**. Das Gerät installiert erst nach deiner Bestätigung.
- **WLAN erneut einrichten:** Halte den Touchscreen fünf Sekunden gedrückt. Das öffnet den Einrichtungsmodus, ohne erneut zu flashen.
- **Bestehender Dienst (1.1.1):** Die [Migrationsanleitung](COMPANION-MIGRATION.md) zeigt, wie du den alten Dienst sicherst und bei Bedarf wiederherstellst. Einen unbekannten Prozess auf Port 8787 nicht beenden; vorhandene Kopplungsdateien nicht löschen.
- **Fehlersuche:** [Begleitdienst einrichten und prüfen](BEGLEITDIENST.md) · [Kopplung wiederholen](PAIR-DISPLAY.md) · [USB-Installation und Wiederherstellung](INSTALLATION.md).
