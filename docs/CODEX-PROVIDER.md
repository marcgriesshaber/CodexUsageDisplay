# Standalone Codex quota core (offline)

## Authorization gate — checked November 27, 2026

- **Codex CLI:** OpenAI documents browser sign-in, `codex login --device-auth` (called beta in the authentication guide), and copying the CLI auth cache to another machine **running Codex** as a headless fallback. None documents importing or refreshing that cache from independent firmware.[1]
- **Codex App Server:** OpenAI documents local/open-source use of its app-server authentication, device-code login and `account/rateLimits/read`. This is a JSON-RPC interface to a running Codex process, not a direct quota API for firmware; using a host process would violate the standalone requirement.[2]
- **Sign in with ChatGPT:** OpenAI documents app-specific registration, consent and renewable OAuth for identity and eligible plan-funded inference[3][21]. Both the direct and app-server inference guides use the public Responses API; neither documents a quota read with that token[9][16].
- **Workspace tokens and analytics:** Codex access tokens document CLI/app-server use for trusted local workflows, and workload identity federation for Codex is a managed-workspace beta[14][18]. The workspace Analytics API reports activity, not a member’s remaining allowance and reset times[5].
- **Quota semantics are changing:** OpenAI says Plus, Pro and Business start moving to a shared ChatGPT/Codex allowance in December 2026, with some users seeing it earlier. The official place to review remaining usage and resets after this change is ChatGPT Settings → Usage. Check which allowance an eventual device response represents before labeling it.[11]

No reviewed source establishes that an independent hardware client can use **the same approved credential** for a direct subscription-quota read and refresh. This is an evidence gap, not a finding that OpenAI forbids all third-party quota clients. Keep Gate 0 open: no login, token import, production transport, or authorized calls were implemented or attempted. Ask OpenAI to confirm the quota API contract, scope, and client registration/refresh path for this device. If confirmed, the owner must validate the supported path on hardware against the same account before exposing a live UI or marking P2 complete.

## What is usable now

`firmware/main/meter_codex_usage.{c,h}` parses a bounded byte buffer with ESP-IDF’s existing cJSON. The **synthetic** contract is based on the pinned official client’s mock and models, not a production guarantee.[7][12][13] It recognizes the main `codex` bucket and up to four buckets in total, retaining dynamic primary/secondary windows and safe ASCII identifiers. Plan and individual metrics may be absent. Unknown fields are ignored; malformed known windows, duplicate recognized fields or retained IDs, and replies with no usable percentage fail without changing the output. Limits: 8 KiB, 16 levels of JSON nesting; unsafe plan labels are omitted and unsupported auxiliary identifiers are skipped. A valid absolute reset timestamp wins over a relative delay; the delay is anchored to trusted receipt UTC only if the absolute timestamp is missing. Use `meter_codex_remaining` and `meter_codex_reset_in` on render: after a reset neither reports a value for that window until new data arrives. They never infer a fresh quota or a wall-clock countdown from poll count. `0%` remaining is legitimate; unknown displays as N/A.

`firmware/main/meter_codex_poll.{c,h}` is an in-memory, single-owner policy with no timers, threads, transport, I/O or credentials. Automatic cadence is 5–15 minutes (pass `0` for default 5). Manual attempts can advance a healthy poll after 60 seconds since completion, but cannot overlap an attempt, ignore readiness, or bypass a failure deadline; denied taps are not queued. Transport failures, malformed HTTP 200 and other HTTP errors back off from 30 to 900 seconds with 0–15 seconds of caller-supplied jitter. For 429 the base is at least 300 seconds. For 429 or 503 a longer valid `Retry-After` is not capped. The last valid snapshot stays in RAM and becomes stale on failure, lost readiness or age of two poll intervals. A 401 or 403 suspends polling and cannot be retried by a tap.

`firmware/main/meter_codex_fetch.{c,h}` joins those modules in one synchronous worker call. Inject a monotonic clock, a request callback, and optionally a refresh callback; the callbacks own all I/O and credentials. There is no request when readiness, cadence, cooldown, backoff or auth suspension denies it. A first 401 allows at most one refresh and, only if renewed for the same account, one retry in the original poll attempt. No refresh on 403. Missing or rejected refresh (or a second 401) suspends polling; a transient refresh failure takes transport backoff. The final reply alone is eligible to update the cache. For a successful 200 the receipt UTC must be trusted (otherwise the attempt is a transport failure); scheduling uses the monotonic time sampled at completion. Already-normalized `Retry-After` delays flow into the existing policy. This is executable orchestration, not a live provider or wire protocol implementation.

## Integration after authorization

1. **Build:** the three Codex modules are in the standalone ESP-IDF component source list. Firmware does not call them; they do not replace the companion-host `usage_payload`. Do not feed fixtures into a normal firmware build.
2. **Scheduling:** own one `meter_codex_poll_t` in the provider task and call `meter_codex_fetch_run` there, never in LVGL. Use `manual` only for a touch event and set `ready` only when Wi-Fi, trusted UTC and an authorized session are available. Check `next_poll_s` without busy looping. The request and refresh callbacks must return on timeout or cancellation; stop and drain work before sign-out or identity change, then reinitialize. Do not reset policy on reconnect. Reopen a suspended same-account policy only after authorized reauthentication.
3. **Transport and session:** require hostname/certificate validation; no redirects to other origins. Enforce `METER_CODEX_BODY_MAX` while receiving and return only complete 200 bodies with trusted receipt UTC. Return status `0` for Wi-Fi/DNS/TLS/timeout and keep diagnostics redacted. For 429 or 503, normalize decimal seconds or HTTP-date from the wire to a relative delay at receipt; pass `0` for absent/invalid headers and do not shorten a valid delay (round up for whole monotonic seconds).[17] Supply random jitter within `METER_CODEX_JITTER_MAX_S`. An authorized refresh implementation must handle token rotation and durable storage before reporting renewal; neither exists here.
4. **Display:** send a copy of the normalized snapshot, freshness and error to the UI task; use `fetched_at_utc` for last successful fetch and compute countdowns against trusted UTC. Map absent values to N/A, cache to stale, and errors separately; use each window’s own duration instead of hard-coding primary as 5 h or secondary as 7 d. Do not expose raw payloads, headers or tokens in logs or UI. Do not label anything live until the real provider is proven.

## Independent tests

Run parser, poll policy and fetch orchestration from the repository root using ESP-IDF's pinned cJSON and no container network:

```sh
docker run --rm --network none -v "$PWD:/src:ro" -w /src espressif/idf:v5.5.5 \
  bash scripts/test-codex-policy.sh
```

All three suites passed with strict warnings and UBSan. The fetch suite also passed with ASan and checks receipt/completion clocks, malformed and oversized replies, stale-cache retention, normalized `Retry-After` on 429/503 and bounded refresh outcomes. All three source files cross-compiled separately with the ESP32-S3 compiler in ESP-IDF 5.5.5. These checks do **not** verify full firmware linkage, physical operation, wire header decoding, live TLS, OpenAI access, token renewal, protected persistence, or 24-hour standalone operation.

## Sources

[1] https://learn.chatgpt.com/docs/auth
[2] https://learn.chatgpt.com/docs/app-server
[3] https://developers.openai.com/siwc/token-sharing-open-source
[5] https://learn.chatgpt.com/docs/enterprise/analytics-api
[7] https://github.com/openai/codex/blob/57b493a648aa44547f5debf6e3344fcd2b2af529/codex-rs/backend-client/src/client/rate_limit_resets_tests.rs
[9] https://developers.openai.com/siwc/token-sharing-open-source/codex-app-server
[11] https://help.openai.com/en/articles/20001625-understanding-chatgpt-and-codex-usage-limits
[12] https://github.com/openai/codex/blob/57b493a648aa44547f5debf6e3344fcd2b2af529/codex-rs/codex-backend-openapi-models/src/models/rate_limit_window_snapshot.rs
[13] https://github.com/openai/codex/blob/57b493a648aa44547f5debf6e3344fcd2b2af529/codex-rs/codex-backend-openapi-models/src/models/additional_rate_limit_details.rs
[14] https://learn.chatgpt.com/docs/enterprise/access-tokens
[16] https://developers.openai.com/siwc/token-sharing-open-source/models-and-inference
[17] https://www.rfc-editor.org/rfc/rfc9110.html
[18] https://developers.openai.com/api/docs/guides/workload-identity-federation
[21] https://developers.openai.com/siwc/token-sharing-open-source/profiles-and-sessions
