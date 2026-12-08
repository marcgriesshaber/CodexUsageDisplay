# Releases and public visibility

## Before changing visibility

- **Review secrets and private content separately.** `gitleaks git --redact=100 --log-opts='--all'` covers locally available refs. Also review GitHub issues, comments, reviews, Actions logs, and artifacts. A visibility change exposes more than the current source tree. Revoke exposed credentials and investigate affected history. A passing scan is not a guarantee.
- Keep Wi-Fi details, `auth.json`, API and GitHub tokens, unredacted serial logs, and private OTA keys out of Git. Build from a clean checkout without local SDK configuration. The public verification key can be committed; the private signing key cannot.
- Review third-party attribution, binary licensing, images, names, and trademarks before publication. The owner approves visibility and release. Recheck branch protection and secret scanning after changing visibility.

## Release review checklist

- Confirm CI passed for the exact release commit. Keep GitHub Actions pinned to full commit SHAs and review automated dependency updates as normal pull requests.
- Check GitHub [security settings](https://github.com/marcgriesshaber/CodexUsageDisplay/settings/security_analysis) for private vulnerability reporting, secret scanning with push protection, and Dependabot alerts. Use the private channel in [SECURITY.md](../SECURITY.md) for sensitive findings.
- Inspect the binary's exact locked components. Include the applicable license and copyright notices with distributed binaries, not just repository links. Use the [third-party notices](../THIRD_PARTY_NOTICES.md) as a starting point and keep the original MIT attribution.

## Companion setup asset

The setup ZIP is a **separate** release asset, not USB firmware or an OTA package. Build from a clean checkout of the reviewed tag after CI passes on that commit. Packaging requires Git and Python 3.10+; verification also needs `shasum`, Gitleaks, Node.js 20+, and the [host prerequisites](COMPANION-SETUP.md).

```bash
set -e
work=$(mktemp -d)
python3 scripts/package-setup.py "$work/first"
python3 scripts/package-setup.py "$work/second"
cmp "$work/first/CodexMeter-Setup.zip" "$work/second/CodexMeter-Setup.zip"
cmp "$work/first/CodexMeter-Setup.zip.sha256" "$work/second/CodexMeter-Setup.zip.sha256"
(
  cd "$work/first"
  shasum -a 256 -c CodexMeter-Setup.zip.sha256
  python3 -m zipfile -l CodexMeter-Setup.zip
  python3 -m zipfile -e CodexMeter-Setup.zip "$work/extracted"
)
gitleaks dir --redact=100 "$work/extracted"
(
  cd "$work/extracted"
  node scripts/setup.mjs --dry-run
  node scripts/setup.mjs --dry-run --skip-flash
)
```

The helper reads only allowlisted regular files from Git `HEAD`. It does not collect local changes, keys, configuration, sign-in state, dependency caches, or build outputs. Review the selected files for accidentally committed secrets. The ZIP must contain `scripts/setup.mjs` directly under `scripts/`. Update the allowlist when setup or the companion needs a new runtime file. Read the service check's output: `--dry-run` can exit 0 even if a prerequisite is missing. It proves neither flashing, account access, service installation, nor pairing.

The helper does not upload anything. After approval, attach the unchanged `CodexMeter-Setup.zip` and `CodexMeter-Setup.zip.sha256` from `"$work/first"` to the same draft. For a stable release, also attach the [signed companion manifest](COMPANION-RELEASE.md). Mark stable releases as **Latest** and previews as **Pre-release**, never **Latest**. The USB preview workflow attaches both setup files automatically. After publication, download the assets anonymously, verify checksums, and include the [installation guide](GETTING-STARTED.md) in the release notes. The setup asset does not approve hardware or make protected standalone packages flashable.

The launcher prefers `CodexUsageDisplay-TAG-USB-ota.zip` and still supports `USB-baseline.zip` and `USB-preview.zip` for older releases. Confirm that GitHub exposes SHA-256 digests for the required assets in its metadata. The `.sha256` file is for manual downloads.

## Versioned USB preview (no OTA)

1. After review and merge, wait for the `CI` workflow to pass on the exact `main` commit. Create an annotated prerelease tag on that commit, such as `v0.1.0-beta.1`. Never move tags to later commits.
2. Under **Actions → Versioned USB preview → Run workflow**, select `main` and enter the existing tag. The default run checks CI on that commit, the embedded version, USB installer, and checksum. It prints the checksum in the run summary and uploads nothing.
3. Run again with **Create a GitHub draft**. Before upload the workflow checks that the tag and `main` still point at the built commit. It creates an unpublished draft with the USB ZIP, checksum, and generated notes. It does not mark previews as the latest stable release.
4. Before **Publish release**, verify changes, limits, board compatibility, installation and recovery instructions, license notices, and checksums. Publish manually only after separate approval and a USB test on the target device. This is host-dependent preview firmware, not a production or OTA release.

An authorized maintainer can check a draft with `--draft --version TAG --dry-run --flash-only` in the [release launcher](GETTING-STARTED.md). A public launcher cannot install draft assets.

For a signed stable draft, the maintainer can also test the existing companion's migration with `--draft --version TAG --update-companion` in an interactive terminal. Only the exact authenticated draft is eligible; background updates never use drafts or inherit GitHub credentials. Test USB separately with `--draft --version TAG --flash-only`. Obtain the launcher from the reviewed source containing the matching public key and keep the draft out of Latest until physical acceptance.

## Stable releases with signed OTA

The preview pipeline intentionally rejects stable tags. `scripts/package-stable-release.sh` verifies the stable tag against `main` and checks successful CI on the same commit. It builds companion firmware with OTA slots and rollback, creates the USB and companion packages, and signs both manifests locally. Include `companion-manifest.json` and `companion-manifest.sig` with the unchanged setup ZIP. The public verification key is in the repository. Secure its matching private key outside the checkout and use it for subsequent releases. Rotating that key requires a USB update for existing devices. `--draft` creates an unpublished GitHub draft; without it assets stay local.

```bash
bash scripts/package-stable-release.sh OWNER/REPO 1.1.0 /secure/ota-signing.pem /path/to/new-output-dir --draft
```

The script requires a public, active OTA target. Without an explicit target it checks the source repository and stops if it is private. The tag, CI, and optional draft stay in the source repository. If using a separate asset repository, after approval put only `ota-manifest.json`, `ota-manifest.sig`, and `codex_usage_meter.bin` unchanged in its stable release. Mark it latest and verify all three downloads anonymously. The script does not publish or change visibility.

For recovery preparation or hardware testing before merge/tagging, use `--candidate` instead of `--draft`. It packages the exact local committed tree, verifies that the local signer matches the committed public key, and never contacts the GitHub write API. It does not satisfy the production CI, tag, or hardware checks. Do not upload candidate signatures to the stable feed. `SOURCE-COMMIT` in the output records the snapshot; it is not a public release asset. Operate the signing host with a private key directory and input permissions limited to the signing account. Keep the key and a recoverable offline copy outside Git and CI. Release operators use the same signer for both manifests; no end user needs a private key to install or update.

The USB package boots the included factory-slot firmware and preserves NVS with Wi-Fi and pairing settings. Use it for the one-time 1.0.0 migration or USB recovery. The separately built protected standalone variant has a different layout and its own [provisioning process](PROVISIONING.md).

Before approval, test USB migration, signed OTA, interruption, rollback, and USB recovery on a production board. Then publish the draft as the latest stable release. Installed firmware fetches the three OTA files from `releases/latest/download` without a GitHub token. Verify all three anonymously after publishing, and verify the downloaded app image with `scripts/ota-manifest.py verify` and the public key from the release tag.
