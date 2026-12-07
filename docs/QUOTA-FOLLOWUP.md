# Follow-up: reading personal subscription quota directly on the ESP32

**November 29, 2026: no newly documented direct access was found; [Gate 0](GATE-0.md) remains open.** The goal is read-only access to the remaining ChatGPT/Codex subscription quota per window and its reset time, without a running PC, relay, or inference request. The review used public OpenAI documentation, including the full Sign in with ChatGPT and Codex indexes and the ChatGPT/Codex changelog.[1][39][25] No login, credentials, API probes, or hardware tests were used.

| Candidate | What OpenAI documents and why it is insufficient |
| --- | --- |
| **OAuth: `api.responses.read` / usage** | The OSS flow lists `openid profile email` for identity and `offline_access resource.invoke chatgpt.tokens.use.direct` for plan-backed inference, not `api.responses.read`.[2] `GET /v1/responses/{response_id}` retrieves a particular model response, not quota windows.[41] `api.usage.read` is an API Platform admin-key permission, for example for organization token and request counts in Decisions.[29] SIWC documents `POST /v1/responses` with `store: false` and streaming; a sharing-limit error points to Settings → Usage and does not prove a reset time or that the whole plan is exhausted.[3][5] |
| **Read-only PAT / admin key** | Business and Enterprise PAT scopes are **Codex** and **Workspace Agents**, not personal quota read. A Codex PAT can run trusted, noninteractive CLI and App Server workloads as a workspace identity, so it is not just a read key.[6] Platform RBAC **Usage → Read** covers API organization usage and export.[26][43] Workspace Analytics `enterprise.analytics.usage.read` covers aggregated daily activity, not the current user's remaining allowance.[19] |
| **Separate device identity** | SIWC distinguishes the OAuth client (`dynamic_agent_client` at startup) and stable `ext_agent_host_id`. The host ID is neither a credential nor device attestation. The OSS flow uses browser loopback at `127.0.0.1` with PKCE and covers refresh and revocation for inference.[1][2][42] On a phone, loopback points to the phone, not the ESP32. Support for moving a session to a self-hosted VM does not authorize firmware or extend the token scope.[10] `codex login --device-auth` is a beta feature of the official CLI. QR remote access connects to a running desktop host.[11][32] Service accounts and Codex federation automate under workspace identities instead of reading personal subscription quota independently.[31][12] |
| **Webhooks / push** | Platform webhooks need a publicly reachable endpoint and deliver specified API events such as `response.completed`, not personal subscription resets or quota changes.[13][14] The SIWC account-security callback signals logout, not quota.[16] `account/rateLimits/updated` is a JSON-RPC notification from a running Codex App Server, not a cloud HTTPS webhook. Its WebSocket transport is experimental and unsupported.[17] |
| **Account export / usage reporting** | Personal data exports are requested ZIP downloads that can take up to seven days. The docs do not promise a quota/reset schema or live data.[18] Desktop reporting offers monthly figures to eligible Enterprise/Edu workspaces and Personal Analytics as a separate activity plugin, not an ESP32 quota feed.[20] API credits from a subscription belong to an API organization; they are not the ChatGPT/Codex subscription counter.[21] |

**Missing contract:** An externally supported read endpoint or device event channel needs to report the **same personal subscription counter shown by the official UI**: windows, used or remaining share, reset time, and plan or bucket. It also needs a minimal read grant authorized for the exact resource and standalone firmware, with registration, consent, refresh, and revocation. SIWC documents inference authorization, while the App Server documents `usedPercent` and `resetsAt` for its client. No reviewed source combines the two into a supported direct-device path.[2][3][17] With combined ChatGPT/Codex limits rolling out to Plus, Pro, and Business as announced for December 2026 (earlier for some accounts), use each account's actual counter rather than assumed windows.[22]

**Smallest supported alternative:** Use **ChatGPT → Settings → Usage** or the [Codex Usage Dashboard](https://chatgpt.com/codex/settings/usage) on a phone. It is a human interface, not a firmware feed.[22][23] The standalone ESP32 remains offline for quota. The Windows baseline can use the documented App Server only if a running host is acceptable.[17] The direct microcontroller examples in [quota options](QUOTA-OPTIONS.md) do not provide a supported contract; QuotaPuter needs a relay.

**Next step:** Ask OpenAI support for the public quota contract and a read grant for third-party ESP32-S3 firmware that reads the same counter as the account UI. Do not import tokens, impersonate clients, or probe with inference.[24] Compare direct device readings with the same account only after documentation and owner approval.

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
