# Upgrading from CodexMeter to Glancivo

Glancivo is the new name for the same display and companion. Some download filenames and service labels still say CodexMeter or CodexUsageDisplay. Do not remove those files, reset the display or delete your accounts.

For source code, issues and the full release history, use [Glancivo](https://github.com/marcgriesshaber/Glancivo). The former address now points to a separate update mirror, not a redirect. If your Git clone uses the old address as `origin`, run `git remote set-url origin https://github.com/marcgriesshaber/Glancivo.git` before fetching or pushing.

## Existing installations

Version 1.4.1 adds a second update location. No intermediate update to 1.4.0 is required from 1.3.9. Starting with 1.4.2, the stable firmware checks Glancivo first. Launchers and the companion use Glancivo directly. The old name in signed manifests is an identifier, not a download address.

Update both the display and the companion before the old mirror is retired. Versions through 1.4.0 may no longer update automatically without it. Use the current Glancivo launcher for a companion-only update; follow [USB recovery](INSTALLATION.md) if the display cannot reach a supported feed.

1. Keep the companion computer awake and signed in on the same Wi-Fi. On an OTA-enabled display, open **Settings → System → Software update**. Confirm the offered update and leave power connected through restart.
2. Check the version on the display. A managed companion can catch up after the first authenticated request from the updated display. Check the running release at `http://127.0.0.1:8787/healthz` on the computer and confirm that fresh data and your existing widgets appear.
3. If the companion stays on the old version, use the [current launcher](GETTING-STARTED.md) on the same computer, as the same user. Select **Install the companion service only** and confirm the update, not a new display setup. Reload any open settings tabs. See [companion recovery](COMPANION-MIGRATION.md) for unmanaged installations.

## Release compatibility contract

- Build and sign once from the approved Glancivo commit. Fast-forward the legacy mirror to that commit, copy the same annotated tag and verify both drafts against the same signed files. Publish Glancivo first, then immediately publish the mirror. Verify both Latest feeds and exact-tag downloads anonymously. A stale but reachable mirror can prevent clients from seeing an update.
- Firmware can try the other production address when the configured feed is unavailable. It stages the image from the feed that provided the verified offer. A bad signature does not trigger a retry with a different source. Custom feeds do not join the migration.
- Keep `codex_usage_meter` as the firmware project, `codex_usage_meter.bin` as the image, `CodexMeter-Setup.zip` as the runtime and `CodexUsageDisplay-TAG-USB-ota.zip` as the USB filename. Keep the original signed repository identity, verification keys, service names, pairing storage, Wi-Fi settings and account directories. The new name is not a new trust root.
- **Do not move the release repository just because the bridge works.** The 1.4.0 companion rejects GitHub API redirects and same-site download redirects. An offline user could miss the bridge. Maintain the original distribution endpoints for those installs; if a new source repository is needed, keep the old repository serving the same signed releases and launchers. Never reuse the old path for unrelated content.
- Before changing distribution, check OTA, API, Raw and exact-tag downloads with both old and new clients, including an installation that skipped the bridge. Verify signed images on hardware, confirm boot, pairing and account retention, and exercise recovery and rollback.

For an isolated companion migration test, set `METER_TEST_CODEX_140_ZIP` to the official 1.4.0 setup ZIP and `METER_TEST_SETUP_ZIP` to the proposed package. Run `python3 test/companion-sync-test.py -v`. The test checks the predecessor digest before extraction, uses a local release fixture with a test signing key and synthetic pairing, and checks restart, rejection and rollback. It is not a physical OTA test.
