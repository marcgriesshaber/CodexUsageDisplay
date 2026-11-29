# Codex-Restkontingent: Optionen für Display und Handy

**Stand: 29. November 2026. Kein belegter, offiziell unterstützter Direktzugriff für den ESP32.** Die dokumentierte Codex-Quota-Schnittstelle ist lokal.[2]
Die hostfreien Mikrocontroller-Beispiele verwenden interne ChatGPT-Schnittstellen und Codex-Zugangsdaten; sie lösen [Gate 0](GATE-0.md) nicht.[25][43]

Gemeint sind **verbleibendes Abo-Kontingent je Fenster und Reset-Zeit**, nicht API-Kosten, lokale Tokenzählung, Extra-Credits oder Requests/Tokens pro Minute.[20][30]
OpenAI kündigt für Plus, Pro und Business ab Dezember 2026 ein gemeinsames ChatGPT-/Codex-Kontingent an, bei einigen Konten früher.[10]
Maßgeblich ist, welches Kontingent das jeweilige Konto unter **ChatGPT → Einstellungen → Nutzung** sieht; Fenster nicht pauschal als 5 h und 7 Tage beschriften.[10][30]

## Was tatsächlich verfügbar ist

| Paket | Was läuft wo? | Eignung |
| --- | --- | --- |
| **Waveshare CodexMeter / vorhandene Windows-Integration** | Windows 10/11: angemeldete ChatGPT-Desktop-App für die Einrichtung, Node.js ≥20 und der laufende Projekt-Daemon mit eigenem lokalem Codex-App-Server als Kindprozess. `prepare-windows.ps1` kopiert den signaturgeprüften Codex-Runtime aus der installierten App; `start-host.ps1` startet den Daemon. Native Windows-Python ≥3.11 + Bleak nur für BLE; WLAN braucht das nicht. Der Daemon liest `account/rateLimits/read` und liefert dem ESP32 nur Snapshots per lokalem WLAN oder BLE.[1][2][57] | Passende Display-Baseline, aber für **Live** muss der PC wach und der Daemon aktiv sein. BLE ersetzt die LAN-Verbindung, nicht den PC. Optionaler Autostart nach Windows-Anmeldung: [`scripts/install-autostart.ps1`](../scripts/install-autostart.ps1). |
| **CodexBar** | Release `v0.85.0`: macOS-Menüleisten-App (macOS ≥14), Linux-Desktop und CLI-Pakete für macOS/Linux; keine ESP32- oder Windows-Binaries in diesem Release. Codex-Provider: lokales Codex-RPC, direkter OAuth/PAT-Pfad mit vorhandener Anmeldung und optional Web-Dashboard. Token-/Kostenhistorie ist separat.[3][53][54] | Fertig für Mac/Linux, kein Firmware-Paket. Als dokumentierte Schnittstelle ist das lokale Codex-RPC interessant; die direkten Pfade zu internem `/wham/usage` sind kein öffentliches Quota-API, auch nicht mit PAT.[2][54][55] |
| **`hudsonbrendon/ai-usage-monitor`** | Release `v1.1.0` liefert `ai-usage-monitor-ideaspark-v1.1.0.bin`: **ideaspark ESP8266** mit SSD1306-OLED, nicht ESP32-S3/Waveshare. Nach Einrichtung läuft die Abfrage auf dem Gerät; der Provider nutzt den internen Codex-Usage-Pfad und importierte CLI-Zugangsdaten, bei Refresh mit der CLI-Client-Identität.[5][6][25] | Belegt den Mikrocontroller-Ansatz als veröffentlichten Quellcode, nicht einen unterstützten Login oder einen Live-Nachweis. Kein Flash-Image für unser Board; Auth-Implementierung nicht übernehmen.[25][26] |
| **TokenJar / QuotaPuter** | **TokenJar** ist für ESP32-S3 SuperMini mit externem Display; liest das Abo direkt mit Codex-OAuth, aber schaltet im geprüften Provider die TLS-Zertifikatsprüfung aus. **QuotaPuter** ist für M5Stack Cardputer (ESP32-S3); der Abo-Modus verlangt einen selbst gehosteten Relay und nennt den internen Abruf ausdrücklich „best-effort“.[41][43][56] | TokenJar ist der nähere hostfreie Hardwarevergleich, aber keine sichere Vorlage und kein Waveshare-Image. QuotaPuter ist trotz ESP32-S3 nicht hostfrei.[41][43][56] |
| **Handy: offizielles Dashboard / Widgets** | Ohne PC oder Relay: im Handy-Browser das offizielle [Codex Usage Dashboard](https://chatgpt.com/codex/settings/usage) oder **ChatGPT → Einstellungen → Nutzung** öffnen.[10][30] **Statusline** (`v0.1.40`) bietet iOS-/Android-Widgets mit lokalem Snapshot-Cache, braucht für frische Werte aber Desktop-Companion **und** Relay.[34][58] **`yoyocircle/codex-usage-widget`** für iOS/Scriptable nutzt nach Einrichtung am PC keinen laufenden Host, verwendet aber importierte CLI-Refresh-Zugangsdaten und interne Endpunkte; iOS garantiert keinen festen Widget-Takt.[11] | Empfehlung fürs Handy: offizieller Browser-Aufruf, ggf. als Lesezeichen. Falls ein manueller Snapshot gewünscht ist, nur Werte, Fenster/Reset und Abrufzeit übernehmen; als Momentaufnahme kennzeichnen, nicht als Live-Quelle. Kein Credential-Import für ein Widget. |

## Offiziell dokumentiert – und wo es endet

- **Codex-App-Server:** `account/rateLimits/read` setzt einen laufenden Codex-Prozess voraus und liefert in lokalem JSON-RPC die Nutzungsfenster mit `usedPercent` und `resetsAt`; für bekannte Werte gilt `Rest % = 100 − usedPercent`.[2]
  OpenAI dokumentiert für Codex Browser-Anmeldung und `codex login --device-auth` (Beta), nicht die Wiederverwendung des CLI-Refresh-Tokens durch eigenständige Firmware.[17]
  Der interne HTTP-Pfad im Upstream-Quellcode ist kein Drittanbieter-Vertrag.[22]
- **Sign in with ChatGPT / Token Sharing:** OpenAI dokumentiert eigene OAuth-Registrierung, Browser-Einwilligung mit Loopback/PKCE und erneuerbare Tokens.[12][13]
  `chatgpt.tokens.use.direct` berechtigt zu unterstützter Inferenz über `POST /v1/responses`, direkt oder über einen entsprechend konfigurierten Codex-App-Server.[14][15]
  Für Nutzungsdaten verweist die Doku auf **Einstellungen → Nutzung**; weder ein direkter Lese-Endpunkt für Restquote/Reset noch ein passender Scope ist dort dokumentiert.[12][13][14]
  Ein Inferenz-`429` kann auch ein App-Limit sein und verrät keinen Reset-Zeitpunkt; daher keine Inferenz als Quota-Probe senden.[16]
  Der experimentelle App-Server-Modus für extern verwaltete ChatGPT-Tokens ist keine dokumentierte Freigabe für SIWC-Quota-Reads.[2][15]
- **Andere offizielle APIs:** Plattform-`/organization/usage` und Kosten-API melden API-Verbrauch; Plattform-Rate-Limits beschreiben API-Durchsatz.[20][21]
  Workspace Analytics liefert aggregierte Aktivität.[19]
  Codex-PATs für Business/Enterprise sind für vertrauenswürdige CLI-/App-Server-Workflows dokumentiert, nicht als Zugang zu einem öffentlichen direkten Quota-Endpunkt für Firmware.[18]
  Dass CodexBar einen PAT für einen internen Abruf verwendet, ändert diese Grenze nicht.[55]

**Praktische Route:** Für ein eigenständiges Waveshare-Gerät bleibt der [Offline-Provider](CODEX-PROVIDER.md) ohne Live-Transport. OpenAI gezielt um einen dokumentierten, lesenden Quota-Endpunkt mit Fenster-/Reset-Semantik, passendem Scope und unterstützter Geräteanmeldung samt Refresh und Widerruf bitten. Erst nach Bestätigung und Besitzerfreigabe auf dem exakten Board gegen die offizielle Anzeige desselben Kontos prüfen. Bis dahin ist das Browser-Dashboard die kleinste Lösung ohne laufenden PC oder Relay; die Windows-Baseline bleibt eine bewusst PC-gebundene Alternative. Keine Anmeldung, echten Zugangsdaten, Produktiv-Endpunkt-Probes oder Hardwaretests für diesen Vergleich.

## Sources

[1] https://github.com/waveshareteam/codex-meter/blob/main/README.md
[2] https://learn.chatgpt.com/docs/app-server
[3] https://github.com/steipete/CodexBar
[5] https://github.com/hudsonbrendon/ai-usage-monitor
[6] https://github.com/hudsonbrendon/ai-usage-monitor/releases/tag/v1.1.0
[10] https://help.openai.com/en/articles/20001625-understanding-chatgpt-and-codex-usage-limits
[11] https://github.com/yoyocircle/codex-usage-widget
[12] https://developers.openai.com/siwc/token-sharing-open-source/sign-in
[13] https://developers.openai.com/siwc/token-sharing-open-source/profiles-and-sessions
[14] https://developers.openai.com/siwc/token-sharing-open-source/models-and-inference
[15] https://developers.openai.com/siwc/token-sharing-open-source/codex-app-server
[16] https://developers.openai.com/siwc/token-sharing-open-source/errors-and-recovery
[17] https://learn.chatgpt.com/docs/auth
[18] https://learn.chatgpt.com/docs/enterprise/access-tokens
[19] https://learn.chatgpt.com/docs/enterprise/analytics-api
[20] https://developers.openai.com/api/docs/guides/rate-limits
[21] https://developers.openai.com/api/reference/cli/resources/admin/subresources/organization/subresources/usage
[22] https://github.com/openai/codex/blob/57b493a648aa44547f5debf6e3344fcd2b2af529/codex-rs/backend-client/src/client/rate_limit_resets_tests.rs
[25] https://raw.githubusercontent.com/hudsonbrendon/ai-usage-monitor/v1.1.0/src/providers/CodexProvider.cpp
[26] https://raw.githubusercontent.com/hudsonbrendon/ai-usage-monitor/v1.1.0/platformio.ini
[30] https://help.openai.com/en/articles/11369540-using-codex-with-your-chatgpt-plan
[34] https://github.com/arvivares/statusline
[41] https://github.com/Zhaor3/tokenjar
[43] https://raw.githubusercontent.com/Zhaor3/tokenjar/master/src/api/openai_session_client.cpp
[53] https://github.com/steipete/CodexBar/releases/tag/v0.85.0
[54] https://raw.githubusercontent.com/steipete/CodexBar/v0.85.0/docs/codex.md
[55] https://github.com/steipete/CodexBar/blob/main/CHANGELOG.md
[56] https://github.com/allen0125/QuotaPuter
[57] https://github.com/waveshareteam/codex-meter/blob/main/docs/transport.md
[58] https://github.com/arvivares/statusline/releases/tag/v0.1.40
