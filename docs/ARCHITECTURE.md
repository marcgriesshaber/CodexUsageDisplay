# Architektur: Ist und Ziel

**Ist:** Die importierte Baseline erhält Snapshots vom Windows-Host (WLAN/HTTP oder BLE), dekodiert sie in `firmware/main/usage_payload.c` und rendert mit `meter_ui.c`. Der SDL-Simulator linkt denselben UI-Code gegen Mock-Daten. Baseline und Simulator sind nicht für produktive OpenAI-Zugangsdaten vorgesehen.

**Ziel nach Gate 0:** WLAN-Reconnect und SNTP vor dem ersten HTTPS-Request; ein dedizierter FreeRTOS-Worker besitzt Transport, Auth, Refresh, Polling und Backoff. LVGL erhält nur Snapshots über eine Queue und verarbeitet Touch weiter, während Netzwerkoperationen laufen. Der Worker ist der einzige Writer der Zugangsdaten. Der bestehende BSP und der gemeinsame UI-Code bleiben Ausgangspunkt.

Ein Codex-Snapshot enthält Provider, optionalen Plan, tatsächliche Limitfenster, Zeit des letzten Erfolgs und Status. Die Dauer und Reset-Zeit kommen aus der Antwort; der Countdown liest die synchronisierte Uhr. Unbekannt ist nicht 0 %. Veraltete Daten werden markiert; nach Ablauf eines Fensters zeigt das Gerät dafür keinen fortgeschriebenen Wert. Account-Identitäten und Token gelangen nicht in den UI-Snapshot. Keine Host-Verbindung als Fallback; keine Verlaufsdaten oder zusätzlichen Anbieter in v1.

Offene Entscheidungen und Quellennachweis: [Gate 0](GATE-0.md). Sicherheitsgrenzen: [Security](SECURITY.md).
