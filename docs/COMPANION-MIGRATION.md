# Update the companion or migrate from 1.1.1

## Run the signed release installer

Use an interactive terminal under the account that owns the companion, without `sudo`. You need Python 3.10+, Node.js 20+, and a published **signed** companion release:

```bash
curl -fsSL https://raw.githubusercontent.com/marcgriesshaber/CodexUsageDisplay/main/install.sh | bash -s -- --skip-flash
```

```powershell
& ([scriptblock]::Create((irm https://raw.githubusercontent.com/marcgriesshaber/CodexUsageDisplay/main/install.ps1))) --skip-flash
```

For an explicit update of a managed companion, replace `--skip-flash` with `--update-companion`. Without a tag the updater uses `releases/latest`, without falling back to an older release. With `--version TAG` it checks that exact release. Adding `--dry-run` verifies and extracts the package but does not install or health-check the service. No background update, USB access, or re-pairing takes place. systemd, launchd, and Task Scheduler need a user session with the corresponding manager. Linux without a systemd user manager is not reported as installed. macOS and Windows start the service at user login, not at power-on before login.

## Existing 1.1.1 service: no automatic takeover

If a service responds on port 8787 but no signed install state exists, the installer stops before making **any persistent writes**. A valid signature is not permission to replace a running service. The old service, runtime directory, and pairing identity remain unchanged. Without a signed successor, **keep using 1.1.1**. After explicit approval and once a specific signed release exists:

1. Run the command above with `--skip-flash --dry-run --version TAG`. This must succeed before you touch the old service. Keep the old runtime directory, and work as the same operating system user. No new login, token copying, re-pairing, or USB action is required. Check that the existing service belongs to CodexMeter and to your user. If it uses custom data paths, `METER_STATE_DIR`, a different port or transport, or extra startup options, **do not migrate with the defaults**; ensure the new service uses the same settings. Do not stop an unrelated process on 8787.
2. Save the existing service definition to a recoverable file in your private home directory and make sure it is readable. Use the original installer to remove only the old registration, **not** the runtime directory, `host.json`, or the account directory. For standard installations:

   - **Linux:** `unit="${XDG_CONFIG_HOME:-$HOME/.config}/systemd/user/codex-meter-host.service"; backup=$(mktemp -d "$HOME/.codex-meter-backup.XXXXXXXX"); cp -p "$unit" "$backup/" && cmp "$unit" "$backup/codex-meter-host.service"`. Then run `node scripts/host-service.mjs uninstall` **from the old runtime directory**. To restore after unregistering the new service, if present: `cp -p "$backup/codex-meter-host.service" "$unit" && systemctl --user daemon-reload && systemctl --user enable --now codex-meter-host.service`.
   - **macOS:** `unit="$HOME/Library/LaunchAgents/io.codex-meter.host.plist"; backup=$(mktemp -d "$HOME/.codex-meter-backup.XXXXXXXX"); cp -p "$unit" "$backup/" && cmp "$unit" "$backup/io.codex-meter.host.plist" && plutil -lint "$backup/io.codex-meter.host.plist"`. Then run `node scripts/host-service.mjs uninstall` from the old runtime directory. To restore after unregistering the new service, if present: `cp -p "$backup/io.codex-meter.host.plist" "$unit" && launchctl bootstrap "gui/$(id -u)" "$unit"`.
   - **Windows PowerShell** in the old runtime directory: `$name='CodexUsageMeterCompanion-'+[Security.Principal.WindowsIdentity]::GetCurrent().User.Value; $backup=Join-Path $HOME ('codex-meter-backup-'+[guid]::NewGuid()+'.xml'); Export-ScheduledTask -TaskPath '\' -TaskName $name -ErrorAction Stop | Set-Content -Encoding Unicode -LiteralPath $backup; [xml]$saved=Get-Content -Raw -LiteralPath $backup; $saved.Task.Actions.Exec.Arguments`. Make sure the action starts your old runtime with `-OwnerAuthOnly`, then run `& .\scripts\install-autostart.ps1 -OwnerAuthOnly -Uninstall`. To restore after unregistering your new task, if present: `Register-ScheduledTask -TaskPath '\' -TaskName $name -Xml (Get-Content -Raw -LiteralPath $backup) -ErrorAction Stop; Start-ScheduledTask -TaskPath '\' -TaskName $name`. Do not request administrator privileges; stop if export or unregistering is denied.
3. Install the same verified release using the launcher with `--skip-flash --skip-pairing --version TAG`. Deferring pairing may return exit code `2` (incomplete). Check that `/healthz` reports `release == TAG`, `transport.mode == wifi`, and `transport.wifi == listening`. Confirm that the **already paired** display receives data again. HTTP 503 for unavailable quota does not necessarily mean the process is unhealthy. A version health check does not prove fresh quota or physical display operation.
4. If startup fails, unregister only the new service created after step 2, using its verified runtime (`anchor` under `~/.codex-meter-releases/current.json`). Use `install-autostart.ps1 -OwnerAuthOnly -Uninstall` on Windows or `node scripts/host-service.mjs uninstall` on POSIX. If no new registration exists, skip that step. Restore the saved definition from step 2 and verify the old service. Do not delete the whole releases directory or any account or pairing files. A leftover `current.json` does not prove the upgrade succeeded; the updater checks the actual running version. If you retry, use the same signed release.

**Verification scope:** An isolated test with the original 1.1.1 service and a synthetic pairing identity confirmed that the installer stopped safely. The old service stayed reachable, `host.json` was byte-identical, and no new `current.json` was created. This does not prove migration on an owner's device. See [signed companion releases](COMPANION-RELEASE.md) for package and signature checks.
