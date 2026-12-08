# Update or migrate the companion

## Run the signed release installer

Use an interactive terminal under the account that owns the companion, without `sudo`. You need Python 3.10+, Node.js 20+, and a published **signed** companion release:

```bash
curl -fsSL https://raw.githubusercontent.com/marcgriesshaber/CodexUsageDisplay/main/install.sh | bash -s -- --skip-flash
```

```powershell
& ([scriptblock]::Create((irm https://raw.githubusercontent.com/marcgriesshaber/CodexUsageDisplay/main/install.ps1))) --skip-flash
```

For an explicit update of a managed companion, replace `--skip-flash` with `--update-companion`. Without a tag the updater uses `releases/latest`, without falling back to an older release. With `--version TAG` it checks that exact release. Adding `--dry-run` verifies and extracts the package but does not install or health-check the service. Updating the companion does not flash, pair or prompt for provider credentials.

## First transition to version synchronization

### Upgrade from 1.2.3 across the signing-key change

Version `1.2.4` introduces a new production signing key. An already-installed `1.2.3` display cannot accept it over Wi-Fi. Starting with the published, signed `1.2.4` release, run these steps **in this order**:

1. On the existing companion host, run the **current** launcher from the top of this page, substituting `--update-companion --version 1.2.4`. Do not reuse a previously downloaded launcher or run the old installed updater. On Windows, use the same Windows account and accept the native service registration prompt. The update preserves paired devices and account data. Skip this step if you are deliberately starting with no companion installation, and install the companion normally instead.
2. Connect the display by USB and run the current launcher with `--flash-only --version 1.2.4`. Confirm the correct Waveshare model and USB port. The shipped OTA-layout USB installer preserves Wi-Fi and pairing settings; do **not** factory reset or erase the whole flash. During this USB update, the factory app is selected. If the device is not using the regular companion OTA layout, follow its own recovery guide instead.
3. Wait for reboot, check `1.2.4` in the display's **Settings → System**, and confirm fresh usage arrives from the new companion. The companion's local `/healthz` should also report `1.2.4`. Subsequent updates can use the normal Wi-Fi update flow.

The current launcher verifies only the old key for historic versions before `1.2.4`, and only the new key for `1.2.4` and newer. It does not retry with a different key if a signature is rejected. No end user needs a signing key. If recovery is needed, keep the known-good signed `1.2.3` USB bundle and its checksum; reinstalling that firmware restores trust in the old key and does **not** complete the rotation.

### Managed companion and automatic updates

Run the signed companion update once to move an existing managed installation to a release that supports synchronization. **Windows:** run it from your usual account and approve the administrator prompt. The installer checks the exact existing sign-in task, disables it during migration and removes it after the new native service passes its version check. Pairing and account files stay in place. If migration fails, it attempts to restore the predecessor; allow administrator approval if Windows asks to remove an incomplete service. **Linux and macOS:** their native user manager definitions stay in place.

If an earlier Windows migration left a process holding TCP `8787`, the installer only stops it when it can verify that the process belongs to the old sign-in task. If it reports an unverified process, save your work, sign out of Windows (locking the screen is not enough), sign back in to the same account and retry the companion update. Do not remove the task, reset pairing, or reflash the display to retry a companion-only migration.

After both the display and companion support synchronization, update the display as usual. On its first authenticated Wi-Fi contact after a confirmed boot, the companion looks up the **exact reported stable tag**, not GitHub Latest. It verifies the signature and archive, starts the matching version, and keeps it only after `/healthz` confirms that version and a listening Wi-Fi transport. On failure it keeps or restores the previous companion. An offline host catches up when it runs and the display reconnects. A missing or unsigned package does not stop the current service. Older/preview firmware or a display rolled back to an older release will not downgrade the companion. For multiple displays sharing a host, keep their firmware versions aligned.

If the Python runtime used at install time was moved or removed, install Python again and rerun `--update-companion --version TAG` with the active companion’s exact tag to refresh its Python path. Check `/healthz` on the host to see the running version, not just the registered service status.

## Existing 1.1.1 service: no automatic takeover

If a service responds on port 8787 but no signed install state exists, the installer stops before making **any persistent writes**. A valid signature is not permission to replace a running service. The old service, runtime directory, and pairing identity remain unchanged. Without a signed successor, **keep using 1.1.1**. After explicit approval and once a specific signed release exists:

1. Run the command above with `--skip-flash --dry-run --version TAG`. This must succeed before you touch the old service. Keep the old runtime directory, and work as the same operating system user. No new login, token copying, re-pairing, or USB action is required. Check that the existing service belongs to CodexMeter and to your user. If it uses custom data paths, `METER_STATE_DIR`, a different port or transport, or extra startup options, **do not migrate with the defaults**; ensure the new service uses the same settings. Do not stop an unrelated process on 8787.
2. Save the existing service definition to a recoverable file in your private home directory and make sure it is readable. Use the original installer to remove only the old registration, **not** the runtime directory, `host.json`, or the account directory. For standard installations:

   - **Linux:** `unit="${XDG_CONFIG_HOME:-$HOME/.config}/systemd/user/codex-meter-host.service"; backup=$(mktemp -d "$HOME/.codex-meter-backup.XXXXXXXX"); cp -p "$unit" "$backup/" && cmp "$unit" "$backup/codex-meter-host.service"`. Then run `node scripts/host-service.mjs uninstall` **from the old runtime directory**. To restore after unregistering the new service, if present: `cp -p "$backup/codex-meter-host.service" "$unit" && systemctl --user daemon-reload && systemctl --user enable --now codex-meter-host.service`.
   - **macOS:** `unit="$HOME/Library/LaunchAgents/io.codex-meter.host.plist"; backup=$(mktemp -d "$HOME/.codex-meter-backup.XXXXXXXX"); cp -p "$unit" "$backup/" && cmp "$unit" "$backup/io.codex-meter.host.plist" && plutil -lint "$backup/io.codex-meter.host.plist"`. Then run `node scripts/host-service.mjs uninstall` from the old runtime directory. To restore after unregistering the new service, if present: `cp -p "$backup/io.codex-meter.host.plist" "$unit" && launchctl bootstrap "gui/$(id -u)" "$unit"`.
   - **Windows PowerShell** in the old runtime directory: `$name='CodexUsageMeterCompanion-'+[Security.Principal.WindowsIdentity]::GetCurrent().User.Value; $backup=Join-Path $HOME ('codex-meter-backup-'+[guid]::NewGuid()+'.xml'); Export-ScheduledTask -TaskPath '\' -TaskName $name -ErrorAction Stop | Set-Content -Encoding Unicode -LiteralPath $backup; [xml]$saved=Get-Content -Raw -LiteralPath $backup; $saved.Task.Actions.Exec.Arguments`. Make sure the action starts your old runtime with `-OwnerAuthOnly`, then run `& .\scripts\install-autostart.ps1 -OwnerAuthOnly -Uninstall`. To restore after unregistering your new task, if present: `Register-ScheduledTask -TaskPath '\' -TaskName $name -Xml (Get-Content -Raw -LiteralPath $backup) -ErrorAction Stop; Start-ScheduledTask -TaskPath '\' -TaskName $name`. Do not request administrator privileges; stop if export or unregistering is denied.
3. Install the same verified release using the launcher with `--skip-flash --skip-pairing --version TAG`. Deferring pairing may return exit code `2` (incomplete). Check that `/healthz` reports `release == TAG`, `transport.mode == wifi`, and `transport.wifi == listening`. Confirm that the **already paired** display receives data again. HTTP 503 for unavailable quota does not necessarily mean the process is unhealthy. A version health check does not prove fresh quota or physical display operation.
4. If startup fails, unregister only the new service created after step 2, using its verified runtime (`anchor` under `~/.codex-meter-releases/current.json`, or the candidate path printed at setup if not yet committed). For a new native Windows service, use `& .\scripts\windows-service.ps1 -Action Uninstall` from that runtime and approve administrator access. The old task-only releases use `install-autostart.ps1 -OwnerAuthOnly -Uninstall`. On POSIX use `node scripts/host-service.mjs uninstall`. If no new registration exists, skip that step. Restore the saved definition from step 2 and verify the old service. Do not delete the whole releases directory or any account or pairing files. A leftover `current.json` does not prove the upgrade succeeded; the updater checks the actual running version. If you retry, use the same signed release.

**Verification scope:** An isolated test with the original 1.1.1 service and a synthetic pairing identity confirmed that the installer stopped safely. The old service stayed reachable, `host.json` was byte-identical, and no new `current.json` was created. This does not prove migration on an owner's device. See [signed companion releases](COMPANION-RELEASE.md) for package and signature checks.
