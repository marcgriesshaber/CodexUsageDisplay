#!/usr/bin/env bash
# Resolve only an existing public GitHub repository, without changing its visibility.
set -eu
repo=${1:-}
if ! [[ $# == 1 && $repo =~ ^[A-Za-z0-9][A-Za-z0-9-]*/[A-Za-z0-9_.-]+$ && ${repo#*/} != . && ${repo#*/} != .. ]]; then
    printf '%s\n' 'Expected GitHub OWNER/REPO for OTA assets' >&2; exit 1
fi
public=$(gh api --hostname github.com "repos/$repo" --jq 'select(.visibility == "public" and .archived == false and .disabled == false) | .full_name')
if [[ ${public,,} != ${repo,,} ]]; then
    printf '%s\n' 'OTA needs a public, active asset repository. Set METER_OTA_ASSET_REPO; do not expose the source repository.' >&2; exit 1
fi
printf 'https://github.com/%s/releases/latest/download\n' "$public"
