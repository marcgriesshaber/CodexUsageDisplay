# Standalone v1 delivery plan: USB, Wi-Fi, and OTA

**Historical standalone target, not a device release.** The flashable USB preview used a Windows companion. The separate protected development build implemented touchscreen Wi-Fi setup and signed OTA, but not device account login, refresh, or direct Codex quota. See the [acceptance audit](AC-AUDIT.md) for what each profile demonstrated and the [current companion guide](GETTING-STARTED.md) for shipping firmware.

## Initial installation and Wi-Fi

1. On Windows, extract the appropriate USB package and follow **its included instructions**. Newer previews support interactive port selection; older packages require `--port COM…`. Without `--flash` only validation runs. The protected package refuses writes.
2. The standalone design requires physical confirmation before opening a time-limited, randomly password-protected setup hotspot. A phone connects locally and supplies the 2.4 GHz network. ESP-IDF Unified Provisioning with Security 2 was preferred, pending phone and device verification. If unavailable, use touch entry rather than an unencrypted browser form.
3. Save new Wi-Fi settings only after connecting. Keep the old network on failure. Close setup on success or timeout, reconnect without a PC, and require physical confirmation to change networks. Account sign-in follows Gate 0 and is separate; never supply an OpenAI or GitHub token in Wi-Fi setup.

The optional `METER_WIFI_STANDALONE` development build runs standalone Wi-Fi instead of the host transport. **Settings → System → Wi-Fi** accepts an ASCII network name and passphrase for WPA2-compatible 2.4 GHz networks. It hides the password, saves only after reaching IPv4, and reconnects in the background. **Set up with phone** opens a three-minute protected hotspot for the **ESP SoftAP Provisioning** iOS app, not a browser portal. See [display controls and test limits](DISPLAY-UI.md) and [quota sources](QUOTA-OPTIONS.md).

Setup stays locked without encrypted storage and keys. The ordinary USB preview does not provision them and still needs the PC. Do not write the protected profile to an unprepared board; it needs a recovery path and explicit approval for irreversible steps.

## OTA: approved releases, not a build from every commit

`firmware/sdkconfig.ota-development` uses a 4 MiB factory app, two 4 MiB OTA slots, and `otadata`. NVS, PHY, and factory app addresses do not change; the unused SPIFFS partition is removed. With OTA enabled, the public key embedded, and a release URL configured, the app builds with HTTPS download, signature verification, and rollback. It confirms a pending boot after initializing NVS, display, and transport. Physical boot and rollback were not yet verified in this profile. An existing preview layout cannot be migrated over OTA. This profile does not change the regular build or partition table and was not approved for production flashing.

`scripts/ota-manifest.py` creates and verifies signed artifacts locally with Python 3.11+ and OpenSSL. A detached ECDSA P-256/SHA-256 signature binds the stable version, board ID, filename, image size, and SHA-256. Keep the private key outside the repo and artifacts; never publish development artifacts signed with a test key.

The target checks for the newest approved stable version in **Settings → System → Software update** or during periodic background discovery. v1 installs only after confirmation on the device. It verifies HTTPS, signature, board, version, length, and hash, writes the inactive slot, and only then reboots. Include both slots and `otadata` from the USB bootstrap onward. Confirm the new app after local UI, configuration, and network task self-tests. A temporary internet or Codex outage must not cause rollback. Failed boots return to the last working app. Keep USB recovery available, and get separate approval before any eFuse steps.

### Hosting and privacy

For public source, serve signed OTA files from GitHub Releases in the same repository without a device PAT or separate server. If source must be private, a separate public asset repository is an option. The owner must explicitly approve visibility and publication. Keep Wi-Fi and OpenAI secrets out of builds.

Private GitHub releases would require protecting and updating a GitHub read credential on the device, so they are not recommended. Signing local updates sent from a phone can keep files private but does not let the device fetch them itself. A permanently private release needs a separate decision.

## GitHub Actions

- PRs and `main`: pinned ESP-IDF build, Windows tests, simulator smoke, USB package checks, and rejection of corrupted images before writes. Do not upload transient screenshot artifacts as a CI requirement; this previously failed a passing job when the artifact quota ran out.
- Stable release: separately approved build, version checks, signing, USB ZIP, OTA image, and manifest. No signing or publishing credentials in PR jobs and no publishing from a PR. Copy only approved OTA files into the download channel.
- Before the first standalone release, verify phone setup and reconnect after power loss, USB bootstrap, valid OTA, rejection of wrong signature, board, and version, an interrupted download, failed-boot rollback, and USB recovery on real hardware. Track quota authentication and acceptance in the existing issues.

References: [ESP-IDF OTA](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32s3/api-reference/system/ota.html), [Unified Provisioning](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32s3/api-reference/provisioning/provisioning.html), and [GitHub release assets](https://docs.github.com/en/rest/releases/assets).
