#!/usr/bin/env bash
# Owner-only stable release workflow. It never publishes.
set -euo pipefail

die() { printf '%s\n' "$*" >&2; exit 1; }
[[ $# == 4 || ( $# == 5 && $5 == --draft ) ]] ||
    die 'Usage: bash scripts/package-stable-release.sh OWNER/REPO vMAJOR.MINOR.PATCH PRIVATE_KEY NEW_OUTPUT_DIR [--draft]'
repo=$1 tag=$2
[[ $repo =~ ^[A-Za-z0-9][A-Za-z0-9-]*/[A-Za-z0-9_.-]+$ ]] || die 'Expected GitHub OWNER/REPO'
[[ $tag =~ ^v(0|[1-9][0-9]{0,5})\.(0|[1-9][0-9]{0,5})\.(0|[1-9][0-9]{0,5})$ ]] || die 'Expected a stable version tag'
key=$(realpath -e -- "$3")
output=$(realpath -m -- "$4")
[[ -f $key && ! -e $output && ! -L $output ]] || die 'Expected an existing private key and a new output directory'
cd -- "$(dirname -- "$0")/.."
root=$(pwd -P)
[[ $key != "$root/"* ]] || die 'Keep the signing key outside the repository'

sha=$(git rev-parse --verify HEAD)
[[ $(git rev-parse --verify --quiet "refs/tags/$tag^{commit}") == "$sha" ]] || die 'Tag must point to local HEAD'
require_remote_head() {
    [[ $(gh api --hostname github.com "repos/$repo/commits/refs%2Fheads%2Fmain" --jq .sha) == "$sha" &&
       $(gh api --hostname github.com "repos/$repo/commits/refs%2Ftags%2F$tag" --jq .sha) == "$sha" ]] ||
        die 'Remote main and the existing remote tag must point to the build commit'
    gh run list --repo "github.com/$repo" --workflow ci.yml --branch main \
        --commit "$sha" --event push --status success --limit 1 \
        --json headSha,conclusion --jq ". == [{\"headSha\":\"$sha\",\"conclusion\":\"success\"}]" | grep -qx true ||
        die 'Successful push CI on this exact main commit is required'
}
require_remote_head

work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
mkdir -- "$work/src" "$work/assets"
# The container gets only committed source, release defaults, and the public key.
git archive "$sha" | tar -x -C "$work/src"
openssl pkey -in "$key" -pubout -out "$work/src/firmware/.release-public.pem"
profile="$work/src/firmware/.release-profile"
cp -- "$work/src/firmware/sdkconfig.ota-development" "$profile"
printf '\nCONFIG_METER_OTA_ENABLED=y\nCONFIG_METER_OTA_RELEASE_URL="https://github.com/%s/releases/latest/download"\n' "$repo" >> "$profile"
docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp -e PROJECT_VERSION="${tag#v}" \
    -v "$work/src:/src" -w /src/firmware \
    espressif/idf@sha256:a9231d0697ab8f7517cc072e93b7c83e04907bfbfba80b6440d7dbbf90665cf2 \
    bash -ec '
        options=(-DMETER_INCLUDE_LOCAL_CONFIG=OFF -DMETER_SDKCONFIG_PROFILE=.release-profile
                 -DMETER_OTA_PUBLIC_KEY=/src/firmware/.release-public.pem -DPROJECT_VER="$PROJECT_VERSION")
        idf.py "${options[@]}" set-target esp32s3
        idf.py "${options[@]}" build
    '
git show "$sha:firmware/dependencies.lock" | cmp - "$work/src/firmware/dependencies.lock"
grep -Fxq 'CONFIG_METER_OTA_ENABLED=y' "$work/src/firmware/sdkconfig"
grep -Fxq "CONFIG_METER_OTA_RELEASE_URL=\"https://github.com/$repo/releases/latest/download\"" "$work/src/firmware/sdkconfig"

bundle="CodexUsageDisplay-$tag-USB.zip"
python3 "$work/src/scripts/package-display.py" --layout ota "$work/src/firmware/build" "$work/assets/$bundle"
python3 -m zipfile -e "$work/assets/$bundle" "$work/usb"
python3 "$work/usb/install-display.py" --port COM5
cp -- "$work/usb/codex_usage_meter.bin" "$work/assets/"
python3 "$work/src/scripts/ota-manifest.py" sign --directory "$work/assets" --version "${tag#v}" --key "$key"
python3 "$work/src/scripts/ota-manifest.py" verify --directory "$work/assets" --version "${tag#v}" \
    --key "$work/src/firmware/.release-public.pem"
(cd -- "$work/assets"; sha256sum -- "$bundle" > "$bundle.sha256")
assets=("$bundle" "$bundle.sha256" codex_usage_meter.bin ota-manifest.json ota-manifest.sig)
mkdir -- "$output"
for asset in "${assets[@]}"; do mv -- "$work/assets/$asset" "$output/"; done
printf 'Verified release assets: %s\n' "$output"

if [[ ${5:-} == --draft ]]; then
    require_remote_head
    cd -- "$output"
    gh release create "$tag" "${assets[@]}" --repo "github.com/$repo" --verify-tag --draft \
        --prerelease=false --generate-notes --title "CodexUsageDisplay $tag" \
        --notes "Stable candidate built from $sha. Do not publish before review and physical-board acceptance."
    expected=$(printf '%s\n' "${assets[@]}" | LC_ALL=C sort)
    actual=$(gh release view "$tag" --repo "github.com/$repo" --json isDraft,isPrerelease,assets \
        --jq 'select(.isDraft and (.isPrerelease | not)) | .assets[].name' | LC_ALL=C sort)
    [[ $actual == "$expected" ]] || die 'Draft readback did not match the expected assets and status'
fi
