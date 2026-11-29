# Folgeprüfung: persönliche Abo-Restquote direkt auf dem ESP32

**Stand: 29. November 2026. Kein neuer offiziell dokumentierter Direktzugriff gefunden; [Gate 0](GATE-0.md) bleibt offen.** Gesucht ist ein lesender Zugriff auf das verbleibende persönliche ChatGPT-/Codex-Abo-Kontingent je Fenster samt Reset-Zeit, ohne laufenden PC, Relay oder Inferenzanfrage. Geprüft wurden öffentliche OpenAI-Dokumentation einschließlich der Vollindizes für Sign in with ChatGPT und Codex sowie der ChatGPT-/Codex-Changelog.[1][39][25] Keine Anmeldung, Zugangsdaten, API-Probes oder Hardwaretests.

| Kandidat | Was OpenAI tatsächlich dokumentiert – und warum es nicht reicht |
| --- | --- |
| **OAuth: `api.responses.read` / Usage** | Der OSS-Flow nennt `openid profile email` für Identität und `offline_access resource.invoke chatgpt.tokens.use.direct` für planfinanzierte Inferenz; `api.responses.read` ist dort nicht als gewährter Scope aufgeführt.[2] Der separat dokumentierte `GET /v1/responses/{response_id}` liest eine konkrete Modellantwort, keine Kontingentfenster.[41] `api.usage.read` ist ausdrücklich als Berechtigung für einen Platform-Admin-API-Key belegt, etwa für Tokenverbrauch und Request-Zahlen der Organisation bei Decisions.[29] Für SIWC dokumentiert OpenAI stattdessen `POST /v1/responses` mit `store: false` und Streaming; bei einem Sharing-Limit verweist es auf Einstellungen → Nutzung und warnt davor, aus dem Fehler einen Reset oder die Erschöpfung des gesamten Plans abzuleiten.[3][5] |
| **Read-only-PAT / Admin-Key** | Die Business-/Enterprise-PAT-Doku nennt die Produktscopes **Codex** und **Workspace Agents**, keinen persönlichen Quota-Read-Scope. Ein Codex-PAT erlaubt vertraute, nichtinteraktive CLI-/App-Server-Runs als Workspace-Identität und ist damit nicht bloß ein Leseschlüssel.[6] Das Platform-RBAC-Recht **Usage → Read** erlaubt Nutzungsauswertung und Export der API-Organisation, nicht der Abo-Restquote.[26][43] Selbst der ähnlich benannte ChatGPT-Workspace-Analytics-Scope `enterprise.analytics.usage.read` liest aggregierte Tagesaktivität, nicht den verbleibenden Plananspruch des angemeldeten Nutzers.[19] |
| **Spezielle Geräteidentität** | SIWC unterscheidet den registrierten OAuth-Client (`dynamic_agent_client` beim Start) vom stabilen `ext_agent_host_id`. Die Host-ID ist weder Zugangsdaten noch Geräteattest; der OSS-Flow dokumentiert Browser-Loopback auf `127.0.0.1` mit PKCE sowie Refresh und Widerruf des Inferenzzugangs.[1][2][42] Beim Browser auf dem Handy zeigt diese Loopback-Adresse auf das Handy, nicht auf den ESP32. Die dokumentierte Übertragung für eine selbst gehostete VM ist keine Firmware-Freigabe und erweitert den Geltungsbereich des Tokens nicht.[10] `codex login --device-auth` ist Beta für die offizielle CLI; QR-Fernzugriff koppelt ein Gerät an einen laufenden Desktop-Host.[11][32] Workspace-Service-Accounts und Codex-Federation binden Automatisierung an verwaltete Workspace-Identitäten, nicht an einen unabhängigen Leser des persönlichen Abos.[31][12] |
| **Webhooks / Push** | Platform-Webhooks erfordern eine öffentlich erreichbare Empfänger-URL und melden die in der API-Referenz katalogisierten Ereignisse (z. B. `response.completed`), keine Änderungen oder Resets der persönlichen Abo-Restquote.[13][14] Der SIWC-Callback für Account Security meldet Logout zur Sitzungsbeendigung, nicht Quota.[16] `account/rateLimits/updated` ist tatsächlich ein offizielles Quota-Ereignis, aber eine JSON-RPC-Notification vom laufenden Codex App Server, kein von OpenAI versandter HTTPS-Webhook. Dessen WebSocket-Transport ist laut Doku experimentell und nicht unterstützt.[17] |
| **Kontoexport / neues Usage-Reporting** | Der persönliche Datenexport aus ChatGPT oder dem Privacy Portal ist ein angeforderter ZIP-Download, der bis zu sieben Tage dauern kann. Die Anleitung verspricht weder ein Quota-/Reset-Schema noch eine laufend abfragbare Quelle.[18] Das neuere Desktop-Reporting zeigt für berechtigte Enterprise-/Edu-Workspaces monatliche Werte; Personal Analytics ist dort ein gesondertes Plugin für Aktivitätsfragen. Beides liefert keinen dokumentierten persönlichen Quota-Feed für den ESP32.[20] Auch durch ein Abo gewährte API-Credits landen in einer API-Organisation und sind nicht der ChatGPT-/Codex-Abo-Zähler.[21] |

**Das fehlende Bindeglied:** OpenAI müsste einen extern unterstützten Lese-Endpunkt (oder einen für das Gerät unterstützten Event-Kanal) für **denselben persönlichen Abo-Zähler wie in der offiziellen Anzeige** dokumentieren: verfügbare Kontingentfenster, verbraucht oder verbleibend, Reset-Zeit und der zugehörige Plan bzw. die Buckets. Dazu gehört ein ausdrücklich für genau diese Ressource und die eigenständige Geräte-Firmware zugelassener, minimaler lesender Grant, inklusive Registrierung/Autorisierung, Erneuerung und Widerruf.
SIWC dokumentiert Autorisierung für Inferenz.[2][3]
Der App Server dokumentiert Quota-Daten wie `usedPercent` und `resetsAt` für seinen eigenen Client.[17]
Keine geprüfte Quelle verbindet beides zu einem unterstützten direkten Gerätezugriff.[2][3][17]
Für Plus, Pro und Business kündigt OpenAI die Umstellung auf gemeinsame ChatGPT-/Codex-Limits ab Dezember 2026 an, für manche Konten früher; ein künftiger Endpunkt muss je Konto den richtigen Zähler liefern, nicht fest angenommene Fenster.[22]

**Kleinste unterstützte Alternative:** Ohne laufenden PC oder Relay die persönliche Quote im Handy-Browser unter **ChatGPT → Einstellungen → Nutzung** bzw. im [Codex Usage Dashboard](https://chatgpt.com/codex/settings/usage) ansehen. Das ist eine Anzeige für Menschen, keine Feed-URL für Firmware.[22][23] Soll es das ESP32-Display sein, bleibt der Offline-Provider ohne Live-Daten. Die Windows-Baseline ist nur dann eine Alternative, wenn ein laufender Host ausdrücklich erlaubt wird; sie kann die dokumentierte App-Server-Schnittstelle nutzen.[17] Die bereits in [QUOTA-OPTIONS.md](QUOTA-OPTIONS.md) geprüften direkten Mikrocontroller-Pfade (ai-usage-monitor, TokenJar) sind kein unterstützter Drittanbieter-Vertrag; QuotaPuter setzt einen Relay voraus. Kein Wechsel zu einem dieser Pfade.

**Nächster Schritt:** Beim OpenAI Support nach dem öffentlichen Quota-Vertrag und einem lesenden Grant für eine Drittanbieter-Firmware auf einem ESP32-S3 fragen – mit Link zur zuständigen Produktdoku, gleicher Quelle wie die Kontoanzeige und ohne Token-Import, Client-Nachahmung oder Inferenz-Probe.[24] Erst bei dokumentierter Bestätigung und Besitzerfreigabe den direkten Geräteabruf mit der Anzeige desselben Kontos vergleichen.

## Sources

[1] https://developers.openai.com/siwc/llms-full.txt
[2] https://developers.openai.com/siwc/token-sharing-open-source/sign-in
[3] https://developers.openai.com/siwc/token-sharing-open-source/models-and-inference
[5] https://developers.openai.com/siwc/token-sharing-open-source/errors-and-recovery
[6] https://learn.chatgpt.com/docs/enterprise/access-tokens
[10] https://developers.openai.com/siwc/token-sharing-open-source/self-hosted-vms
[11] https://learn.chatgpt.com/docs/auth
[12] https://developers.openai.com/api/docs/guides/workload-identity-federation/federation-rules
[13] https://developers.openai.com/api/docs/guides/webhooks
[14] https://developers.openai.com/api/reference/resources/webhooks
[16] https://developers.openai.com/siwc/account-security-notification
[17] https://learn.chatgpt.com/docs/app-server
[18] https://help.openai.com/en/articles/7260999-exporting-your-chatgpt-history-and-data
[19] https://learn.chatgpt.com/docs/enterprise/analytics-api
[20] https://help.openai.com/en/articles/20001478-reviewing-work-and-codex-usage-and-using-personal-analytics-in-chatgpt-desktop
[21] https://help.openai.com/en/articles/20001626-api-credits-benefit-for-eligible-chatgpt-subscriptions
[22] https://help.openai.com/en/articles/20001625-understanding-chatgpt-and-codex-usage-limits
[23] https://help.openai.com/en/articles/11369540-using-codex-with-your-chatgpt-plan
[24] https://help.openai.com/en/articles/6614161-how-can-i-contact-support
[25] https://learn.chatgpt.com/docs/changelog
[26] https://developers.openai.com/api/docs/guides/rbac
[29] https://developers.openai.com/api/docs/guides/decisions
[31] https://learn.chatgpt.com/docs/enterprise/service-accounts
[32] https://learn.chatgpt.com/docs/remote-connections
[39] https://learn.chatgpt.com/docs/llms-full.txt
[41] https://developers.openai.com/api/reference/resources/responses/methods/retrieve
[42] https://developers.openai.com/siwc/token-sharing-open-source/profiles-and-sessions
[43] https://developers.openai.com/api/reference/resources/admin/subresources/organization/subresources/usage
