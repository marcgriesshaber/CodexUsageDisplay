# Verifikationsbericht – Waveshare-Baseline

Aktueller Abgleich der Produktanforderungen: [AC01–AC12 und USB-Installer](AC-AUDIT.md). Die folgenden Abschnitte sind historische Prüfergebnisse; zur Bedienung des inzwischen implementierten Werksresets siehe [Display-Bedienung](DISPLAY-UI.md).

| Prüfung | Ergebnis |
|---|---|
| Sauberer Original-Build im ESP-IDF-5.5.5-Container | Exit 0. App-BIN 1.817.904 Byte; Bootloader 22.272 Byte. Keine Hardware angeschlossen. |
| SDL-Simulator, CMake 3.28.3, SDL 2.30.0 | Release-Build und vier reale Screenshots mit synthetischen Fixtures. Jeweils 480×480; visuell geprüft. Kein Layout geändert. |
| C-Policy-Tests | 7/7 bestanden. |
| BLE-Protokolltests | 18/18 bestanden (Python). |
| Dokumentation | `npm run test:docs`: 14 bilinguale Upstream-Dateien geprüft. |
| Legacy-Host (Node.js 22, Linux) | 90 bestanden, 0 fehlgeschlagen, 1 übersprungen. Der native Named-Pipe-Test läuft weiterhin unter Windows; der Test für die Ablehnung nicht unterstützter Plattformen läuft auch unter Linux. |

## Standalone-Entwicklungsstand (separat von der USB-Beta)

- Der kombinierte ESP32-S3-Build mit geschütztem WLAN, signiertem OTA und den Codex-Auswertungsmodulen wurde mit ESP-IDF 5.5.5 gelinkt. Das belegt weder Anmeldung noch Live-Abfrage. Ein anschließend aus genau diesem Build erzeugtes USB-Paket bestand Layout- und Prüfsummenprüfung. Der Installer verweigerte `--flash` beim geschützten Paket vor jedem Portzugriff. Das ist **kein** Installationspaket für ein unvorbereitetes Board; siehe [Provisionierung](PROVISIONING.md).
- `bash firmware/host_tests/ota/run.sh` im gepinnten SDK-Container: 23 Prüfmeldungen erfolgreich. Der Test führt den Gerätecode mit echter Signaturprüfung aus, ersetzt jedoch HTTP, Uhr, Tasks und Flash durch Testimplementierungen. Er prüft u. a. portionierte Antwortdaten, vorzeitiges Ende, Timeout, falsches Board, beschädigtes Image und die Auswahl des Boot-Slots. Automatische Suche darf nicht installieren. Neustart und physischer Rollback bleiben offen.
- Der UI-Referenzaufbau zeigt ein quadratisches Panel mit gerundeten Ecken. Der Kontingentring ist eine Grafik, nicht die Begrenzung der Touchfläche. Die folgenden Screenshots dokumentieren die **ursprüngliche** Oberfläche, nicht die Abnahme der neuen Bedienabläufe.

## Ansicht vor jedem UI-Umbau

| 5-Stunden-Ansicht | Details mit modellbezogenem Limit |
|---|---|
| ![5-Stunden-Übersicht mit Mockwert](baseline/five-hour-overview.png) | ![Details der 5-Stunden-Simulation](baseline/five-hour-details.png) |

| Veralteter Mock-Snapshot | Kein separates Modell-Limit |
|---|---|
| ![Cached-Übersicht](baseline/cached-overview.png) | ![Details ohne separates Limit](baseline/no-secondary-details.png) |

`LIVE`, die Beispieladresse sowie alle Prozentwerte in den Bildern sind Simulatorzustände, keine Kontoergebnisse. `no-secondary` bedeutet hier kein separates **Modell**-Limit und belegt noch nicht die Behandlung eines fehlenden zweiten Standardfensters. Die BLE-Hinweise sind Absicht im Original; die Zielarchitektur wird keinen Host verwenden.

## Abnahme

Für den späteren Gerätetest: [Prüfliste mit erwarteten Ergebnissen](OWNER-ACCEPTANCE.md).

- AC01: Original-Baseline baut; reproduzierbarer Build der eigenständigen Firmware nicht nachgewiesen.
- AC02: Simulatorbilder vorgelegt; reales Display und Touch ausstehend.
- AC03–AC10: Live-Daten, 24-Stunden-Betrieb, Refresh, Fehlerfälle, geschützte Persistenz, OTA, Nachtmodus und Einbrennschutz der Ziel-Firmware nicht abgenommen.
- AC11: Baseline- und Prüfunterlagen vorhanden; Release-Artefakte der Ziel-Firmware nicht vorhanden.
- AC12: Besitzerprüfung für Gerät und Konto ausstehend. Es wurde nicht geflasht, kein Konto authentifiziert und keine irreversible Einstellung verändert.

Die Prüfungen der Baseline sind keine Freigabe für reale Credentials oder einen Release.

## Einstellungsmenü der USB-Vorschau

Der SDL-Simulator rendert dieselbe LVGL-Oberfläche wie die Firmware. Bei 480×480
mit Maus-Eingaben geprüft: Menü öffnen, alle fünf Unterseiten aufrufen, zurück
und schließen, Helligkeit von 65 auf 55 und zurück auf 65 Prozent stellen sowie
Nachtmodus einschalten. ESP32-S3-Build mit ESP-IDF 5.5.5 und unverändertem Lockfile
bestanden. Das Speichern der Anzeigeeinstellungen in NVS und die tatsächliche
Panel-Helligkeit benötigen einen Geräte- und Neustarttest. Der lokale Host-Setup-
Einstieg erscheint nur in dafür konfigurierten Firmware-Builds. Selbstständiges
WLAN, Gerätecode-Login, OTA und Werksreset sind in dieser Vorschau nicht verfügbar.
