import { execFile } from 'node:child_process';
import { readFile } from 'node:fs/promises';
import { homedir } from 'node:os';
import path from 'node:path';
import { promisify } from 'node:util';
import { stableVersion } from './request-access.mjs';

// Probe only a recorded installation belonging to the current user. No command
// or argument comes from the network, the release record or a process listing.
export async function nativeState(platform, run = promisify(execFile)) {
  const options = { timeout: 3500, windowsHide: true, maxBuffer: 64 * 1024 };
  try {
    if (platform === 'win32') {
      const exe = path.join(process.env.SystemRoot, 'System32', 'WindowsPowerShell', 'v1.0', 'powershell.exe');
      const {stdout} = await run(exe, ['-NoProfile','-NonInteractive','-Command',
        '$id=[Security.Principal.WindowsIdentity]::GetCurrent().User.Value; (Get-Service -Name ("CodexUsageMeterCompanion-"+$id) -ErrorAction Stop).Status.ToString()'], options);
      return {Stopped:'stopped',Running:'running'}[stdout.trim()] ?? 'unknown';
    }
    if (platform === 'linux') {
      const {stdout} = await run('/usr/bin/systemctl',['--user','show','codex-meter-host.service','-p','LoadState','-p','ActiveState'],options);
      if (/^LoadState=loaded$/m.test(stdout)) {
        if (/^ActiveState=(inactive|failed)$/m.test(stdout)) return 'stopped';
        if (/^ActiveState=active$/m.test(stdout)) return 'running';
      }
    }
    if (platform === 'darwin') {
      const {stdout} = await run('/bin/launchctl',['print',`gui/${process.getuid()}/io.codex-meter.host`],options);
      if (/^\s*state = running$/m.test(stdout)) return 'running';
      if (/^\s*state = (not running|exited)$/m.test(stdout)) return 'stopped';
    }
  } catch { /* Missing manager or permissions are not evidence of a stop. */ }
  return 'unknown';
}

export function companionStatus({host=process, home=homedir(), probe=nativeState, now=Date.now}={}) {
  const release = host.env.METER_COMPANION_RELEASE ?? null;
  const managed = Boolean(release && host.connected && host.send);
  const installation = managed ? ({win32:'windows-service',linux:'systemd',darwin:'launchd'}[host.platform] ?? 'managed') : 'standalone';
  let sync, target = null, registered = null, service = 'unknown', nextCheck = 0;
  if (managed) {
    host.on('message', msg => { if (msg?.companionSync) sync = msg.companionSync; });
    host.send({companionReady:true}, () => {});
  } else {
    // Never block health probes on a subprocess. A standalone process cannot
    // infer the manager's state just from the presence of current.json.
    void readFile(path.join(home,'.codex-meter-releases','current.json'),'utf8').then(async raw => {
      const tag = JSON.parse(raw)?.tag;
      if (!stableVersion(tag?.replace(/^v/,''))) return;
      registered = tag;
      service = await probe(host.platform);
    }).catch(() => {});
  }
  function snapshot() {
    const issues = [];
    if (!managed) issues.push('UNMANAGED_INSTANCE');
    if (service === 'stopped') issues.push('MANAGED_SERVICE_STOPPED');
    if (registered && !managed) issues.push('MANAGED_INSTALLATION_CONFLICT');
    if (managed && !sync) issues.push('SUPERVISOR_NOT_REPORTING');
    if (sync?.updateState === 'failed') issues.push('UPDATE_FAILED');
    return {installation, managed, release, registeredRelease:registered, issues,
      autoUpdate: managed && (sync?.autoUpdate ?? null), displayRelease:sync?.displayRelease ?? target,
      updateState:sync?.updateState ?? (managed ? 'unreported' : 'disabled'),
      lastUpdate:sync?.lastUpdate ?? null, lastCheck:sync?.lastCheck ?? null};
  }
  return {snapshot,
    observe(tag) {
      if (!stableVersion(tag)) return;
      target = tag;
      if (managed && host.connected) host.send({displayRelease:tag}, () => {});
    },
    check() {
      if (!managed || !host.connected || !sync?.autoUpdate || sync.updateState === 'updating') return 409;
      if (now() < nextCheck) return 429;
      nextCheck = now() + 10_000;
      host.send({checkCompanion:true}, () => {});
      return 202;
    }
  };
}
