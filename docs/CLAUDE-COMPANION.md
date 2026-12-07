# Connect Claude Code

Sign in to your local Claude Code CLI as the same operating system user who runs the companion. You do not need a status line, a second login, or an API key. The companion supports the **2.1 CLI series from 2.1.337 onward** with a `claude.ai` login and the read-only `get_usage` control request. Older or unrecognized versions do not provide quota. The companion does not update Claude Code.

The companion starts a fresh CLI process with no model prompt, session recording, tools, or configured MCP servers. It sends only `initialize` and `get_usage` (`skip_behaviors: true`, no transcript parsing). It compares the CLI account with `claude auth status` before and after the read. The account information is used only for that in-memory comparison; it is not exposed in the API, display, or logs. If identity does not match, no window is available, or the read fails, the display shows no quota. It detects account changes on the next poll and shows data again after a valid reading.

`rate_limits.five_hour` and `seven_day` report the **used** share (`utilization`, 0–100) and an optional ISO reset time. The display shows the remaining share and time until reset. A missing window is not 0%. Older status line entry points are silent compatibility stubs and do not affect readings. The companion does not reuse old hook files or data from earlier service sessions and does not change custom status lines.

References: [Anthropic's CLI reference](https://code.claude.com/docs/en/cli-reference) and the experimental `SDKControlGetUsageRequest`/`SDKControlGetUsageResponse` interface in the [official Agent SDK 0.3.337](https://www.npmjs.com/package/@anthropic-ai/claude-agent-sdk/v/0.3.337). The companion does not infer a quota from incompatible responses. Protocol tests used the real CLI without an account or network; quota and account-switch tests used synthetic accounts.

**Simulator examples (synthetic data):** [Claude](assets/companion/claude.png), [both windows and their reset times](assets/companion/claude-details.png), and [Codex](assets/companion/codex.png).
