# Installer design and verification record

Historical comparison with `2d555028ec6f121206ee20c4b0cd2c7d9a17253b` (PR #23): fresh host, configured provider, one port available, and no retry. Counts include **selection menus**, even those confirmed with Enter. Touch actions and entering Wi-Fi details are still required and are not terminal menus. The old service flow used `--skip-flash`; the old USB flow used the launcher with no options.

| Default path | Windows before → after | macOS/Linux before → after |
| --- | ---: | ---: |
| Service only | 2 → **2** | 4 → **2** |
| New display and service on the same computer | 4 → **4** | 9 → **5** |

Flash confirmation covers the temporary tool download. Preparation and writing show progress. The device path skips LAN consent if a managed service is already running. Preparing the Windows Codex runtime still requires separate consent.

## Condensed transcripts

The old menu text below is translated. Runs used synthetic releases and provider/device responses. USB tool and port choices were also exercised with simulated ports. No physical flash or real login took place.

**Service only, before:** macOS/Linux first asked for channel and version. All platforms then asked for LAN consent and which display to connect or verify.

**Service only, after:**

```text
What would you like to set up? → Install the companion service only
Install the service under this user and listen on all IPv4 interfaces (TCP 8787)?
```

**New display, before on macOS/Linux:** channel, version, USB versus Wi-Fi, compatible board and recovery image, tool download, USB port, boot verification, LAN consent, and pairing. Windows omitted channel, version, USB versus Wi-Fi, boot verification, and the pairing menu.

**New display, after:**

```text
What would you like to set up? → Set up a new display
Install the service under this user and listen on all IPv4 interfaces (TCP 8787)?
New display setup clears saved Wi-Fi, pairing, and display settings. → Overwrite the firmware
Select the display's USB port
Did the display start after flashing? [macOS/Linux]
```

## Scope and reproduction

- `python test/release-launchers-test.py -v` runs both launchers over loopback, with real SHA-256 pins and a disposable key for signed fixture packages. It covers cancellation at startup and before LAN consent, package verification before a flash decision, missing or multiple ports, refresh, and selection again. Windows uses native console key events; POSIX uses a PTY. No install directory is created before LAN consent. After consent a lock file can remain; canceling at USB write consent leaves no service or active slot.
- `python test/release-install-test.py` checks default and Advanced modes, exact tags, separate install modes, and a firmware ZIP produced without hardware. `python test/companion-update-test.py` covers refusal, service manager errors, restart, and repeat installation. The isolated Node service answers over loopback; registration and providers are fixtures. `npm test` checks the display path and reuse of the running service, among other cases.
- At the time, a public install required a compatible release with signed companion files. No physical device, real provider account, or production service was used in this verification.

UX references (read only): [OpenClaw installer internals](https://docs.openclaw.ai/install/installer) and [Hermes Agent installation](https://hermes-agent.nousresearch.com/docs/getting-started/installation) informed the short entry point, stable default, explicit options, and progress with recovery steps.
