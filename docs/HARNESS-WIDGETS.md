# Harness widgets

The companion includes `src/harness-widgets.mjs` for ten additional Harness pages alongside usage rings and bars. The same module contains the optional [metadata event helper](#metadata-event-setup).

```js
import { createHarnessWidgets } from './harness-widgets.mjs';
const widgets = createHarnessWidgets({ stateDirectory });
await widgets.ready; // optional startup load; snapshot itself is synchronous
const result = widgets.snapshot({
  accounts: state.accounts,
  snapshot: state.snapshot,
  claude: currentClaude(claude),
}, 'BFHRPMCTAS');
// During orderly shutdown:
await widgets.flush();
```

Create one instance per companion, shared by paired panels. Call snapshot about every five seconds; pages is a string of enabled letters. Unknown letters are ignored. Repeated calls with the same capturedAt do not add measurements. No account files, credentials, transcripts, processes, network services, or home directories are discovered. Tests use synthetic inputs and temporary directories only.

Each output has value (12 characters), label (26), detail (28), note (28), optional stale, and optional chart. Text is printable ASCII without pipe or tilde. Missing or stale input yields Unavailable and stale:true; missing observation history yields Collecting. Freshness requires status `ok`, a nonfuture capture within ten minutes, a valid 0–100 usedPercent and an unexpired primary reset. `staleAfterMs` can override freshness. Quota calculations use `usage.preferred.primary`; snapshot is a fallback when accounts is empty. The first fresh source supplies the main widgets; accounts precede Claude. Labels use ordinal Codex identities rather than exposing account names.

| Letter | Meaning |
| --- | --- |
| B | Observed increase in primary quota percentage points per hour, over the current continuous observation segment. Requires at least one minute. Zero is measured, not inferred. |
| F | Remaining quota divided by B, compared with time until reset. Shows exhaustion duration, Reset first, Exhausted, or Collecting. Assumes observed pace continues; never predicts monetary cost. |
| H | Seven UTC dates, oldest first through today. Each digit encodes observed positive quota changes for that date in 10 percentage point bands, capped at 9. Requires an observed interval on every date. Partial days and gaps remain partial totals. |
| R | Remaining duration to primary reset, rounded for display. |
| P | Actual used percent versus linear elapsed-window target derived from duration and reset. This is a budget target, not a measured burn forecast. |
| M | Each source's primary remaining percentage, cycling every five seconds by wall clock. Does not sum independent quotas. Up to 32 Codex accounts plus Claude. Missing sources retain their slot. |
| C | First fresh Codex and Claude primary remaining percentages. Independent quotas and possibly different durations; percentages do not imply equal capacity. Both providers required. |
| T | Observed quota activity in the trailing 84 two-hour UTC buckets, chronological/day-major, twelve buckets per 24-hour row. The last bucket is current and partial; rows are rolling 24-hour spans, not necessarily midnight aligned. Digits encode 10 percentage point bands, capped at 9. Requires observations in all 84 buckets. This is quota activity, not keystrokes, tokens or process CPU. |
| A | Latest reported session states: Needs input takes priority, then Working, then Finished. |
| S | Count of recent reported sessions in working or needs_input state. A reported finished session provides evidence for a real zero. No reports means unavailable. |

Only short consecutive observation intervals contribute quota deltas, attributed to the capture's ending bucket. Reset changes, counter decreases, or capture gaps longer than freshness restart rate collection; they never create a negative or reset-sized usage increment. Unknown intervals are excluded. History charts omit output until their coverage requirement is met; zero digits then mean observed totals below 10 points, not necessarily no activity. H does not assert complete daily coverage. T requires bucket coverage, not continuous sampling within each bucket.

History is separated by SHA-256 of provider, supplied account identity, profile ID, primary limit ID and window duration. Raw identities are not persisted. Hashes are pseudonymous, not encryption. A Codex identity requires usage.account.email. Claude's current provider shape has no identity, so its historical metrics remain Collecting unless the caller supplies `claudeIdentity`, a stable owner-specific identifier. Change that identifier immediately on owner changes; never reuse it across accounts. Instantaneous Claude metrics work without this option.

The bounded `harness-widgets.json` contains at most 32 identities, seven days of two-hour aggregate bins (84 each), quota baselines, reset seconds and capture timestamps. It contains no prompts, responses, tokens, labels or credentials. Entries older than seven days expire. Loading and saving use asynchronous bounded reads (128 KiB maximum), atomic mode-0600 writes, and a 30-second write throttle. The synchronous snapshot does no filesystem I/O. `ready` resolves after initial load; `flush()` drains pending I/O and saves current aggregates. Before ready, history collects only after loading; instantaneous widgets still work. State directory is optional for in-memory operation. Corrupt history is discarded with a storage warning. Missing/unwritable storage does not prevent instantaneous metrics. Use a single writer per directory.

## Metadata event setup

No session transcripts are read. Configure the coding tool or trusted local wrapper to report actual lifecycle transitions with the runnable helper already in the module:

```sh
node src/harness-widgets.mjs /path/to/companion-state opaque-session-id working
node src/harness-widgets.mjs /path/to/companion-state opaque-session-id needs_input
node src/harness-widgets.mjs /path/to/companion-state opaque-session-id finished
```

Call working when execution begins, needs_input only when the agent actually waits for input, and finished on completion. Send the current state as a heartbeat at least every five minutes for long sessions. Use an opaque random session ID, never a prompt, path, token, or account credential. The CLI accepts these three arguments only and retains a hash of the ID, state, and timestamp. Serialize helper invocations: concurrent CLI writers can overwrite each other's updates. The helper is an explicit integration hook; it does not automatically install tool-specific hook configuration or infer state from running processes.

The daemon reads `harness-events.json` asynchronously at most once per five seconds; updates appear on a subsequent snapshot. The file holds at most 128 latest per-session reports and rejects reports older than 24 hours or in the future. A/S expire reports after 30 minutes (`sessionTtlMs` override), so terminated wrappers cannot leave sessions active forever. Expired finished reports also become unavailable. In-process integrations can instead call `widgets.recordEvent({sessionId, type, at})`; it returns false for invalid metadata, ignores other fields, and stores no user content. These in-process events are not persisted. Both integration paths must report real tool transitions, not fabricated activity.

Verification: `node --test test/harness-widgets.test.mjs` (or `node test/harness-widgets.test.mjs` when the environment cannot launch isolated test workers). No firmware or hardware acceptance is claimed.
