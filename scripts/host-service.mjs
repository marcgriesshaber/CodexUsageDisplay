import { execFile } from "node:child_process";
import { accessSync, constants, statSync } from "node:fs";
import { lstat, mkdir, readFile, realpath, rename, rm, writeFile } from "node:fs/promises";
import { randomUUID } from "node:crypto";
import os from "node:os";
import path from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";

import { defaultAccountsDirectory, defaultCodexHome } from "../src/account-registry.mjs";
import { defaultStateDirectory } from "../src/host-identity.mjs";
import { resolveCodexCommand } from "../src/resolve-codex.mjs";

const root = fileURLToPath(new URL("../", import.meta.url));
const unit = "codex-meter-host.service";
const label = "io.codex-meter.host";
// Ownership marker shared with existing CodexMeter installations.
const marker = "Managed by CodexMeter host-service.mjs";
const port = 8787;
const healthURL = `http://127.0.0.1:${port}/healthz`;
const usage = "Usage: node scripts/host-service.mjs install|status|restart|uninstall [--dry-run]";

function checked(value) {
  if (/[\x00-\x1f\x7f\ufffe\uffff]/u.test(value)) throw new Error("Service paths may not contain control characters.");
  return value;
}

const unitWord = (value) => JSON.stringify(checked(value).replaceAll("%", "%%"));
const xmlString = (value) => `<string>${checked(value).replaceAll("&", "&amp;").replaceAll("<", "&lt;").replaceAll(">", "&gt;")}</string>`;

export function resolveClaude({ platform = process.platform, env = process.env, home = os.userInfo().homedir } = {}) {
  const name = platform === 'win32' ? 'claude.exe' : 'claude';
  const dirs = [...(env.PATH || '').split(path.delimiter), path.join(home, '.local', 'bin')];
  const paths = env.CLAUDE_EXECUTABLE ? [env.CLAUDE_EXECUTABLE] : dirs.filter(d => path.isAbsolute(d)).map(d => path.join(d, name));
  for (const candidate of paths) {
    if (!path.isAbsolute(candidate) || /[\x00-\x1f"]/.test(candidate)) continue;
    try { accessSync(candidate, constants.X_OK); if (statSync(candidate).isFile()) return candidate; } catch { /* try next */ }
  }
  if (env.CLAUDE_EXECUTABLE) throw new Error('CLAUDE_EXECUTABLE must identify an executable absolute path.');
  return null;
}

export function serviceDefinition({ linux, home, node, codex, claude, environment, project = root }) {
  const args = [node, path.join(project, "scripts", "companion-entry.mjs"), "--transport=wifi",
    "--interval-ms=300000", "--bind=0.0.0.0", `--port=${port}`, "--owner-auth-only"];
  const env = { ...environment, ...(codex && { CODEX_EXECUTABLE: codex }), ...(claude && { CLAUDE_EXECUTABLE: claude }),
    PATH: [...new Set([node, codex, claude].filter(Boolean).map(p => path.dirname(p)).concat('/usr/bin', '/bin'))].join(":"),
  };
  const entries = Object.entries(env);
  if (linux) {
    return `# ${marker}
[Unit]
Description=Glancivo Wi-Fi host

[Service]
Type=exec
ExecStart=:/usr/bin/env ${args.map(unitWord).join(" ")}
${entries.map(([key, value]) => `Environment=${unitWord(`${key}=${value}`)}`).join("\n")}
UMask=0077
NoNewPrivileges=yes
Restart=on-failure
RestartSec=10s

[Install]
WantedBy=default.target
`;
  }
  return `<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<!-- ${marker} -->
<plist version="1.0">
<dict>
  <key>Label</key>${xmlString(label)}
  <key>ProgramArguments</key><array>${args.map(xmlString).join("")}</array>
  <key>WorkingDirectory</key>${xmlString(home)}
  <key>EnvironmentVariables</key><dict>${entries.map(([key, value]) => `<key>${key}</key>${xmlString(value)}`).join("")}</dict>
  <key>RunAtLoad</key><true/>
  <key>KeepAlive</key><dict><key>SuccessfulExit</key><false/></dict>
  <key>ThrottleInterval</key><integer>10</integer>
  <key>Umask</key><integer>63</integer>
</dict>
</plist>
`;
}

function runCommand(command, args) {
  return new Promise((resolve) => {
    execFile(command, args, { timeout: 15_000, maxBuffer: 1024 * 1024,
      env: { ...process.env, LC_ALL: "C" } }, (error, stdout, stderr) => {
      resolve({ ok: !error, stdout, stderr });
    });
  });
}

async function readDefinition(file, linux) {
  try {
    if (!(await lstat(file)).isFile()) throw new Error("Refusing to manage a symlink or non-file service definition.");
    const text = await readFile(file, "utf8");
    if (linux ? !text.startsWith(`# ${marker}\n`) : !text.includes(`\n<!-- ${marker} -->\n`)) {
      throw new Error("Refusing to overwrite or remove a service definition not managed by CodexMeter.");
    }
    return text;
  } catch (error) {
    if (error.code !== "ENOENT") throw error;
    return null;
  }
}

async function writeDefinition(file, text) {
  const tmp = `${file}.${randomUUID()}.tmp`;
  await mkdir(path.dirname(file), { recursive: true, mode: 0o700 });
  try {
    await writeFile(tmp, text, { flag: "wx", mode: 0o600 });
    await rename(tmp, file);
  } finally {
    await rm(tmp, { force: true });
  }
}

export async function readiness(fetchHealth = fetch) {
  try {
    const response = await fetchHealth(healthURL, { signal: AbortSignal.timeout(1500), redirect: "error" });
    if (![200, 503].includes(response.status)) return "unavailable";
    const health = await response.json();
    if (health.v !== 1 || health.transport?.mode !== "wifi" || health.transport.ble !== "disabled") return "unavailable";
    if (health.status === "error") return "Codex usage unavailable";
    if (health.transport.wifi !== "listening") return "starting";
    switch (health.status) {
      case "ok":
      case "refreshing": return "ready";
      case "stale": return "degraded (stale usage)";
      case "degraded": return "degraded (see Device settings > System)";
      default: return "waiting for usable Codex quota";
    }
  } catch {
    return "unavailable";
  }
}

export async function hostService(argv, {
  platform = process.platform, uid = process.getuid?.(), home = os.userInfo().homedir,
  node = process.execPath, env = process.env, run = runCommand, log = console.log,
  fetchHealth = fetch,
} = {}) {
  const [action, flag, ...extra] = argv;
  if (!["install", "status", "uninstall", "restart"].includes(action) || (flag && flag !== "--dry-run") || extra.length) {
    throw new Error(usage);
  }
  const linux = platform === "linux";
  if (!linux && platform !== "darwin") throw new Error("Host service supports Linux systemd and macOS LaunchAgents only.");
  const dry = flag === "--dry-run";
  if (!dry && action !== "status" && !uid) throw new Error("Run this as the signed-in Codex owner, not root or sudo.");
  const config = env.XDG_CONFIG_HOME && path.isAbsolute(env.XDG_CONFIG_HOME) ? env.XDG_CONFIG_HOME : path.join(home, ".config");
  const file = checked(linux ? path.join(config, "systemd", "user", unit) : path.join(home, "Library", "LaunchAgents", `${label}.plist`));
  const scope = linux
    ? "systemd user service: starts with the user manager (normally at login; boot only if lingering is already enabled)."
    : "macOS LaunchAgent: starts at the owner's graphical login, not at system boot.";
  const definition = async () => {
    const claude = resolveClaude({ platform, env, home });
    const codex = await resolveCodexCommand({ platform, env }).catch(error => {
      if (!claude || env.CODEX_EXECUTABLE) throw error;
      return null;
    });
    const stateDirectory = path.resolve(defaultStateDirectory(env));
    return serviceDefinition({ linux, home, node, codex, claude, environment: {
      HOME: home,
      CODEX_HOME: defaultCodexHome(env),
      METER_STATE_DIR: stateDirectory,
      METER_ACCOUNTS_DIR: defaultAccountsDirectory({ stateDirectory, env }),
    } });
  };
  const network = `Wi-Fi transport only (no BLE), TCP ${port} on all IPv4 interfaces. Use a trusted LAN; no firewall changes.`;
  if (dry) {
    if (action === "install") await definition();
    log(`Dry run: ${action} ${file} (no writes or service commands).`);
    log(scope);
    if (action === "install") log(`${network} Poll interval: 300000 ms.`);
    return;
  }

  const current = await readDefinition(file, linux);
  const domain = `gui/${uid}`;
  const target = `${domain}/${label}`;
  const manager = (args) => linux ? run("systemctl", ["--user", ...args]) : run("/bin/launchctl", args);
  const must = async (...args) => {
    if (!(await manager(args)).ok) throw new Error(`The user service manager could not ${args[0]} CodexMeter. Check the owner session and the service manager logs.`);
  };
  const sameDefinition = async (source) => source === file || (await realpath(source).catch(() => null)) === (await realpath(file));
  const inspect = async (isManaged = current !== null) => {
    if (linux) {
      const result = await manager(["show", "--property=LoadState,ActiveState,UnitFileState,FragmentPath", unit]);
      const props = Object.fromEntries(Array.from(result.stdout.matchAll(/^([^=\n]+)=(.*)$/gm), ([, key, value]) => [key, value]));
      if (!result.ok && props.LoadState !== "not-found") throw new Error("Cannot reach the systemd user manager. Run in the Codex owner's systemd login session.");
      if (props.FragmentPath && (!isManaged || !(await sameDefinition(props.FragmentPath)))) throw new Error("A different systemd definition already uses the CodexMeter service name.");
      if (props.LoadState === "masked") throw new Error("The CodexMeter systemd unit is masked; leaving it unchanged.");
      return { loaded: props.LoadState === "loaded", running: props.ActiveState === "active", enabled: props.UnitFileState === "enabled" };
    }
    const overrides = await manager(["print-disabled", domain]);
    if (!overrides.ok) throw new Error("Cannot reach the macOS GUI domain. Run as the Codex owner in their graphical login session.");
    const disabled = /"io\.codex-meter\.host"\s*=>\s*(?:disabled|true)\b/.test(overrides.stdout);
    const result = await manager(["print", target]);
    if (!result.ok && !/Could not find service/i.test(result.stderr)) throw new Error("Could not determine the CodexMeter LaunchAgent state.");
    if (result.ok) {
      const source = result.stdout.match(/^\s*path = (.+)$/m)?.[1];
      if (!isManaged || !source || !(await sameDefinition(source))) throw new Error("A different launchd job already uses the CodexMeter label.");
    }
    return { loaded: result.ok, running: result.ok && /^\s*state = running\s*$/m.test(result.stdout), enabled: !disabled };
  };

  if (action === "uninstall" && current === null) {
    log("CodexMeter service not installed; nothing to remove.");
    return;
  }
  const before = await inspect();
  if (action === 'install' && current && !current.includes('companion-entry.mjs')) {
    throw new Error('Legacy service definition left unchanged. Back it up and follow the README legacy migration before installing.');
  }
  if (action === 'restart') {
    const entry = path.join(root, 'scripts', 'companion-entry.mjs');
    if (!current?.includes(linux ? unitWord(entry) : xmlString(entry)) || !before.loaded || !before.enabled) {
      throw new Error('Cannot restart: the managed service is not installed from this signed anchor.');
    }
    if (linux) await must('restart', unit);
    else await must('kickstart', '-k', target);
    return;
  }
  if (action === "status") {
    log(`CodexMeter: ${current ? "installed" : "not installed"}; ${before.running ? "running" : before.loaded ? "loaded, not running" : "not loaded"}${current ? (before.enabled ? "; enabled" : "; not enabled") : ""}.`);
    log(scope);
    log(`Readiness: ${before.running ? await readiness(fetchHealth) : "not checked (service not running)"}.`);
    return;
  }
  if (action === "uninstall") {
    if (linux) await must("disable", "--now", unit);
    else if (before.loaded) await must("bootout", target);
    await rm(file);
    if (linux) await must("daemon-reload");
    if ((await inspect(false)).loaded) throw new Error("The CodexMeter service is still loaded after removal.");
    log("CodexMeter service removed. Account data and pairing state preserved.");
    return;
  }

  if (!linux && !before.enabled) throw new Error("The CodexMeter LaunchAgent is disabled in macOS. Enable it in the owner's background-item settings before installing.");
  const text = await definition();
  const changed = text !== current;
  if (!linux && changed && before.loaded) await must("bootout", target);
  if (changed) await writeDefinition(file, text);
  if (linux) {
    if (changed || !before.loaded) await must("daemon-reload");
    if (!before.enabled || !before.running) await must("enable", "--now", unit);
    if (changed && before.running) await must("restart", unit);
  } else if (changed || !before.loaded) {
    await must("bootstrap", domain, file);
  } else if (!before.running) {
    await must("kickstart", target);
  }
  const after = await inspect(true);
  if (!after.loaded || !after.enabled) throw new Error("The service manager did not load and enable CodexMeter.");
  log(`CodexMeter service installed at ${file}.`);
  log(scope);
  log(`${network} Check readiness separately with status.`);
}

if (process.argv[1] && pathToFileURL(path.resolve(process.argv[1])).href === import.meta.url) {
  try {
    await hostService(process.argv.slice(2));
  } catch (error) {
    // Don't echo subprocess output or system exception details to the installer.
    console.error(error.code ? `Host service operation failed (${error.code}).` : error.message);
    process.exitCode = 1;
  }
}
