# Gate 0 – Quellenprüfung und Entscheidungen

**Status: offen.** Quellen, Original-Build und Simulator sind belegt. Direkter, unterstützter Drittanbieterzugriff auf Codex-Abonnementkontingente und eine separate Geräteanmeldung sind nicht bestätigt. Das ist keine Aussage, dass sie technisch unmöglich oder grundsätzlich verboten sind. Kein authentifizierter Aufruf wurde durchgeführt.

| Quelle | Prüfstand | Ergebnis |
|---|---|---|
| [Waveshare CodexMeter](https://github.com/waveshareteam/codex-meter/tree/7c6db73b923ce842ca4746ca735220ed9794d5e7) | `7c6db73b923ce842ca4746ca735220ed9794d5e7` | MIT; echte ESP-IDF-Baseline und SDL-Simulator mit gemeinsamem LVGL-Code. Windows-Host liefert Snapshots über BLE/WLAN. Nicht eigenständig. |
| [ai-usage-monitor](https://github.com/hudsonbrendon/ai-usage-monitor/tree/e3d9d327101344237127db4581e12e82f966ae5b) | `e3d9d327101344237127db4581e12e82f966ae5b` | MIT; direkte Beispielabfrage und Refresh auf anderer Hardware. `src/providers/CodexProvider.cpp` nutzt `/backend-api/codex/usage` und eine CLI-artige User-Agent-Kennung; anderes Verhalten als im offiziellen ChatGPT-Pfad. Zugangsdaten aus der CLI und Webformular sind keine freigegebene Provisioning-Vorlage. Kein Quellcode übernommen. |
| [OpenAI Codex](https://github.com/openai/codex/tree/57b493a648aa44547f5debf6e3344fcd2b2af529) | `57b493a648aa44547f5debf6e3344fcd2b2af529` | Apache-2.0; offizieller Client, interne Backend-Route und Gerätelogin im Quellcode. Kein Quellcode übernommen. |
| [OpenAI-Authentifizierung](https://developers.openai.com/codex/auth/), [Konfigurationsreferenz](https://developers.openai.com/codex/config-reference/) | Beide erreichbar, mit Weiterleitung auf `learn.chatgpt.com` | Dokumentiert den offiziellen CLI-Befehl `codex login --device-auth` als Beta sowie `cli_auth_credentials_store = "file"`. Das ist keine Zusage für eigene Firmware oder Weiterverwendung der CLI-Tokens. |
| [Waveshare Board](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-2.16), [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/) | Erreichbar | Board-Soll: ESP32-S3, 480×480 CO5300, 16 MB NOR, 8 MB PSRAM, 2,4 GHz WLAN. Board-Seite nennt CST9220, der BSP bindet CST9217 ein. Exakte Revision und Touch auf dem bestellten Gerät prüfen. |

## ADR-01 – Baseline und Abhängigkeiten

Upstream-Git-Verlauf, MIT-Lizenz, BSP, LVGL und SDL-Simulation erhalten. Firmware tatsächlich gebaut mit ESP-IDF **5.5.5**, BSP **2.0.1**, LVGL **9.6.0~1**, LVGL-Adapter **0.6.2**, QMI8658 **2.0.0** und mDNS **1.11.3**. Transitive Versionen und Hashes stehen in `firmware/dependencies.lock`. Der separate SDL-Build verwendet Upstreams LVGL **v9.5.0** (`85aa60d18b3d5e5588d7b247abf90198f07c8a63`), nicht die ESP-IDF-Integration. CI baut die Firmware vor dem Simulator; der Simulator muss trotzdem seine feste LVGL-Quelle verwenden.

## ADR-02 – Kein inoffizieller Login als Produktionsannahme

[Offizieller Clienttest](https://github.com/openai/codex/blob/57b493a648aa44547f5debf6e3344fcd2b2af529/codex-rs/backend-client/src/client/rate_limit_resets_tests.rs) belegt `GET /backend-api/wham/usage` für die ChatGPT-Pfadvariante, `plan_type`, `rate_limit.primary_window` und `used_percent`, `limit_window_seconds`, `reset_after_seconds`, `reset_at`. Der [Client-Datenvertrag](https://github.com/openai/codex/blob/57b493a648aa44547f5debf6e3344fcd2b2af529/codex-rs/backend-client/src/types.rs) berücksichtigt weitere modellbezogene Limits. Ein beobachtetes Implementierungsdetail ist kein stabiler Drittanbieter-Vertrag. Keine produktiven Antworten erfasst, Auth-/Refresh-Rotation und HTTP-Fehlerverhalten nicht belegt.

Bevor ein echter Geräte-Login oder CLI-Import implementiert wird: einen unterstützten Weg für eigenständigen Zugriff und Refresh bestätigen lassen. Beim CLI-Fallback zusätzlich die zulässige Weitergabe aus einer separaten Anmeldung klären und lokalen, geschützten USB-Import mit dem Besitzer verifizieren. Kein Nachahmen eines Clients zur Umgehung von Sperren; kein Host als stiller Ersatz. Erst nach dieser Klärung übernimmt der Besitzer die echte Anmeldung auf seinem Gerät und bestätigt den Vergleich mit demselben Konto. Bis dahin nur Original-Baseline und synthetische Tests.

Geprüfte Alternativen: Der [offiziell dokumentierte Codex App Server](https://learn.chatgpt.com/docs/app-server) bietet `account/login/start` (Gerätecode) und `account/rateLimits/read` über JSON-RPC. Das ist die Schnittstelle eines laufenden Codex-Prozesses, kein direktes HTTPS-API fürs ESP32. Ein Prozess auf PC oder Relay widerspricht dem Plan; ein lauffähiger ESP32-Port wurde nicht nachgewiesen. [Sign in with ChatGPT – Plan-Nutzung](https://developers.openai.com/siwc/token-sharing-open-source) beschreibt eigenes OAuth für berechtigte Responses-Anfragen, aber keinen direkten Lesezugriff auf verbleibende Codex-Kontingente. Keine dieser Quellen schließt die Lücke für die geplante Firmware.

## ADR-03 – Persistenz und Updates nicht vorwegnehmen

Die Baseline hat eine 8-MiB-Factory-App und eine 7-MiB-SPIFFS-Partition, keine OTA-Slots. Ihr Build hat kein NVS Encryption, Flash Encryption oder Secure Boot. Kein produktives Konto damit verbinden. Ein alternatives Partitionslayout und Schlüssel-Provisioning benötigen Messungen und einen USB-Recovery-Test auf der exakten Revision; keine irreversiblen Schritte ohne Freigabe.
