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

## Integration after authorization

1. **Build:** add `meter_codex_usage.c` and `meter_codex_poll.c` to the ESP-IDF component source list; `REQUIRES json` is already present. Neither replaces the companion-host `usage_payload` or its model. The two modules have no effect without calls; do not feed fixtures into a normal firmware build.
2. **Scheduling:** own one `meter_codex_poll_t` in the provider task. On a timer/readiness change call `meter_codex_poll_begin(poll, monotonic_s, ready, false)`; on a queued touch event use `true` for `manual`. `ready` means WLAN reachable, trusted UTC established and a supported authorized session available. Check due time (public `next_poll_s`) without busy looping; avoid holding UI locks across work. If `begin` claims an attempt, perform the bounded request in that task or another worker, never in LVGL. Ensure exactly one completion, including start failures, cancellations and timeout; stop/drain canceled work and discard old completions before a new account or request. Do not reset policy on reconnect to bypass a retry deadline.
3. **Completion:** require hostname/certificate validation; no redirects to other origins. Enforce `METER_CODEX_BODY_MAX` while receiving and give only complete HTTP 200 bodies to `meter_codex_usage_parse`; pass its resulting snapshot (or `NULL` for a bad payload) to `meter_codex_poll_complete`. Pass status `0` for Wi-Fi/DNS/TLS/timeout, with detailed diagnostics kept as redacted categories at the transport boundary. For 429 or 503, normalize the wire header from decimal seconds or HTTP-date to a nonnegative relative delay at receipt with trusted UTC; pass `0` for absent/invalid headers and do not shorten a valid delay (round up when converting to whole monotonic seconds). Header decoding is a future transport responsibility, not implemented by the policy.[17] Supply random jitter within `METER_CODEX_JITTER_MAX_S`. If supported, one silent refresh and one retry on 401 owns the original attempt before reporting its final status; no OAuth retry loop and no automatic workaround for 403. Reopen a suspended same-account policy only after authorized reauthentication; reinitialize on sign-out or identity change.
4. **Display:** send a copy of the normalized snapshot, freshness and error to the UI task; use `fetched_at_utc` for last successful fetch and compute countdowns against trusted UTC. Map absent values to N/A, cache to stale, and errors separately; use each window’s own duration instead of hard-coding primary as 5 h or secondary as 7 d. Do not expose raw payloads, headers or tokens in logs or UI. Do not label anything live until the real provider is proven.

## Independent tests

From the repository root, **poll policy only** (C compiler, no cJSON or SDK):

```sh
work=$(mktemp -d)
cc -std=c11 -Wall -Wextra -Werror -I firmware/main \
  firmware/main/meter_codex_poll.c firmware/host_tests/codex/poll_test.c -o "$work/poll_test"
"$work/poll_test"
```

**Parser only** (pinned SDK container, no network at runtime; pull the image first if needed):

```sh
docker run --rm --network none -v "$PWD:/src:ro" -w /src espressif/idf:v5.5.5 bash -ec '
  d="$IDF_PATH/components/json/cJSON"
  gcc -std=c11 -Wall -Wextra -Werror -I firmware/main -I "$d" \
    firmware/main/meter_codex_usage.c "$d/cJSON.c" firmware/host_tests/codex/usage_test.c -o /tmp/usage_test
  /tmp/usage_test firmware/host_tests/codex/full.json firmware/host_tests/codex/partial.json
'
```

Both test paths passed with strict warnings, ASan and UBSan. Both modules also compiled separately with the ESP32-S3 compiler in ESP-IDF 5.5.5. The tests use only local synthetic JSON and in-memory completions. They do **not** verify firmware linkage, physical operation, live TLS, OpenAI access, token renewal, protected persistence, or 24-hour standalone operation.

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
