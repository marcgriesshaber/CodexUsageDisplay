#!/usr/bin/env bash
# Parse the whole launcher before doing anything when piped into bash.
{
    set -eu
    expected='bca1992d63363d64e215ff707c822b93a71419b1d86fe0761f9e2a64637a62d4'
    raw='https://raw.githubusercontent.com/marcgriesshaber/CodexUsageDisplay'
    fail() { printf '%s\n' "$1" >&2; exit 1; }

    [[ $expected =~ ^[0-9a-f]{64}$ ]] || fail 'Installer bootstrap SHA256 has not been pinned.'
    command -v curl >/dev/null || fail 'curl is required. Install it and run this launcher again.'
    printf '%s\n' 'CodexMeter: checking for Python 3.10+...' >&2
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
    # Keep a commit with the pinned bytes available before merge and during raw-cache skew.
    for ref in main eb4f51d780465416cac59bc99497dac80379d2f7; do
        printf 'CodexMeter: downloading the installer (%s, up to 30 seconds)...\n' "$ref" >&2
        if status=$(curl -q --fail --silent --show-error --max-time 30 \
            --output "$bootstrap" --write-out '%{http_code}' "$raw/$ref/scripts/release-install.py") &&
            [[ $status == 200 ]] &&
            actual=$("$python" -I -c 'from pathlib import Path; from hashlib import sha256; import sys; print(sha256(Path(sys.argv[1]).read_bytes()).hexdigest())' "$bootstrap" </dev/null) &&
            [[ $actual == "$expected" ]]; then
            verified=true
            break
        fi
    done
    "$verified" || fail 'Could not download an installer bootstrap matching the pinned SHA256. Run the same command again; do not bypass the check.'
    printf '%s\n' 'CodexMeter: bootstrap verified; starting release setup...' >&2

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
