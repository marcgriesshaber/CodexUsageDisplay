# Read-only GitHub widgets

[Connect from desktop or phone](COMPANION-SETUP.md#github-widgets). A connected **public profile** only follows a username. **Signed in** means GitHub verified the user; data is limited to repositories visible to both the account and its credential. Organization policies, app installation, SSO and per-endpoint permissions can further restrict results. Reconnect after changing access.

[Phone](assets/companion/github-phone-authenticated.png) · [Desktop](assets/companion/github-desktop-authenticated.png) (browser screenshots with example account data)

## Connection choices

- For provider-enforced read-only access, install a GitHub App on selected repositories with Device Flow enabled and only read access. Configure its public `METER_GITHUB_CLIENT_ID` in the companion process. No client secret goes to the display. Use only permissions needed by the selected pages: metadata, pull requests, issues, actions, checks, commit statuses, contents and optionally Dependabot alerts. Approve the correct app and code on GitHub. Device credentials stay in memory; reconnect after restart and confirm a new code at expiry. A classic OAuth app without scopes does not unlock private repositories.
- Otherwise, if configured, the companion uses `METER_GITHUB_READ_TOKEN` from its environment. Keep it outside source control, support logs and the browser. Restrict its repositories and permissions. Some endpoints such as notifications may be unsupported for a particular credential type; missing permissions do not authorize any escalation.
- Otherwise, **Connect GitHub** uses the active GitHub CLI session on the companion computer. This credential may already hold broader permissions. The companion does not request or exercise write access. If `gh` is missing the editor links to [GitHub CLI installation](https://cli.github.com/). If signed out, run `gh auth login` on the computer. Choose **Try again**. No username fallback or centrally registered app is required. Only a successful account and data check adds a pending widget.

Existing saved usernames are not silently upgraded. The connection file contains only login and optional mode, not a credential. CLI and configured-token connections recheck the same identity on restart. Disconnect stops this companion connection, not the underlying CLI login or app installation. To revoke access at the provider, use GitHub settings.

## What the pages count

| Pages | Coverage |
| --- | --- |
| Pull requests, review requests, assigned issues | Open items across visible repositories, not just the selected project. The display gets counts and latest item numbers. Signed-in searches omit project names. |
| Notifications | Up to 100 unread threads across repositories, with mention and review counts. Never marks them read. |
| Contribution graph, coding streak | Twelve complete Sunday–Saturday weeks, contribution levels 0–4. Streak record within the available calendar, not lifetime. GitHub controls private contribution visibility. Public mode reads anonymous calendar HTML. |
| Today | GitHub commit search counts indexed commits by author across visible repositories for the companion's local day. Opened and merged PRs and reviews come from the latest 100 account events for that same day. Indexing and events may lag. |
| Actions | Total workflow runs and active/failed states from the latest 30. |
| PR health, merge ready | First eight open PRs; passing checks and statuses, conflicts and reviews (up to 100 each). Only non-drafts explicitly reported mergeable and clean count as ready. No approval or merge operation. |
| Repository stats | Stars, forks and subscribers. Trend compares successive samples in memory. |
| Latest release | Sum of attached asset downloads on the latest stable release. A missing or hidden release shows “No visible release”. |
| Dependabot | Severity counts from up to 100 open alerts. Disabled alerts and denied access have separate messages. |
| Code changes | Additions and deletions in at most 20 default-branch commits from the last seven days. |

The last six rows use **one repository**. Set `METER_GITHUB_REPO=owner/name` in the companion environment to pin it. Otherwise the companion chooses the first non-fork among up to 100 recently pushed repositories (owned public repositories in anonymous mode; also collaborator and organization projects when signed in). This setting does not restrict personal searches.

## Data handling

GitHub REST data requests use GET, with redirects disabled. The signed-in calendar uses a fixed GraphQL **query** sent by POST, never a mutation. Other POSTs are limited to device authorization. The GitHub token stays on the computer. All paired displays share the connection. Use a trusted network and trusted paired devices. Authenticated GitHub and widget response headers and pending device codes use AES-256-GCM with per-request, per-header keys derived from the pairing secret, plus the settings MAC. Other LAN traffic is not covered by this encryption. Update both companion and firmware.

The core searches refresh about every five minutes. Extra pages refresh on demand, sharing lookups. The local limits for extra widgets are 48 requests per refresh and 50 per hour in public mode, 128 and 4,000 respectively when signed in. Provider limits take precedence. Errors may show `--` or a marked cached result. Switching credentials cancels previous lookups. No network request is awaited on the display polling path.

## Verification

Run `node --test test/github*.test.mjs test/private-github-wire.test.mjs`. For cross-language checks compile `firmware/host_tests/private_header_test.c` with `-Ifirmware/main -lmbedcrypto` and set `METER_PRIVATE_DECODER` to the executable. Tests use synthetic accounts and verify ciphertext, tamper rejection and separation from anonymous access. Actual app grants and device tests are separate.
