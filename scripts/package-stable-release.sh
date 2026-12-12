#!/usr/bin/env bash
# Owner-only stable release workflow. It never publishes.
set -euo pipefail

die() { printf '%s\n' "$*" >&2; exit 1; }
[[ $# == 4 || ( $# == 5 && ( $5 == --draft || $5 == --candidate ) ) ]] ||
    die 'Usage: bash scripts/package-stable-release.sh OWNER/REPO MAJOR.MINOR.PATCH PRIVATE_KEY NEW_OUTPUT_DIR [--draft|--candidate]'
repo=$1 tag=$2
[[ $repo =~ ^[A-Za-z0-9][A-Za-z0-9-]*/[A-Za-z0-9_.-]+$ ]] || die 'Expected GitHub OWNER/REPO'
[[ $tag =~ ^v?(0|[1-9][0-9]{0,5})\.(0|[1-9][0-9]{0,5})\.(0|[1-9][0-9]{0,5})$ ]] || die 'Expected a stable version tag'
[[ -f $3 ]] || die "Private key file not found: $3"
key=$(realpath -- "$3")
output_parent=$(cd -- "$(dirname -- "$4")" && pwd -P)
output="$output_parent/$(basename -- "$4")"
[[ -f $key && ! -e $output && ! -L $output ]] || die 'Expected an existing private key and a new output directory'
cd -- "$(dirname -- "$0")/.."
root=$(pwd -P)
[[ $key != "$root/"* ]] || die 'Keep the signing key outside the repository'
ota_url=$(bash scripts/ota-release-url.sh "${METER_OTA_ASSET_REPO-$repo}")

sha=$(git rev-parse --verify HEAD)
if [[ ${5:-} != --candidate ]]; then
    [[ $(git rev-parse --verify --quiet "refs/tags/$tag^{commit}") == "$sha" ]] || die 'Tag must point to local HEAD'
fi
require_remote_head() {
    [[ $(gh api --hostname github.com "repos/$repo/commits/refs%2Fheads%2Fmain" --jq .sha) == "$sha" &&
       $(gh api --hostname github.com "repos/$repo/commits/refs%2Ftags%2F$tag" --jq .sha) == "$sha" ]] ||
        die 'Remote main and the existing remote tag must point to the build commit'
    gh run list --repo "github.com/$repo" --workflow ci.yml --branch main \
        --commit "$sha" --event push --status success --limit 1 \
        --json headSha,conclusion --jq ". == [{\"headSha\":\"$sha\",\"conclusion\":\"success\"}]" | grep -qx true ||
        die 'Successful push CI on this exact main commit is required'
}
if [[ ${5:-} == --candidate ]]; then
    printf 'Local test candidate for %s at %s. Not a production release; upload disabled.\n' "$tag" "$sha"
else
    require_remote_head
fi

work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
mkdir -- "$work/src" "$work/assets"
# The container gets only committed source, release defaults, and the public key.
git archive "$sha" | tar -x -C "$work/src"
public_key="$work/src/firmware/ota-release-public.pem"
openssl pkey -in "$key" -pubout -outform DER -out "$work/signing-public.der"
openssl pkey -pubin -in "$public_key" -outform DER -out "$work/release-public.der"
cmp "$work/release-public.der" "$work/signing-public.der" ||
    die 'This key does not match the public key distributed for companion OTA'
profile="$work/src/firmware/.release-profile"
printf 'CONFIG_METER_OTA_RELEASE_URL="%s"\n' "$ota_url" > "$profile"
mount_source="$work/src"
docker_user=(--user "$(id -u):$(id -g)")
python=python3
if command -v cygpath >/dev/null; then
    mount_source=$(cygpath -am "$mount_source")
    docker_user=()
    python=python
fi
MSYS_NO_PATHCONV=1 docker run --rm "${docker_user[@]}" -e HOME=/tmp -e PROJECT_VERSION="${tag#v}" \
    --mount "type=bind,source=$mount_source,target=/src" -w /src/firmware \
    espressif/idf@sha256:a9231d0697ab8f7517cc072e93b7c83e04907bfbfba80b6440d7dbbf90665cf2 \
    bash -ec '
        idf.py -DIDF_TARGET=esp32s3 -DMETER_INCLUDE_LOCAL_CONFIG=OFF \
            "-DMETER_SDKCONFIG_PROFILE=sdkconfig.phone-setup;sdkconfig.ota-development;sdkconfig.stable;.release-profile" \
            -DMETER_OTA_PUBLIC_KEY=/src/firmware/ota-release-public.pem -DPROJECT_VER="$PROJECT_VERSION" build
    '
git show "$sha:firmware/dependencies.lock" | cmp - "$work/src/firmware/dependencies.lock"
grep -Fxq "CONFIG_METER_OTA_RELEASE_URL=\"$ota_url\"" "$work/src/firmware/sdkconfig"
grep -Fxq CONFIG_METER_OTA_ENABLED=y "$work/src/firmware/sdkconfig"
grep -Fxq CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y "$work/src/firmware/sdkconfig"
grep -Fxq CONFIG_METER_TRANSPORT_WIFI=y "$work/src/firmware/sdkconfig"
grep -Fxq CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC=y "$work/src/firmware/sdkconfig"
grep -Fxq '# CONFIG_MBEDTLS_HARDWARE_SHA is not set' "$work/src/firmware/sdkconfig"
if grep -Eq '^CONFIG_(BT_ENABLED|METER_WIFI_STANDALONE|SECURE_FLASH_ENC_ENABLED|SECURE_BOOT)=y$' "$work/src/firmware/sdkconfig"; then
    die 'Resolved companion firmware unexpectedly enables Bluetooth, standalone mode, or device provisioning'
fi

bundle="CodexUsageDisplay-$tag-USB-ota.zip"
"$python" "$work/src/scripts/package-display.py" --layout ota "$work/src/firmware/build" "$work/assets/$bundle"
"$python" -m zipfile -e "$work/assets/$bundle" "$work/usb"
"$python" "$work/usb/install-display.py" --port COM5
cp -- "$work/usb/codex_usage_meter.bin" "$work/assets/"
"$python" "$work/src/scripts/ota-manifest.py" sign --directory "$work/assets" --version "${tag#v}" --key "$key"
"$python" "$work/src/scripts/ota-manifest.py" verify --directory "$work/assets" --version "${tag#v}" \
    --key "$public_key"
GIT_DIR="$(git rev-parse --absolute-git-dir)" "$python" "$work/src/scripts/package-setup.py" "$work/setup" --commit "$sha"
mv -- "$work/setup/"CodexMeter-Setup.zip{,.sha256} "$work/assets/"
"$python" "$work/src/scripts/companion-manifest.py" "$tag" "$work/assets/CodexMeter-Setup.zip" "$work/assets/companion-manifest.json"
openssl dgst -sha256 -sign "$key" -out "$work/assets/companion-manifest.sig" "$work/assets/companion-manifest.json"
openssl dgst -sha256 -verify "$public_key" -signature "$work/assets/companion-manifest.sig" "$work/assets/companion-manifest.json"
(cd -- "$work/assets"; sha256sum -- "$bundle" > "$bundle.sha256"; sha256sum --check "$bundle.sha256" CodexMeter-Setup.zip.sha256)
"$python" -m zipfile -e "$work/assets/CodexMeter-Setup.zip" "$work/setup-check"
node "$work/setup-check/scripts/setup.mjs" --dry-run --flash-only --bundle "$work/assets/$bundle" \
    --sha256 "$(cut -d' ' -f1 "$work/assets/$bundle.sha256")"
assets=("$bundle" "$bundle.sha256" codex_usage_meter.bin ota-manifest.json ota-manifest.sig
        CodexMeter-Setup.zip CodexMeter-Setup.zip.sha256 companion-manifest.json companion-manifest.sig)
mkdir -- "$output"
for asset in "${assets[@]}"; do mv -- "$work/assets/$asset" "$output/"; done
printf '%s\n' "$sha" > "$output/SOURCE-COMMIT"
printf 'Verified release assets: %s\n' "$output"

if [[ ${5:-} == --draft ]]; then
    require_remote_head
    cd -- "$output"
    gh release create "$tag" "${assets[@]}" --repo "github.com/$repo" --verify-tag --draft \
        --prerelease=false --latest=false --generate-notes --title "${tag#v}" \
        --notes "Built from $sha. Upgrading from 1.0.0 requires one USB flash. Subsequent signed updates can be installed from Settings → Software update. Keep the USB bundle for recovery."
    expected=$(printf '%s\n' "${assets[@]}" | LC_ALL=C sort)
    actual=$(gh release view "$tag" --repo "github.com/$repo" --json isDraft,isPrerelease,assets \
        --jq 'select(.isDraft and (.isPrerelease | not)) | .assets[].name' | LC_ALL=C sort)
    [[ $actual == "$expected" ]] || die 'Draft readback did not match the expected assets and status'
fi
