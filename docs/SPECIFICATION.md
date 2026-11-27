# CodexDeskDisplay – technische Projektspezifikation
Version 1.0 | 27. November 2026 | Status: Entwicklungsauftrag, keine fertige Firmware

## 1. Ziel und verbindliche Anforderungen
Eigenständiges Schreibtischgerät auf dem bereits bestellten Waveshare ESP32-S3-Touch-AMOLED-2.16 (480 × 480). Es zeigt das tatsächliche Codex-Abonnement-Kontingent des Benutzers, nicht API-Kosten oder geschätzte Tokenzahlen. Nach Einrichtung benötigt es ausschließlich USB-C-Strom und 2,4-GHz-WLAN mit Internet. Kein PC, Heimserver, Cloud-Relay oder zusätzlicher Dienst im Betrieb. Einrichtung und Erstinstallation dürfen einen PC oder ein Smartphone erfordern.

MUSS: direkte Codex-Abfrage, dynamische Zeitfenster (typischerweise 5 Stunden und 7 Tage), verbleibender Prozentsatz, Reset-Zeit, letzte erfolgreiche Aktualisierung, Fehlerstatus, automatische Wiederverbindung, persistente Konfiguration, eigener OAuth-Anmeldezustand, Token-Erneuerung, sichere Speicherung, USB-Installation und dokumentierte Wiederherstellung. Bestehende Oberfläche bevorzugt unverändert übernehmen; tatsächliche Simulatoransicht vor UI-Umbau vorlegen.

SOLL: lokale Web-Konfiguration mit physischer Freigabe, manuelles Aktualisieren, Helligkeit/Nachtmodus, AMOLED-Einbrennschutz, OTA mit Rollback als Teil des ersten stabilen Releases. Gerätecode-Anmeldung ist bevorzugt; sicherer separater Token-Import ist zulässiger MVP-Fallback. Claude ist eine optionale spätere Erweiterung; keine Voraussetzung für Codex-Abnahme. Kein Usage-Verlauf, Mehrbenutzerbetrieb oder Home Assistant in Version 1.

## 2. Quellen und technische Vorprüfung (Gate 0)
- Basis: https://github.com/waveshareteam/codex-meter – Hardwaretreiber, UI und Simulator prüfen.
- Referenz: https://github.com/hudsonbrendon/ai-usage-monitor – direkte Usage-Abfrage, Refresh und Provisioning prüfen.
- Offizieller Codex-Quellcode: https://github.com/openai/codex – Authentifizierung, Datenvertrag und CLI-Optionen prüfen.
- Hardware: https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-2.16
- SDK: https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/
- Codex-Authentifizierung: https://developers.openai.com/codex/auth/

Die Links stammen aus der bisherigen Planung; die aktuellen Repository-Inhalte wurden bei Erstellung dieses Dokuments nicht erneut live geprüft. Agenten müssen vor Implementierung die Erreichbarkeit, tatsächlichen Funktionen, Lizenztexte, Commit-SHAs, Hardwarevariante, Build-Befehle, SDK/BSP/LVGL-Versionen und API-Verträge belegen. ESP-IDF 5.5.x und LVGL sind Arbeitshypothesen; upstream-kompatible Versionen pinnen. Keine erfundenen API-Felder oder Build-Erfolge. Wenn eine Quelle fehlt, Ersatz begründen und Gate 0 nicht als bestanden markieren. Keine Schutzmechanismen oder Dienstbeschränkungen umgehen; bei nicht unterstützter direkter Abfrage Projektblocker dokumentieren.

## 3. Repository und Arbeitsweise
Privates GitHub-Repository CodexDeskDisplay; öffentlich ist nicht erforderlich. GitHub Actions und Agenten funktionieren mit passendem Zugriff. Repository über GitHub erstellen, private Sichtbarkeit wählen, keine unnötigen Initialdateien, sofern ein vorhandener Git-Verlauf importiert wird. Basisprojekt klonen, Original-Remote als upstream erhalten, eigenen origin einrichten. Referenzprojekt separat außerhalb des Repositories klonen; keine verschachtelten Git-Repositories einchecken. Vor Übernahme Lizenzkompatibilität prüfen und Lizenz-/Copyright-Hinweise erhalten. Keine pauschale Neulizenzierung fremden Codes. Bei späterer Veröffentlichung erneut Lizenz- und Markenprüfung durchführen.

Beispiel in PowerShell (URLs/Branch an tatsächlich ermittelte Werte anpassen):
```
mkdir C:\Development\CodexDeskDisplay
cd C:\Development\CodexDeskDisplay
git clone https://github.com/waveshareteam/codex-meter.git firmware-base
git clone https://github.com/hudsonbrendon/ai-usage-monitor.git reference-usage
cd firmware-base
git remote rename origin upstream
git remote add origin https://github.com/<OWNER>/CodexDeskDisplay.git
git push -u origin HEAD
```
Nach Review Feature-Branches und Pull Requests verwenden; main schützen, CI verpflichtend. Agenten mit minimalen Repository-Rechten ausstatten. Keine persönlichen Zugangsdaten, auth.json, WLAN-Passwörter, Dumps, private Schlüssel oder produktive HTTP-Antworten in Git, CI, Agentenprompts oder Logs. .gitignore und Secret-Scanning (soweit verfügbar) konfigurieren.

Zielstruktur (bestehende Upstream-Struktur möglichst erhalten):
```
AGENTS.md                  # verbindliche Agentenregeln
README.md                  # Installation und Betrieb
LICENSE / THIRD_PARTY_NOTICES.md
firmware/                  # ESP-IDF, bestehender BSP und UI
simulator/                 # bestehende SDL-Vorschau, falls vorhanden
tests/                     # Fixtures, Unit- und Integrationstests
scripts/                   # Build, Flash, Release
docs/                     # SPECIFICATION.md, ARCHITECTURE.md,
                           # SECURITY.md, INSTALLATION.md, TEST_REPORT.md
.github/workflows/         # CI-Build und Tests
```

## 4. Architektur und Schnittstellen
OpenAI → HTTPS über WLAN → ESP32 Usage Provider → Usage Service → LVGL UI. Alle Netzwerk- und Authentifizierungsprozesse laufen auf dem Gerät. Kein eingehender Internetzugriff. FreeRTOS-Task für Netzwerk, UI-Updates über Queue/Thread-sicheren LVGL-Mechanismus; keine blockierenden HTTPS-Aufrufe im UI-Thread. Hardwaretreiber und Power-Management unverändert übernehmen, sofern möglich.

Module: NetworkManager (WLAN, Reconnect, SNTP), HttpClient (TLS, Timeouts), CredentialStore (verschlüsselte NVS), AuthManager (Login/Refresh), CodexProvider (HTTP und JSON), UsageService (Polling, Snapshot, Backoff), DisplayController (UI), Provisioning (lokaler Setup-Modus), UpdateManager (OTA, Rollback). Provider-Interface für späteres Claude; keine unnötige generische Plattform bauen.

Datenmodell: UsageSnapshot enthält provider, planType optional, windows[], fetchedAtUtc, status, lastErrorCategory. UsageWindow enthält label/identifier, usedPercent optional, durationSeconds optional, resetAtUtc optional. Werte auf gültige Bereiche prüfen; fehlende Werte als N/A darstellen, niemals als 0 %. remaining = 100 - usedPercent. Reset-Countdown aus synchronisierter Uhr berechnen, nicht aus Anzahl Polls. Bei abgelaufenem Fenster bis zur neuen Antwort keine erfundenen Werte zeigen. Lokale Zeitzone nur zur Darstellung.

## 5. Codex-Daten und Authentifizierung
Ausgangspunkt für die Verifikation: GET https://chatgpt.com/backend-api/wham/usage mit Bearer Access Token und ggf. ChatGPT-Account-Id. Es handelt sich um eine interne, nicht als stabil zugesicherte Schnittstelle. Vertrag aus aktuellen Referenzen und autorisierten eigenen Tests ableiten, inklusive etwaiger weiterer Usage-Fenster. Kein API-Key der Entwicklerplattform als Ersatz für das Abonnement verwenden.

Beispiel-Felder, ausdrücklich nicht als garantierter Vertrag: rate_limit.primary_window.used_percent, limit_window_seconds, reset_at; secondary_window analog. Synthetische JSON-Fixtures für vollständige, fehlende, unbekannte und ungültige Felder. Parser toleriert unbekannte Felder und begrenzt Antwortgröße.

Bevorzugter Login: Display initiiert separaten Gerätecode-Flow, zeigt offizielle URL und kurzlebigen Code. Benutzer öffnet URL am Smartphone/PC und bestätigt selbst. Firmware pollt gemäß Servervorgaben, behandelt pending, expiration, denial und erhält eigene Tokens. Prüfen, ob dieser Flow für die geplante Drittanbieter-Firmware zulässig und technisch nutzbar ist; CLI-Unterstützung allein garantiert das nicht. Keine Passworteingabe in eigene Firmware, kein fremder OAuth-Client ohne zulässige Nutzung.

MVP-Fallback: separate autorisierte Codex-CLI-Anmeldung in isoliertem CODEX_HOME, sofern aktuelle CLI dies unterstützt. Beispiel: $env:CODEX_HOME = "$HOME\.codex-display"; codex login --device-auth. Dateispeicherung explizit anhand aktueller CLI-Dokumentation konfigurieren und prüfen. Import nur lokal über geschützten Setup-Kanal (z. B. USB), nicht über unverschlüsseltes LAN-HTTP. Keine gemeinsam genutzten Refresh-Tokens zwischen CLI und Display; isolierte CLI nach Import nicht weiter für Refresh verwenden. Temporäre Dateien sicher entfernen. Benutzer führt Anmeldung selbst durch; Agenten bekommen keine echten Tokens.

Refresh: genau ein Refresh gleichzeitig, aktualisierte Token-Paare konsistent und dauerhaft speichern, Stromausfall zwischen Refresh und Speicherung berücksichtigen; bei invalid_grant erneute Anmeldung verlangen. 401 höchstens einmal nach Refresh erneut versuchen, 403 nicht umgehen, 429 Retry-After respektieren, Netzwerkfehler mit exponentiellem Backoff und Jitter. 5 Minuten Standardintervall, konfigurierbar 5–15 Minuten. Keine aggressive Polling-Schleife. Bei Fehler letzte gültige Daten mit Alters-/Offline-Hinweis behalten.

## 6. Benutzeroberfläche und Einrichtung
Bestehendes CodexMeter-Design als erste Referenz. Agent erstellt tatsächliche 480×480-Simulator-Screenshots mit Mock-Daten (keine KI-Bilder als Nachweis). Hauptansicht: Codex, verfügbare Prozentwerte, Reset-Countdown je Fenster, WLAN-Status, letzte erfolgreiche Aktualisierung. Grün >40 %, gelb 21–40 %, rot <=20 % als konfigurierbare Designvorgabe; Text zusätzlich zur Farbe. Anzeige muss klar zwischen verbraucht und verfügbar unterscheiden. Touch: Aktualisieren, Einstellungen, Verbindung, Helligkeit, Abmelden, Geräteinfo. Fehlende Zeitfenster ausblenden bzw. N/A. Keine fiktiven Live-Werte. Nachtmodus und periodische Dimmung/Pixelverschiebung gegen Einbrennen, soweit Treiber dies ermöglichen.

Erststart: passwortgeschützter, zeitlich begrenzter Setup-Hotspot mit zufälligem Gerätepasswort; physisch aktivieren. WLAN auswählen, verbinden, Uhr synchronisieren; anschließend Konto anmelden. Setup beenden und AP abschalten. Einstellungen lokal per Touch oder zeitlich freigegebener Weboberfläche ändern. Keine dauerhafte ungeschützte Web-Administration. mDNS codex-display.local optional, IP am Display anzeigen. Sensible Änderungen und Updates nur authentifiziert und geschützt; kein Token-Export. Factory Reset mit physischer Bestätigung löscht Credentials und WLAN-Daten.

## 7. Sicherheit und Datenschutz
TLS-Zertifikats- und Hostnameprüfung verpflichtend; vertrauenswürdige Zeit vor HTTPS sicherstellen. Keine insecure-Flags. Zugangsdaten verschlüsselt in NVS speichern, Schutz der Schlüssel und Flash-Verschlüsselung nach ESP-IDF-Konzept dokumentieren. Irreversible eFuse-/Secure-Boot-Schritte erst nach Hardwaretest, Recovery-Plan und ausdrücklicher Freigabe des Besitzers. Keine echten Credentials im Simulator oder in CI. Logs redigieren; nur Statuscodes und Fehlerkategorien. Keine Telemetrie an Drittanbieter. Keine Router-Portfreigaben. Setup gegen CSRF, unautorisierte Zugriffe und Replay angemessen absichern; bei fehlendem sicheren Webkanal sensible Einrichtung ausschließlich lokal per USB/Touch. Abmelden löscht lokale Tokens; serverseitigen Widerruf nur falls unterstützt, sonst Benutzer auf Account-Sicherheitsoptionen verweisen.

## 8. Build, Erstinstallation und Updates
Windows: Git, VS Code und offizielle ESP-IDF-Erweiterung installieren. Exakte SDK-Version aus Basisprojekt übernehmen und pinnen. Originalfirmware zuerst bauen, Original-/Recovery-Image und Flash-Anleitung sichern, Display per USB-C-Datenkabel verbinden. COM-Port im Geräte-Manager ermitteln. Im ESP-IDF-Terminal im tatsächlichen Projektordner beispielhaft:
```
idf.py set-target esp32s3
idf.py build
idf.py -p COM5 flash monitor
```
COM5 ersetzen; Upstream-Build-Skripte und Partitionslayout beachten. Monitor mit Ctrl+] verlassen. Erst Display/Touch/Netzwerk testen, dann eigene Firmware flashen. Kein erase-flash ohne bewusste Bestätigung; löscht ggf. Einstellungen. Boot-/Reset-Prozedur anhand exakter Board-Dokumentation verifizieren, nicht raten. Nach Installation PC trennen und über 5-V-USB-Netzteil betreiben.

OTA: zwei geeignete App-Partitionen und otadata, ausreichend Flash prüfen. Authentifizierter Upload oder signierte Release-Datei über HTTPS; Image-Kompatibilität, Signatur/Integrität und Version prüfen, keine willkürlichen Images akzeptieren. In inaktive Partition schreiben, Neustart, Selbsttest, erst dann als gültig markieren; bei Fehlstart Rollback. Unterbrochener Upload darf aktive Firmware nicht beschädigen. Konfigurationsmigration versionieren und rückwärtskompatibel halten. USB-Recovery muss erhalten bleiben. Release enthält App-BIN für OTA, vollständiges USB-Flash-Paket mit Offsets/Manifest, SHA-256, Versionshinweise und Anleitung. Keine Secrets im Build.

## 9. Agenten-Aufträge und Reihenfolge
P0 – Lead/Analyst: Quellen, Lizenz, Hardware, SDK und Auth-Vertrag prüfen; ADRs und tatsächliche Build-Schritte dokumentieren. Abbruch bei inkompatibler Lizenz oder blockierter direkter Auth/Usage. Ergebnis: verifizierter PLAN.md und Upstream-SHAs.

P1 – Firmware Engineer: Original-Build, Simulator und Hardware-Baseline; Mock-Provider, Datenmodell, UI-Screenshot. Ergebnis: reproduzierbarer Build, keine UI-Neuentwicklung. Hardwaretests durch Besitzer ausführen lassen und Ergebnisse dokumentieren.

P2 – Network/Auth Engineer: WLAN, SNTP, TLS, autorisierte direkte Codex-Abfrage, getrennte Anmeldung, Refresh und geschützte Speicherung. Erst technische Machbarkeit demonstrieren, bevor OTA oder UI-Ausbau. Ergebnis: echte Daten auf Gerät ohne Host; Testbericht ohne Geheimnisse.

P3 – UI/Integration Engineer: Mock durch Live-Provider ersetzen, Status/Countdown, Setup und Touch, Helligkeit/Nachtmodus. Ergebnis: Simulatorbilder und getesteter Firmware-Build.

P4 – Release Engineer: USB-Skripte, OTA/Partitionsschema und Rollback, CI, Release-Artefakte, Installations- und Recovery-Anleitung. Ergebnis: reproduzierbare Release-Pipeline.

P5 – Test Engineer und unabhängiger Reviewer: Unit-/Integrations-/Hardwaretests, Sicherheit, Lizenz, Fehlerbehandlung. Review muss Blocker und nicht durchgeführte Tests offen ausweisen. Lead integriert erst nach bestandenem Gate; keine parallelen Änderungen an denselben Auth-/UI-Schnittstellen ohne Abstimmung.

## 10. Abnahmekriterien (Definition of Done)
AC01: Firmware baut reproduzierbar aus sauberem Checkout mit gepinnten Abhängigkeiten; CI grün.
AC02: 480×480 UI startet, Touch funktioniert; tatsächliche Screenshots bereitgestellt.
AC03: Anzeige entspricht autorisierter Codex-Referenz desselben Kontos zum selben Zeitpunkt (Rundung dokumentieren); fehlende Fenster korrekt.
AC04: Gerät läuft mindestens 24 Stunden ausschließlich an Netzteil und WLAN, PC ausgeschaltet; kein Relay oder Heimserver erforderlich.
AC05: Eigenständiger Refresh nach Ablauf bzw. kontrolliertem Refresh-Test; ungültiger Refresh fordert Re-Login, keine Endlosschleife.
AC06: WLAN-Ausfall, DNS-/TLS-Fehler, HTTP 401/403/429/5xx, ungültiges JSON und fehlende Zeitfenster getestet; letzte Daten als veraltet markiert.
AC07: Stromausfall/Neustart erhält Konfiguration und gültige Credentials; Factory Reset entfernt sie.
AC08: Keine Secrets in Git, Logs, CI-Artefakten oder Webantworten; TLS-Prüfung aktiv; Setup-Zugriff geschützt.
AC09: OTA erfolgreich, beschädigtes/falsches Image abgewiesen, unterbrochener Upload und Rollback getestet; USB-Recovery dokumentiert.
AC10: Nachtmodus, manuelle Aktualisierung und Einbrennschutz getestet; Netzwerkoperationen blockieren UI nicht.
AC11: README, Architektur, Security, Flash-Anleitung, Lizenzhinweise, Release-Artefakte, Testbericht vollständig.
AC12: Alle Hardwaretests mit realem Gerät und echte Authentifizierung durch Besitzer bestätigt. Simulator/Mock allein genügt nicht.

## 11. Übergabe an Agenten und Besitzer
AGENTS.md soll die Muss-Anforderungen, Architekturgrenzen, Geheimnisregeln, Build-/Test-Befehle und Definition of Done referenzieren. Diese Spezifikation unter docs/SPECIFICATION.md ablegen. Lead erstellt Issues mit Abhängigkeiten und Akzeptanzkriterien je Phase. Jede PR enthält Zusammenfassung, Tests, Risiken und offene Punkte; keine Behauptung über nicht ausgeführte Tests. Keine Veröffentlichung, kein eFuse-Brennen, kein Löschen produktiver Daten oder tatsächlicher Kontozugriff ohne Freigabe.

Besitzer: GitHub-Repo anlegen und Agenten autorisieren; Windows-Toolchain installieren; Display per Datenkabel anschließen; Baseline flashen; reale Hardwaretests durchführen; OpenAI-Anmeldung selbst bestätigen; endgültige UI anhand Simulator/Hardware freigeben. Anschließend USB-Netzteil anschließen und PC ausschalten.

Startauftrag für Lead-Agent: „Lies docs/SPECIFICATION.md vollständig. Prüfe zunächst Gate 0 und die aktuellen Upstream-Quellen. Erstelle eine Ist-Analyse, gepinnte Versionen, ADRs und einen nach Abhängigkeiten sortierten Issue-Backlog. Implementiere danach P1 und P2 als erste Meilensteine. Beweise direkte Codex-Abfrage ohne externen Host, bevor du das UI erweiterst. Halte dich an Sicherheits- und Lizenzregeln. Dokumentiere Build- und Testergebnisse ehrlich; fehlende Hardware oder Authentifizierung sind Blocker, keine bestandenen Tests.“

## 12. Risiken und offene Entscheidungen
Die kombinierte Firmware existiert noch nicht als getestetes Produkt. Wichtigster Blocker: direkte OAuth-/Usage-Nutzung auf ESP32 und langfristige Zulässigkeit/Stabilität der internen Schnittstelle. Zweitens: tatsächliche Kompatibilität der Basisprojekte, Speicherbedarf und SDK-Version. Drittens: sichere Speicherung und OTA-Partitionslayout. Wenn direkte Abfrage technisch oder aufgrund von Anbieterbedingungen nicht möglich ist, Besitzer informieren; nicht stillschweigend einen Server einführen. Design ist erst nach Simulator-/Hardware-Freigabe verbindlich. Kosten: bestelltes Display plus ggf. USB-Datenkabel, 5-V-Netzteil und Standfuß; keine zusätzlichen laufenden Dienste vorgesehen. Keine belastbare Aufwandsschätzung vor Gate 0 und Auth-Prototyp.
