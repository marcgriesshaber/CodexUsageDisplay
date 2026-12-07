# Remaining Codex quota: display and phone options

**November 29, 2026: no officially supported direct ESP32 access was verified.** The documented Codex quota interface is local.[2] Host-free examples use internal ChatGPT interfaces and Codex credentials and do not close [Gate 0](GATE-0.md).[25][43]

This review covers **remaining subscription quota per window and reset time**, not API costs, local token counts, extra credits, or throughput limits.[20][30] OpenAI announced combined ChatGPT/Codex quota for Plus, Pro, and Business from December 2026, earlier for some accounts.[10] Use the windows shown under **ChatGPT → Settings → Usage**, not hard-coded five-hour and seven-day labels.[10][30]

## Available options

| Project | Where it runs | Fit |
| --- | --- | --- |
| **Waveshare CodexMeter Windows baseline** | Windows 10/11, signed-in ChatGPT desktop app for setup, Node.js ≥20, and a running daemon with a local Codex App Server child. `prepare-windows.ps1` copies the signature-checked runtime; `start-host.ps1` starts the daemon. Native Windows Python ≥3.11 and Bleak are only needed for BLE. The daemon calls `account/rateLimits/read` and sends snapshots over local Wi-Fi or BLE.[1][2][57] | Fits the display but needs an awake PC and daemon for live data. BLE replaces LAN transport, not the PC. Optional autostart: [`scripts/install-autostart.ps1`](../scripts/install-autostart.ps1). |
| **CodexBar** | `v0.85.0`: macOS menu bar (macOS ≥14), Linux desktop, and CLI packages for both. No ESP32 or Windows build in that release. The Codex provider supports local RPC, direct OAuth/PAT with existing login, and an optional dashboard. Token and cost history are separate.[3][53][54] | Ready for Mac/Linux, not firmware. Local RPC is documented; internal `/wham/usage` paths are not a public quota API, even with a PAT.[2][54][55] |
| **`hudsonbrendon/ai-usage-monitor`** | `v1.1.0` ships `ai-usage-monitor-ideaspark-v1.1.0.bin` for ideaspark ESP8266 with SSD1306 OLED, not this Waveshare. It reads on-device using an internal route and imported CLI credentials.[5][6][25] | Shows a published microcontroller implementation, not supported sign-in or a verified live run. No image for this board. Do not reuse its auth implementation.[25][26] |
| **TokenJar / QuotaPuter** | TokenJar targets ESP32-S3 SuperMini with an external display and disables TLS certificate verification in the reviewed provider. QuotaPuter targets M5Stack Cardputer and requires a self-hosted relay for best-effort subscription data.[41][43][56] | TokenJar is a closer host-free comparison but unsafe as a template and incompatible with this board. QuotaPuter is not host-free. |
| **Phone dashboards and widgets** | The official [Codex Usage Dashboard](https://chatgpt.com/codex/settings/usage) or **ChatGPT → Settings → Usage** needs no PC or relay.[10][30] Statusline `v0.1.40` widgets cache local snapshots but need a desktop companion and relay for fresh values.[34][58] `yoyocircle/codex-usage-widget` uses imported CLI credentials and internal endpoints; iOS does not guarantee its refresh schedule.[11] | Bookmark the official dashboard. For a manually copied snapshot, include values, windows/resets, and capture time; mark it as a snapshot. Do not import credentials for a widget. |

## What the official interfaces cover

- **Codex App Server:** A running Codex process exposes `account/rateLimits/read` over local JSON-RPC with `usedPercent` and `resetsAt`. For known values, remaining percent is `100 − usedPercent`.[2] Browser login and `codex login --device-auth` (beta) are documented, not refresh-token reuse by standalone firmware.[17] The internal HTTP implementation is not a third-party contract.[22]
- **Sign in with ChatGPT / Token Sharing:** Documents OAuth registration, browser consent with loopback/PKCE, and renewable tokens.[12][13] `chatgpt.tokens.use.direct` covers supported inference through `POST /v1/responses` or a configured Codex App Server.[14][15] Usage docs point to **Settings → Usage**, not a quota read endpoint or scope. A 429 may be an app limit and does not give a reset; do not use inference as a probe.[16] Experimental externally managed App Server tokens are not an authorization for SIWC quota reads.[2][15]
- **Other APIs:** Platform `/organization/usage` and costs describe API use; platform rate limits describe throughput.[20][21] Workspace Analytics reports aggregate activity.[19] Business/Enterprise Codex PATs are documented for trusted CLI/App Server workflows, not for direct personal quota on firmware.[18] CodexBar's internal PAT-based read does not change that boundary.[55]

**Practical route:** The standalone build keeps its [offline provider](CODEX-PROVIDER.md) until OpenAI documents read-only quota windows and resets, scope, device authorization, refresh, and revocation. After confirmation and owner approval, compare the exact board against the same account in the official UI. Until then, the phone dashboard requires no PC or relay, while the Windows baseline intentionally uses a host. No login, credentials, production probes, or hardware tests were used for this review.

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
