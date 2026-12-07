# Gate 0: standalone source review and decisions

**Status: open.** Sources, the original build, and the simulator were verified. Direct, supported third-party access to Codex subscription quota and a separate device login remain unconfirmed. This does not establish that they are impossible or prohibited. No authenticated request was made.

| Source | Reviewed revision or status | Finding |
| --- | --- | --- |
| [Waveshare CodexMeter](https://github.com/waveshareteam/codex-meter/tree/7c6db73b923ce842ca4746ca735220ed9794d5e7) | `7c6db73b923ce842ca4746ca735220ed9794d5e7` | MIT; real ESP-IDF baseline and SDL simulator with shared LVGL. Windows host sends snapshots over BLE/Wi-Fi. Not standalone. |
| [ai-usage-monitor](https://github.com/hudsonbrendon/ai-usage-monitor/tree/e3d9d327101344237127db4581e12e82f966ae5b) | `e3d9d327101344237127db4581e12e82f966ae5b` | MIT; direct example fetch and refresh on different hardware. `src/providers/CodexProvider.cpp` takes a different internal route and client identification than the official ChatGPT path. CLI credentials and a web form are not an approved provisioning template. No source was copied. |
| [OpenAI Codex](https://github.com/openai/codex/tree/57b493a648aa44547f5debf6e3344fcd2b2af529) | `57b493a648aa44547f5debf6e3344fcd2b2af529` | Apache-2.0; official client, internal route, and device login in source. No source was copied. |
| [OpenAI authentication](https://developers.openai.com/codex/auth/), [configuration reference](https://developers.openai.com/codex/config-reference/) | Reachable via `learn.chatgpt.com` redirects | Document the official beta `codex login --device-auth` command and `cli_auth_credentials_store = "file"`. Neither promises support for independent firmware or CLI token reuse. |
| [Waveshare board](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-2.16), [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/) | Reachable | ESP32-S3, 480×480 CO5300, 16 MB NOR, 8 MB PSRAM, 2.4 GHz Wi-Fi. The board page names CST9220; the BSP uses CST9217. Verify revision and touch on the actual board. |

## ADR-01: baseline and dependencies

Keep upstream history, the MIT license, BSP, LVGL, and SDL simulation. The firmware built with ESP-IDF **5.5.5**, BSP **2.0.1**, LVGL **9.6.0~1**, LVGL adapter **0.6.2**, QMI8658 **2.0.0**, and mDNS **1.11.3**. Transitive versions and hashes are pinned in `firmware/dependencies.lock`. The SDL build uses upstream LVGL **v9.5.0** (`85aa60d18b3d5e5588d7b247abf90198f07c8a63`), not the ESP-IDF integration. CI builds firmware first; SDL still uses its own pinned LVGL source.

## ADR-02: no unofficial login in production

An [official client test](https://github.com/openai/codex/blob/57b493a648aa44547f5debf6e3344fcd2b2af529/codex-rs/backend-client/src/client/rate_limit_resets_tests.rs) shows the internal ChatGPT usage path and fields `plan_type`, `rate_limit.primary_window`, `used_percent`, `limit_window_seconds`, `reset_after_seconds`, and `reset_at`. The [client data types](https://github.com/openai/codex/blob/57b493a648aa44547f5debf6e3344fcd2b2af529/codex-rs/backend-client/src/types.rs) also cover model-specific limits. That implementation is not a stable third-party contract. No production responses, refresh rotation, or wire error behavior were verified.

Confirm an authorized standalone login, read, and refresh path before implementation. A possible CLI fallback would also need confirmation that a separate login may be transferred and owner validation of a protected local USB channel. Do not impersonate a client to bypass restrictions or silently add a host. Only after approval does the owner sign in and compare against the same account. Use the original baseline and synthetic fixtures until then.

The [documented Codex App Server](https://learn.chatgpt.com/docs/app-server) offers `account/login/start` and `account/rateLimits/read` for a running local Codex process, not direct ESP32 HTTPS. A PC or relay does not satisfy the standalone design; no ESP32 port was verified. [Sign in with ChatGPT: plan usage](https://developers.openai.com/siwc/token-sharing-open-source) describes OAuth for eligible Responses calls, not direct quota reads. Neither closes the standalone gap.

## ADR-03: storage and update prerequisites

The baseline has an 8 MiB factory app and a 7 MiB SPIFFS partition, with no OTA slots. It does not enable NVS Encryption, Flash Encryption, or Secure Boot. Do not connect a production account. Changes to layout and key provisioning need measurements and a USB recovery test for the exact revision. No irreversible changes without approval.
