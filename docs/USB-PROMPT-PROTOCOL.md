# Guided USB prompt pipe

`setup.mjs` owns the terminal. Use `install-display.py --archive … --sha256 … --flash --stdio-prompts --structured-prompts` together. The worker emits one JSON object per stdout line with `type: "prompt"`, `step`, and `question`. Diagnostics and progress go to stderr. Node replies with one value plus LF on the worker's stdin; EOF is not a blank response.

| `step` | Additional fields | Reply |
| --- | --- | --- |
| `install` | `question` names the pinned `esptool` package | blank to cancel (default), `INSTALL` to opt in |
| `port-selection` | `refresh`, `detect`, `manual` booleans; `choices` objects contain `device`, `description`, `kind`, `selectable`, `new`, and `answer` (1-based decimal string or `null` for unavailable ports) | blank to cancel (default), `R` to rescan, `D` to start unplug/replug guidance, `M` for manual COM entry, or a displayed `answer` |
| `detect-port` | — | `Z` to go back (default), blank to affirm the display is unplugged and start detection |
| `manual-port` | — | single COM device name; blank to cancel |

Node only offers the actions advertised by the worker. The worker resolves answers against the displayed snapshot and rescans only on the explicit retry or detection paths. Keep the two scripts in the same setup ZIP; `--stdio-prompts` alone retains the older text protocol.
