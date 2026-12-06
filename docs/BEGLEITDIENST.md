# Codex Meter mit Begleitdienst einrichten

**Ziel:** Nur zur Erstinstallation ein USB-Datenkabel verwenden. Danach bezieht das Display Strom vom USB-C-Netzteil und liest das Restkontingent über dein Heimnetz. Der Rechner mit dem Begleitdienst braucht Internet und muss für neue Werte wach sein. Dein Telefon und der Rechner, mit dem du geflasht hast, müssen **nicht** eingeschaltet bleiben, wenn der Dienst auf einem anderen Rechner läuft.

## 1. Den richtigen Rechner wählen

Am einfachsten installierst du alles auf demselben Rechner. Ein dauerhaft laufender Linux-Rechner mit systemd oder ein Mac mini am Netzwerkkabel eignet sich ebenfalls als Host. Das Display braucht ein **2,4-GHz-WLAN**. Kabel und WLAN am selben Router funktionieren; die Geräte müssen sich erreichen können. Kein Gastnetz mit Gerätesperre und keine Portweiterleitung im Router. Installiere den Dienst nicht auf einem öffentlich erreichbaren Interface.

### Download ohne Git-Checkout (auch per SSH)

Der Release-Starter braucht Python 3.10+ und Node.js 20+, aber keinen Git-Checkout und kein `npm install`. Außerhalb von Windows braucht der Starter Bash und `curl`. Im Kanalmenü steht die **neueste öffentlich installierbare Version** neben Stable (Standard) und Preview. Der neueste Versions-Tag nach SemVer wird separat angezeigt: Ist er noch nicht veröffentlicht oder fehlen für den gewählten Modus benötigte Dateien, ist er nicht auswählbar. Unter Windows navigierst du mit **↑/↓**, bestätigst mit **Enter** und brichst mit **Esc** ab. Je nach Terminal unter Linux/macOS sind die Menüs nummeriert. Die neueste installierbare Version des gewählten Kanals ist vorausgewählt. Ist Stable leer, wähle Preview ausdrücklich. Ältere Release-Pakete behalten ihre bisherigen Eingabeaufforderungen. Ohne interaktives Terminal gilt standardmäßig nur der stabile Kanal. Für öffentliche Downloads ist keine GitHub-Anmeldung nötig. Der Starter prüft die heruntergeladenen Assets gegen GitHubs SHA-256-Angaben und bezieht das Setup-ZIP nie aus dem Quellbranch.

Lade `install.sh` bzw. `install.ps1` aus dem offiziellen Projektarchiv für einen von dir geprüften Tag oder Commit herunter und prüfe das Skript vor dem Start. Führe heruntergeladenen Code nicht direkt aus einer Pipeline aus. Auf einem entfernten Linux-Host öffnest du als Codex-Benutzer ein Terminal, z. B. mit `ssh -t owner@companion` (Benutzer und Rechner ersetzen, kein `sudo`). Speichere `install.sh` auf diesem Host und starte dort den Trockenlauf:

```bash
bash ./install.sh --dry-run --skip-flash
```

Unter Windows im Ordner mit dem geprüften `install.ps1` in PowerShell:

```powershell
.\install.ps1 --dry-run --skip-flash
```

`--skip-flash` ist für einen Begleithost mit bereits vorbereitetem Display. Zum Einrichten entferne `--dry-run`. Auf dem USB-Rechner verwende stattdessen `--flash-only` und beachte die Voraussetzungen und Wiederherstellung in Schritt 2 und 3. Für einen Host ohne WLAN nutze zusätzlich `--skip-pairing` und folge Schritt 4.

- Im Menü sind Betas ohne Parameter wählbar. `--preview` wird nur für die automatische Auswahl ohne Terminal oder für einen expliziten Vorschau-Tag benötigt.
- `--version TAG` überspringt die Auswahl und verwendet genau den angegebenen GitHub-Release-Tag. Ersetze `v1.2.3` unten durch den gewünschten Tag. Für einen Vorschau-Tag musst du zusätzlich `--preview` angeben. Fehlen beim angegebenen Release benötigte Dateien, bricht der Starter ab, statt eine andere Version zu wählen.

```bash
bash ./install.sh --version v1.2.3 --dry-run --skip-flash
```

```powershell
.\install.ps1 --version v1.2.3 --dry-run --skip-flash
```

`--version`, `--preview` und `--draft` gehören zum Starter, nicht zu `scripts/setup.mjs`. Auch mit `--version` können spätere Schritte des Einrichtungsassistenten eine Eingabe im Terminal benötigen.

**Entwurf testen (nur mit GitHub-Berechtigung):** Ist `gh` auf dem Rechner für `github.com` mit Zugriff auf den Entwurf angemeldet, kannst du z. B. `bash ./install.sh --draft --version v0.1.0-beta.4 --dry-run --flash-only` ausführen. In PowerShell: `.\install.ps1 --draft --version v0.1.0-beta.4 --dry-run --flash-only`. Der Starter verlangt den exakten Entwurfs-Tag und verifiziert beide ZIPs gegen GitHubs SHA-256-Angaben. Ohne Zugriff oder bei fehlenden Dateien bricht er ab. Das veröffentlicht nichts, flasht im Trockenlauf kein Gerät und ersetzt nicht den USB-Test vor einer Freigabe.

**Manuell ohne Starter:** Lade unter [Releases](https://github.com/marcgriesshaber/CodexUsageDisplay/releases) `CodexMeter-Setup.zip` und `CodexMeter-Setup.zip.sha256` aus derselben stabilen Veröffentlichung, nicht „Source code (zip)“. Prüfe im Download-Ordner mit `shasum -a 256 -c CodexMeter-Setup.zip.sha256` oder vergleiche unter Windows `(Get-FileHash .\CodexMeter-Setup.zip -Algorithm SHA256).Hash` mit dem Hash aus der `.sha256`-Datei. Die Prüfsumme erkennt beschädigte Downloads, ersetzt aber keine unabhängige Vertrauensquelle. Entpacke erst bei Übereinstimmung in einen festen Ordner und fahre dort mit Schritt 2 fort. Das Setup-ZIP selbst enthält **keine Firmware**.

## 2. Software vorbereiten und Ablauf ansehen

Öffne im Projektordner ein Terminal als der Benutzer, der später Codex verwendet. Belasse den Projektordner anschließend an einem festen Ort. Für den Assistenten ist Node.js ab Version 20 nötig. Stecke das Display für den Trockenlauf noch nicht ein.

```sh
node --version
node scripts/setup.mjs --dry-run
```

Der Trockenlauf ist kein Flash und kein Nachweis einer Verbindung. Für den USB-Schritt brauchst du ein **vertrauenswürdiges Begleitfirmware-Paket** für das Waveshare ESP32-S3-Touch-AMOLED-2.16, das passende Hersteller-Recovery-Image, ein USB-Datenkabel und den SHA-256-Wert aus einer vertrauenswürdigen Quelle. Das geschützte Standalone-Provisionierungspaket ist ausdrücklich nicht für diesen Assistenten gedacht. Details: [USB-Paket und Wiederherstellung](INSTALLATION.md).

## 3. Assistenten starten

Für den USB-Schritt brauchst du Python 3.10+ mit `venv` und `ensurepip` (unter Debian/Ubuntu ggf. `python3-venv`) sowie Internetzugriff auf PyPI. Nach der ZIP-Prüfung bestätigst du das Überschreiben der Firmware und den Download jeweils separat. Beide Menüs stehen zunächst auf „Abbrechen“; Enter allein erteilt keine Zustimmung. Der Assistent installiert `esptool` in der festgelegten Version und seine Abhängigkeiten in einer temporären, isolierten Python-Umgebung und entfernt sie anschließend. Nichts global installieren oder eine Umgebung aktivieren. `--dry-run`, WLAN-Auswahl und `--skip-flash` installieren keine USB-Werkzeuge und greifen nicht auf USB zu.

Für Codex muss die offizielle CLI für den Dienstbenutzer verfügbar sein; unter Windows kann der Assistent die Laufzeit aus der installierten ChatGPT-Desktop-App vorbereiten. Für einen reinen Claude-Host ist kein Codex nötig: [Claude Code verbinden](CLAUDE-COMPANION.md). Das Board bleibt nach dem Flash nur bis zum bestätigten Neustart am Rechner.

```sh
node scripts/setup.mjs
```

Im normalen interaktiven Assistenten wählt **Enter** die WLAN-Suche ohne USB-Flash. Nur wenn du Firmware installieren willst, wähle „Firmware per USB installieren“ und bestätige den separaten Flash-Schritt. Schließe das Board erst zum Flashen an. Prüfe das Modell auf der Platine und wähle bewusst den richtigen USB-Port. Bei mehreren identischen Geräten: alle bis auf das gewünschte abziehen. Wenn der Port fehlt, wähle „Anschlüsse erneut suchen“ oder unter Windows „Display durch Umstecken finden“. Wähle einen neu erschienenen Port nur, wenn er tatsächlich zum Display gehört. Ein Balken zeigt den Fortschritt beim Schreiben; ziehe das Kabel erst nach der abschließenden Erfolgsmeldung ab. Ist das Gerät schon mit kompatibler Begleitfirmware eingerichtet, nicht erneut flashen. Beim Release-Starter vermeidet `--skip-flash` zusätzlich Download und Prüfung des USB-Pakets.

## 4. Anmeldung, Dienst und WLAN koppeln

Die Installation des Begleitdienstes mit LAN-Zugriff erfordert eine eigene Zustimmung. Auf einem Server ohne Browser wähle „Mit Gerätecode anmelden“ und bestätige die Anmeldung auf deinem Handy. Unter Linux installiert der Assistent eine systemd-Benutzereinheit (normalerweise ab Benutzeranmeldung; Start ohne Anmeldung erfordert bereits aktiviertes Lingering). Auf dem Mac startet der LaunchAgent bei der Benutzeranmeldung, unter Windows die geplante Aufgabe. Der eingerichtete Host fragt alle fünf Minuten ab. Er öffnet keine Router- oder Firewall-Regeln.

**Laptop zum Flashen, separater Server als Dienst:** Auf dem Laptop `node scripts/setup.mjs --flash-only`, auf dem Server `node scripts/setup.mjs --skip-flash`. Hat der Server kein WLAN, auf ihm zusätzlich `--skip-pairing` angeben und die [Kopplung vom WLAN-Laptop per SSH](PAIR-DISPLAY.md) durchführen. Danach darf der Laptop aus sein. Nach einem Abbruch ebenfalls `--skip-flash` nutzen, sofern das Display bereits erfolgreich geflasht wurde.

**Eingerichtetes WLAN-Display auswählen:** Nach dem Start des Begleitdienstes zeigt der Assistent die IP-Adressen der Geräte, die sich in den letzten zwei Minuten an **diesem Host** authentifiziert haben. Vergleiche die Adresse z. B. mit der Geräteliste deines Routers und wähle bewusst den passenden Eintrag, auch wenn nur ein Gerät angezeigt wird. Der Assistent wartet danach auf einen neuen authentifizierten Abruf genau von dieser Adresse. Eine IP-Adresse ist keine Seriennummer. Ist die Liste leer, Display einschalten oder aufwecken und „Erneut nach Displays suchen“ wählen.

**Neues Display koppeln:** Noch nicht gekoppelte Geräte, Geräte eines anderen Hosts und die Standalone-Firmware erscheinen nicht in der Liste. Die Begleitfirmware kündigt das Display nicht im Heimnetz an; es gibt keinen Netzwerkscan. Wähle „Neues Display sicher koppeln“, um die geschützte Einrichtung zu öffnen. Verbinde den WLAN-Rechner kurz mit dem passwortgeschützten `Codex-Meter-…`-Netz, dessen Namen und Schlüssel das gewünschte Display zeigt. Danach zurück ins Heimnetz wechseln. Der Assistent unterscheidet gespeicherte Einstellungen von einem tatsächlich authentifizierten Abruf. Exitcode `2` bedeutet **noch nicht bestätigt**; nicht erneut flashen.

Die Codex-Anmeldung gehört zum Benutzerkonto **auf dem Host**. Gib keine OpenAI-Zugangsdaten am Display, im WLAN-Portal oder im Chat ein. Richte nur den lokalen Netzwerkzugriff ein; Kontoanmeldung und Kopplung des Displays sind zwei verschiedene Schritte. Folge beim Einrichten den Anweisungen für die **Begleitfirmware**, nicht denen für die separate Standalone-Firmware. Die lokale Kopplung darf einen manuellen Schritt am Display bzw. Telefon erfordern. Host-ID und Pairing-Schlüssel sind kein OpenAI-Gerätecode. Behandle den Pairing-Schlüssel wie ein Passwort.

## 5. Prüfen, bevor du das USB-Kabel wegräumst

1. **Dienst:** Er läuft unter dem richtigen Benutzer. Ein laufender Prozess allein beweist noch keinen Kontozugriff.
2. **Konto:** Eine aktuelle Abfrage meldet ein verfügbares Kontingent. `0 %` ist gültig; „unbekannt“ ist nicht dasselbe.
3. **Display:** Das Gerät holt über WLAN eine authentifizierte Antwort. Prüfe auf dem physischen Display, dass die Daten aktuell sind. Teste anschließend mit Netzteil statt USB-Verbindung zum Computer.
4. **Alltag:** Lege den Host einmal schlafen und wecke ihn wieder. Alte Werte dürfen nicht als frisch erscheinen; nach dem Wiederverbinden sollen neue Daten ohne erneutes Pairing erscheinen. Prüfe den Autostart außerdem nach einem Neustart bzw. einer Benutzeranmeldung.

**Wenn etwas fehlt:** Läuft der Dienst, aber das Display wird nicht gefunden, prüfe Heimnetz, Gastnetz-Isolation und lokale Firewall. Ist nur die automatische Suche blockiert, verwende die LAN-Adresse des Hosts statt der automatischen Erkennung. Öffne keinen Port zum Internet. Wenn nur die Kontodaten fehlen, prüfe die Codex-Anmeldung unter demselben Benutzer, statt erneut zu flashen.
