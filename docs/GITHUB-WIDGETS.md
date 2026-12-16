# Read-only GitHub widgets

The companion uses `createGitHubWidgets(options)` from `src/github-widgets.mjs` for eleven additional pages alongside open PRs, review requests and assigned issues. [Connection instructions](COMPANION-SETUP.md#github-widgets).

```js
import { createGitHubWidgets } from './src/github-widgets.mjs';
const widgets = createGitHubWidgets({ env: {} }); // anonymous public data
const initial = widgets.snapshot('octocat', 'agom');
// Later calls return refreshed values without awaiting network activity.
const current = widgets.snapshot('octocat', 'agom');
widgets.snapshot('', ''); // clear and cancel
```

Pass the validated public login supplied by the existing GitHub connection. Usernames are revalidated defensively. Empty or invalid login clears all output. `pages` is a string of letters or an array of letters; unknown letters are ignored and duplicates removed. Only enabled letters appear in the returned map. Changing account or enabled selection cancels the previous generation and clears its cache. Snapshots and their fields are copies.

Every entry has `value` (12 ASCII characters maximum), `label` (26), `detail` (28), and `note` (28). Pipes and tildes are replaced. Optional `chart` contains at most 84 digits; optional `stale: true` identifies expired or failed-refresh data. Loading, permission, missing data, parse errors and unavailable features use explicit hints and `--`, never simulated production values. Long counts are clipped to the field width.

## Data by letter

| Letter | Source and meaning | Limits and unavailable states |
| --- | --- | --- |
| a | REST Actions runs: total workflow run count, active and failed states in latest 30 runs. | State counts describe the sample, not all runs. Disabled Actions or inaccessible runs show unavailable. |
| h | First 8 open repository PRs: current head check runs and combined commit status, conflicts, and submitted review count. | Passing requires at least one check or status; every returned check must finish successfully, neutrally or skipped and any statuses must succeed. Incomplete check lists never pass. Reviews count submissions, not distinct approvals or required-review compliance; at most 100 per PR. |
| m | First 8 open PRs, fetching individual PR details. | Ready requires `state: open`, `draft: false`, `mergeable: true` and REST `mergeable_state: clean`. Dirty, blocked, unstable, unknown and pending mergeability never pass. This verifies GitHub's current result; it is not a guarantee of later merge success. |
| n | Unread notifications for the selected public repository, including mention and review request counts. | Requires an explicit token with notification access and matching identity. First 100 threads only; no subject, title or private repository is displayed. No mark-as-read operation. |
| g | Anonymous GitHub public contribution calendar HTML GET. | Twelve completed Sunday-to-Saturday columns, seven chronological digits per column, oldest column first. Digits are GitHub activity levels 0–4. Current incomplete week is omitted. Fewer than 84 consecutive completed dates or an HTML format change shows unavailable. No token is sent to github.com. |
| c | Current and record contribution streak from that same public calendar. | UTC date boundaries; today may still be empty, so yesterday's active streak remains current. Record means longest streak in the returned calendar window, not lifetime. Requires today's cell. |
| t | Public account events for UTC today: commits listed in push events, opened PRs, created PR review events. | Explicit sample of latest 100 events, subject to GitHub event latency and retention. Counts are not account-wide totals. Push events without a commit list produce unavailable rather than an invented commit count. |
| o | Repository stars, forks, and subscriber count. | Star trend is the observed change since the preceding successful refresh in this provider's memory. First observation says another refresh is needed. No invented historical trend or disk history. |
| l | Latest stable published release, summed download counts of attached assets. | Excludes source archives, prereleases, and older releases. No release or missing asset data shows unavailable. |
| d | Open Dependabot alerts on the verified public repository. | Requires explicit token, matching account identity and appropriate security permission. Only severity counts are exposed: critical, high, medium, low. First 100 alerts; never titles, packages, identifiers or vulnerability descriptions. |
| x | Commits on the repository default branch since seven days ago, followed by commit statistics. | Added/deleted line sums for at most 20 commits. Repeated changes are counted per commit; this is not a net diff or account-wide contribution count. |

## Local configuration and privacy

Default repository selection requests the most recently pushed owned public nonfork from the first 100 repositories sorted by push time. No candidate produces unavailable. Set `METER_GITHUB_REPO=owner/name` to select another public repository. Overrides accept a validated owner and repository name only. The repository is always verified anonymously as public before accessing its widget endpoints. Overrides may select a public fork or another owner's public repository.

By default, the factory reads only `METER_GITHUB_REPO` and `METER_GITHUB_READ_TOKEN` from its `env` option (default `process.env`). It never reads CLI authentication files, invokes `gh`, or uses `GH_TOKEN`, `GITHUB_TOKEN`, or other ambient credentials. To stay anonymous regardless of the local environment, pass `env: {}`. Configure an optional token locally, outside source control and logs; no credential value is needed in chat or fixtures. The owner performs account login and token setup. Use minimal read permissions for the chosen public repository; Dependabot requires read access to alerts. Tokens receive no write requests.

The optional token is used only for GET `https://api.github.com/user` and, after identity and anonymous repository visibility checks, GET of the public repository's notifications or Dependabot alerts. Other requests from this provider are anonymous. No GraphQL or POST requests are used. Redirects fail closed. Responses are transiently parsed to count notifications and alert severity; no response body or credential is persisted, returned or logged.

## Refresh, deadlines and load

`snapshot` is synchronous and never waits on network activity. Refresh starts only when a caller requests an enabled widget whose cache has expired. There are no polling timers or background daemon. Default expiry is five minutes, configurable with `refreshMs` clamped to one minute through one hour. Repeated snapshots share an in-flight refresh. Shared repository, PR list, calendar and owner lookups are memoized per refresh. Widget requests are sequential, with at most 48 requests per refresh and 50 total requests per rolling local hour per provider, including aborted and failed requests. Keep one provider instance per companion process.

Each request has an eight-second deadline, configurable with `timeoutMs` clamped to 100–30000 ms, covering fetch and body parsing even if the implementation ignores abort. Response bodies are limited to 1 MiB. Cancellation aborts active requests and rejects late results by generation. Failed refreshes preserve the last successful value with a stale marker and an error hint. Selection changes discard cached data. Deadlines are the only timers and are unreferenced when supported.

HTTP 403/429 and exhausted rate-limit headers pause requests for at least one minute, honoring numeric Retry-After or reset timestamps up to one day. The local hourly budget also pauses requests. A permission-denied request may therefore delay other enabled widgets. Bounded samples and budget exhaustion are explicit limitations; the provider never silently labels a partial sample as a global total. No pagination or historical storage occurs. All eleven enabled widgets may exceed one refresh's request budget on busy repositories; later widgets then display a limit hint or retain stale values.

Options `fetchImpl`, `now`, `env`, `setTimeoutImpl`, and `clearTimeoutImpl` support isolated testing. No actual credentials or live GitHub access are required.

## Verification

Run `node test/github-widgets.test.mjs` or `node --test test/github-widgets.test.mjs`. Fixtures cover all eleven keys, anonymous request boundaries, synthetic explicit-token ownership checks, private repository rejection, invalid overrides and usernames, strict merge readiness, cache expiry, stale fallback, rate limits, disabled widget avoidance, cancellation races, deadline handling, malformed JSON and bounded bodies. Tests explicitly inject `env` and do not read real credentials. Hardware, UI layout, live account permissions and GitHub HTML/API compatibility remain unverified by these fixtures.
