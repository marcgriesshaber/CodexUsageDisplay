import assert from "node:assert/strict";
import { once } from "node:events";
import { spawn } from "node:child_process";
import { mkdtemp, mkdir, readFile, rm, stat, symlink, writeFile } from "node:fs/promises";
import net from "node:net";
import os from "node:os";
import path from "node:path";
import test from "node:test";
import { setTimeout } from "node:timers/promises";
import { fileURLToPath } from "node:url";

import { hostService, readiness } from "../scripts/host-service.mjs";

const posix = ["linux", "darwin"].includes(process.platform);
const daemon = fileURLToPath(new URL("../src/daemon.mjs", import.meta.url));

async function temp(t) {
  const home = await mkdtemp(path.join(os.tmpdir(), "meter ' &$%< test-"));
  t.after(() => rm(home, { recursive: true, force: true }));
  return home;
}

const result = (stdout = "", ok = true, stderr = "") => ({ stdout, ok, stderr });
const health = (status, wifi = "listening") => ({ status: status === "error" ? 503 : 200,
  json: async () => ({ v: 1, status, transport: { mode: "wifi", wifi, ble: "disabled" } }) });

for (const platform of ["linux", "darwin"]) {
  test(`${platform}: install, status, changed reinstall and repeatable uninstall`, { skip: !posix }, async (t) => {
    const home = await temp(t);
    const linux = platform === "linux";
    const file = linux ? path.join(home, "config/systemd/user/codex-meter-host.service")
      : path.join(home, "Library/LaunchAgents/io.codex-meter.host.plist");
    const codex = path.join(home, "codex");
    const codex2 = path.join(home, "codex second");
    await writeFile(codex, "fake", { mode: 0o700 });
    await writeFile(codex2, "fake", { mode: 0o700 });
    const state = path.join(home, "state");
    await mkdir(state);
    await writeFile(path.join(state, "preserve"), "state");
    const calls = [];
    const logs = [];
    let loaded = false, running = false, enabled = false;
    const opts = {
      home, uid: 501, platform, log: (text) => logs.push(text),
      env: { PATH: home, XDG_CONFIG_HOME: path.join(home, "config"),
        METER_STATE_DIR: state, CODEX_HOME: path.join(home, "codex home"), OPENAI_API_KEY: "should-not-persist" },
      fetchHealth: async (url) => {
        assert.equal(url, "http://127.0.0.1:8787/healthz");
        return health("error");
      },
      run: async (command, raw) => {
        assert.equal(command, linux ? "systemctl" : "/bin/launchctl");
        if (linux) assert.equal(raw[0], "--user");
        const [action, ...args] = linux ? raw.slice(1) : raw;
        calls.push(action);
        switch (action) {
          case "show": return result(`LoadState=${loaded ? "loaded" : "not-found"}\nActiveState=${running ? "active" : "inactive"}\nUnitFileState=${enabled ? "enabled" : "disabled"}\nFragmentPath=${loaded ? file : ""}\n`, loaded);
          case "print-disabled": assert.deepEqual(args, ["gui/501"]); return result();
          case "print": assert.deepEqual(args, ["gui/501/io.codex-meter.host"]); return loaded
            ? result(`\tpath = ${file}\n\tstate = ${running ? "running" : "not running"}\n`) : result("", false, "Could not find service");
          case "daemon-reload": loaded = !!(await stat(file).catch(() => null)); return result();
          case "enable": assert.deepEqual(args, ["--now", "codex-meter-host.service"]); enabled = running = true; return result();
          case "disable": assert.deepEqual(args, ["--now", "codex-meter-host.service"]); enabled = running = false; return result();
          case "restart": assert.deepEqual(args, ["codex-meter-host.service"]); running = true; return result();
          case "kickstart": assert.deepEqual(args, ['-k', 'gui/501/io.codex-meter.host']); running = true; return result();
          case "bootstrap": assert.deepEqual(args, ["gui/501", file]); loaded = running = true; return result();
          case "bootout": assert.deepEqual(args, ["gui/501/io.codex-meter.host"]); loaded = running = false; return result();
          default: assert.fail(`Unexpected action ${action}`);
        }
      },
    };
    for (const action of ["install", "status", "uninstall"]) await hostService([action, "--dry-run"], opts);
    await assert.rejects(stat(file), { code: "ENOENT" });
    assert.deepEqual(calls, []);
    await hostService(["install"], opts);
    const first = await readFile(file, "utf8");
    assert.equal((await stat(file)).mode & 0o777, 0o600);
    assert.match(first, /--transport=wifi/);
    assert.match(first, /--interval-ms=300000/);
    assert.match(first, /--bind=0\.0\.0\.0/);
    assert.match(first, /--owner-auth-only/);
    assert.match(first, linux ? /\$%%< test-/ : /&amp;\$%&lt; test-/);
    assert.doesNotMatch(first, /OPENAI_API_KEY|should-not-persist/);
    calls.length = 0;
    await hostService(["install"], opts);
    assert.deepEqual([...new Set(calls)], linux ? ["show"] : ["print-disabled", "print"]);
    await hostService(["status"], opts);
    assert.match(logs.join("\n"), /installed; running; enabled/);
    assert.match(logs.join("\n"), /Readiness: Codex usage unavailable/);
    await hostService(["install"], { ...opts, env: { ...opts.env, CODEX_EXECUTABLE: codex2 } });
    assert.match(await readFile(file, "utf8"), /codex second/);
    assert.equal(calls.includes(linux ? "restart" : "bootout"), true);
    await hostService(['restart'], opts);
    assert.equal(calls.at(-1), linux ? 'restart' : 'kickstart');
    await rm(codex);
    await writeFile(path.join(home,'claude'), 'fixture', {mode:0o700});
    await hostService(['install'], opts);
    const claudeOnly = await readFile(file, 'utf8');
    assert.match(claudeOnly, /CLAUDE_EXECUTABLE/);
    assert.doesNotMatch(claudeOnly, /CODEX_EXECUTABLE/);
    await hostService(["uninstall"], opts);
    await hostService(["uninstall"], opts);
    await assert.rejects(stat(file), { code: "ENOENT" });
    assert.equal(await readFile(path.join(state, "preserve"), "utf8"), "state");
    assert.equal(loaded, false);
  });
}

test("manager and ownership failures leave definitions alone", { skip: !posix }, async (t) => {
  const home = await temp(t);
  const directory = path.join(home, ".config/systemd/user");
  const file = path.join(directory, "codex-meter-host.service");
  await mkdir(directory, { recursive: true });
  const opts = { home, env: {}, uid: 501, platform: "linux", run: async () => result("", false) };
  await assert.rejects(hostService(["install"], opts), /Cannot reach the systemd user manager/);
  await assert.rejects(stat(file), { code: "ENOENT" });
  await assert.rejects(hostService(["install"], { ...opts, uid: 0 }), /not root or sudo/);
  await writeFile(file, "foreign file");
  await assert.rejects(hostService(["uninstall"], opts), /not managed by CodexMeter/);
  assert.equal(await readFile(file, "utf8"), "foreign file");
  await rm(file);
  await symlink(path.join(home, "missing"), file);
  await assert.rejects(hostService(["install"], opts), /symlink/);
});

test("readiness reflects transport and usable quota without printing bodies", async () => {
  assert.equal(await readiness(async () => health("ok")), "ready");
  assert.equal(await readiness(async () => health("ok", "starting")), "starting");
  assert.equal(await readiness(async () => health("stale")), "degraded (stale usage)");
  assert.equal(await readiness(async () => ({ status: 200, json: async () => ({ secret: "ignore" }) })), "unavailable");
});

test("real POSIX daemon discovers and runs Codex through PATH, serves health, and shuts down", { skip: !posix, timeout: 12_000 }, async (t) => {
  const home = await temp(t);
  const codex = path.join(home, "codex");
  await writeFile(codex, `#!/usr/bin/env node
const { createInterface } = require('node:readline');
if (process.env.OPENAI_API_KEY || process.env.CODEX_API_KEY || process.env.CODEX_ACCESS_TOKEN) process.exit(42);
if (process.argv.slice(2).join(' ') !== 'app-server --listen stdio://') process.exit(43);
createInterface({ input: process.stdin }).on('line', (line) => {
  const { method, id, params } = JSON.parse(line);
  if (id === undefined) return;
  if (method === 'account/read' && params?.refreshToken !== false) process.exit(44);
  const result = method === 'account/read' ? { account: { type: 'chatgpt', planType: 'pro', email: 'fixture@example.invalid' } }
    : method === 'account/rateLimits/read' ? { rateLimits: { limitId: 'codex', planType: 'pro', primary: { usedPercent: 1, windowDurationMins: 300, resetsAt: 1800000000 } } }
    : {};
  console.log(JSON.stringify({ id, result }));
});\n`, { mode: 0o700 });
  const blocked = path.join(home, "not-executable");
  await mkdir(path.join(blocked, "codex"), { recursive: true });
  const listener = net.createServer().listen(0, "127.0.0.1");
  await once(listener, "listening");
  const { port } = listener.address();
  await new Promise((resolve) => listener.close(resolve));
  const run = (overrides = {}) => spawn(process.execPath, [daemon, "--transport=wifi", "--interval-ms=300000", `--port=${port}`, "--owner-auth-only"], {
    env: { HOME: home, PATH: [blocked, home, path.dirname(process.execPath), "/usr/bin", "/bin"].join(":"),
      METER_STATE_DIR: path.join(home, "state"), OPENAI_API_KEY: "test-only", CODEX_API_KEY: "test-only", CODEX_ACCESS_TOKEN: "test-only", ...overrides },
    stdio: ["ignore", "pipe", "pipe"],
  });
  const child = run();
  const exited = once(child, "exit");
  t.after(() => child.kill("SIGKILL"));
  let logs = "";
  child.stdout.on("data", (data) => { logs += data; });
  child.stderr.on("data", (data) => { logs += data; });
  const healthURL = `http://127.0.0.1:${port}/healthz`;
  let status;
  for (let attempt = 0; attempt < 40 && child.exitCode === null; attempt++) {
    status = await readiness(() => fetch(healthURL, { signal: AbortSignal.timeout(500) }));
    if (status === "ready") break;
    await setTimeout(50);
  }
  assert.equal(status, "ready", logs);
  const { service } = await (await fetch(`http://127.0.0.1:${port}/api/usage`)).json();
  assert.equal(service.pollIntervalMs, 300000);
  const health = await (await fetch(healthURL)).json();
  assert.equal(health.managed, false);
  assert.ok(health.issues.includes('UNMANAGED_INSTANCE'));
  const origin = `http://127.0.0.1:${port}`;
  const post = (from, query='') => fetch(origin + '/api/companion/check' + query, {
    method:'POST', headers:{Origin:from,'X-Meter-Dashboard':'1'}
  });
  assert.equal((await post('https://unrelated.invalid')).status,403);
  assert.equal((await post(origin,'?version=1.3.6')).status,400);
  assert.equal((await post(origin)).status,409);
  const duplicate = run();
  duplicate.stdout.resume();
  duplicate.stderr.resume();
  t.after(() => duplicate.kill("SIGKILL"));
  assert.deepEqual(await once(duplicate, "exit"), [1, null]);
  child.kill("SIGTERM");
  assert.deepEqual(await exited, [0, null]);
  assert.doesNotMatch(logs, /test-only/);
  assert.equal(await readiness(() => fetch(healthURL)), "unavailable");

  const badCodex = path.join(home, "broken codex");
  await writeFile(badCodex, "#!/bin/sh\nexit 1\n", { mode: 0o700 });
  const unhealthy = run({ CODEX_EXECUTABLE: badCodex });
  unhealthy.stdout.resume();
  unhealthy.stderr.resume();
  t.after(() => unhealthy.kill("SIGKILL"));
  const unhealthyExit = once(unhealthy, "exit");
  for (let attempt = 0; attempt < 40 && unhealthy.exitCode === null; attempt++) {
    status = await readiness(() => fetch(healthURL, { signal: AbortSignal.timeout(500) }));
    if (status === "Codex usage unavailable") break;
    await setTimeout(50);
  }
  assert.equal(status, "Codex usage unavailable");
  unhealthy.kill("SIGTERM");
  assert.deepEqual(await unhealthyExit, [0, null]);
});
