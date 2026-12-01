#!/usr/bin/env bash
# Parse the whole launcher before doing anything when piped into bash.
{
    set -eu
    expected='2b89f1023185c03b03e1e67848335b643ddbabce400e4eb2a4281d89ca5dcf64'
    raw='https://raw.githubusercontent.com/marcgriesshaber/CodexUsageDisplay'
    fail() { printf '%s\n' "$1" >&2; exit 1; }

    [[ $expected =~ ^[0-9a-f]{64}$ ]] || fail 'Installer bootstrap SHA256 has not been pinned.'
    command -v curl >/dev/null || fail 'curl is required. Install it and run this launcher again.'
    python=''
    for candidate in python3 python; do
        if "$candidate" -I -c 'import sys; sys.exit(sys.version_info < (3, 10))' </dev/null 2>/dev/null; then
            python=$candidate
            break
        fi
    done
    [[ -n $python ]] || fail 'Python 3.10 or newer is required. Install it and run this launcher again.'

    tmp=$(mktemp -d "${TMPDIR:-/tmp}/codex-meter-install.XXXXXXXX")
    trap 'rm -rf -- "$tmp"' EXIT
    trap 'exit 130' INT
    trap 'exit 143' TERM
    bootstrap=$tmp/release-install.py
    verified=false
    # The feature ref also lets a reviewed launcher run before its bootstrap reaches main.
    for ref in main feature/release-picker; do
        if status=$(curl -q --fail --silent --show-error --max-time 30 \
            --output "$bootstrap" --write-out '%{http_code}' "$raw/$ref/scripts/release-install.py") &&
            [[ $status == 200 ]] &&
            actual=$("$python" -I -c 'from pathlib import Path; from hashlib import sha256; import sys; print(sha256(Path(sys.argv[1]).read_bytes()).hexdigest())' "$bootstrap" </dev/null) &&
            [[ $actual == "$expected" ]]; then
            verified=true
            break
        fi
    done
    "$verified" || fail 'Could not download an installer bootstrap matching the pinned SHA256.'

    # In bash -s the launcher itself occupies stdin; prompts need the terminal instead.
    if [[ -z ${BASH_SOURCE[0]:-} && ! -t 0 ]]; then
        if { exec 3</dev/tty; } 2>/dev/null; then
            "$python" -I "$bootstrap" "$@" <&3 3<&-
        else
            "$python" -I "$bootstrap" "$@" </dev/null
        fi
    else
        "$python" -I "$bootstrap" "$@"
    fi
}
