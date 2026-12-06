# Installer: Entscheidungen und Prüfnachweis

Vergleich mit `2d555028ec6f121206ee20c4b0cd2c7d9a17253b` (PR #23). Frischer Host, Anbieter schon eingerichtet, genau ein bestätigbarer USB-Anschluss, kein Wiederholungsversuch. Gezählt sind **Auswahlmenüs** (auch eine Bestätigung per Enter). Das Antippen am Display und die Eingabe von WLAN-Daten bleiben nötig und sind keine Terminalmenüs. „Vorher“ verwendet für den Dienst den alten README-Befehl mit `--skip-flash`, für USB den regulären Starter ohne Optionen.

| Standardweg | Windows vorher → nachher | macOS/Linux vorher → nachher |
| --- | ---: | ---: |
| Nur Dienst | 2 → **2** | 4 → **2** |
| Neues Display, neuer Dienst auf demselben Rechner | 4 → **4** | 9 → **5** |

Die Flash-Bestätigung schließt den temporären Download des USB-Werkzeugs ein. Bei der Vorbereitung und beim Schreiben erscheint jeweils eine Fortschrittsanzeige. Bei einem bereits laufenden verwalteten Dienst entfällt im Geräteweg die LAN-Zustimmung. Wenn die Windows-Codex-Laufzeit noch vorbereitet werden muss, fragt der Installer separat danach.

## Gekürzte Mitschnitte

Aus den ausgeführten Baseline- und neuen Pfaden mit synthetischen Releases, Anbieter- und Geräteantworten; die Menüs für Werkzeug und Anschluss sind zusätzlich aus den Konsolen-USB-Tests mit simulierten Anschlüssen. Dies sind keine Mitschnitte eines physischen Flashs oder einer echten Anmeldung.

**Nur Dienst, vorher:** Unter macOS/Linux erschienen `Select channel (Stable / Preview)` und `Select a number [Enter = latest installable]` zuerst. Danach auf allen Systemen:

```text
Begleitdienst installieren und lokalen Zugriff auf allen IPv4-Schnittstellen erlauben (TCP 8787)?
Welches Display möchtest du verbinden oder überprüfen?
```

**Nur Dienst, nachher:**

```text
What would you like to set up? → Install the companion service only
Install the service under this user and listen on all IPv4 interfaces (TCP 8787)?
```

**Neues Display, vorher unter macOS/Linux** (unter Windows entfielen Kanal, Version, USB/WLAN-Auswahl, Startprüfung und Kopplungsmenü):

```text
Select channel (Stable / Preview)
Select a number [Enter = latest installable]
Wie möchtest du das Display einrichten? → Firmware per USB installieren
Nur für ein ungeschütztes Board mit passendem Wiederherstellungsimage fortfahren.
USB-Werkzeug herunterladen und temporär installieren
USB-Anschluss für das Display auswählen
Ist das Display nach dem Flashen gestartet?
Begleitdienst installieren und lokalen Zugriff auf allen IPv4-Schnittstellen erlauben (TCP 8787)?
Welches Display möchtest du verbinden oder überprüfen?
```

**Neues Display, nachher:**

```text
What would you like to set up? → Set up a new display
Install the service under this user and listen on all IPv4 interfaces (TCP 8787)?
New display setup clears saved Wi-Fi, pairing, and display settings. → Overwrite the firmware
Select the display's USB port
Did the display start after flashing? [macOS/Linux]
```

## Grenzen und Wiederholung

- `python test/release-launchers-test.py -v`: die beiden README-Launcher per Loopback, mit echten SHA-256-Pins und einem Companion-Fixture-Paket mit Wegwerf-Signatur. Abbruch am Start und vor LAN, validiertes USB-Paket vor der Schreibfreigabe, fehlende/mehrere Ports, Aktualisieren und erneute Auswahl. Native Windows-Konsole mit echten Tastenereignissen; POSIX mit PTY. Solange LAN nicht genehmigt ist, entsteht kein Installationsverzeichnis. Nach LAN-Zustimmung kann eine Sperrdatei bleiben; Abbruch an der USB-Schreibfreigabe hinterlässt weder einen Dienst noch einen aktiven Slot.
- `python test/release-install-test.py` prüft Standard, Advanced, exakte Tags, getrennte Modi sowie einen ohne Gerät erzeugten Firmware-ZIP. `python test/companion-update-test.py` prüft Ablehnung und Manager-Fehler, Wiederanlauf und wiederholte Installation. Der isolierte Node-Dienst antwortet wirklich über Loopback; Dienstregistrierung und Anbieter sind Test-Fixtures. `npm test` prüft u. a. den Geräteweg und die Wiederverwendung des bestehenden Dienstes.
- Öffentliche Neuinstallation bleibt gesperrt, solange kein kompatibler Release die signierten Companion-Dateien enthält. Weder Hardware, reale Anbieter-Konten noch produktive Dienste wurden benutzt.

Als UX-Referenzen gelesen (keine fremden Installer ausgeführt): [OpenClaw – Installer internals](https://docs.openclaw.ai/install/installer) und [Hermes Agent – Installation](https://hermes-agent.nousresearch.com/docs/getting-started/installation). Übernommen wurden der kurze Einstieg, das stabile Standardrelease, explizite Optionen sowie Fortschritt und konkrete nächste Schritte bei Fehlern.
