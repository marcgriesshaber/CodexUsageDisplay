import { fork, spawn } from 'node:child_process';
import { openSync, readFileSync, renameSync, statSync, writeSync } from 'node:fs';
import path from 'node:path';
import { createInterface } from 'node:readline';
import { fileURLToPath } from 'node:url';
import { stableVersion } from '../src/request-access.mjs';
import { backgroundProcessOptions } from '../src/background-process.mjs';

const slotName = /^slot-[a-zA-Z0-9_~-]+$/;
const starting = fileURLToPath(new URL('../.starting-install.json', import.meta.url));
const newer = (requested, current) => {
  const from = current.replace(/^v/, '');
  if (!stableVersion(requested) || !stableVersion(from)) return false;
  const b = from.split('.').map(BigInt);
  for (const [i, a] of requested.split('.').map(BigInt).entries()) {
    if (a !== b[i]) return a > b[i];
  }
  return false;
};

// The native manager watches this process. Restart only its HTTP worker so the
// signed installer can verify and, if necessary, roll back across the restart.
export async function supervise(home, python, serviceLog) {
  let worker, workerExit, workerSlot, installer, stopping = false, respawn, trialDeadline;
  if (serviceLog && (statSync(serviceLog, { throwIfNoEntry: false })?.size ?? 0) > 1024 * 1024) {
    renameSync(serviceLog, `${serviceLog}.previous`);
  }
  const logFd = serviceLog ? openSync(serviceLog, 'a', 0o600) : undefined;
  const log = (line) => logFd === undefined ? console.log(line) : writeSync(logFd, `${line}\n`);
  let lastAttempt = -Infinity;
  const readState = () => {
    try { return JSON.parse(readFileSync(path.join(home, 'current.json'), 'utf8')); }
    catch (error) {
      if (error.code !== 'ENOENT') throw error;
      try { return JSON.parse(readFileSync(starting, 'utf8')); }
      catch (err) {
        if (err.code !== 'ENOENT') throw err;
        return JSON.parse(readFileSync(path.join(home, 'current.json'), 'utf8'));
      }
    }
  };
  const start = (trial = false) => {
    if (stopping) return;
    const state = readState();
    const active = trial && Date.now() < state.trial?.until * 1000 ? state.trial : state;
    if (!slotName.test(active.slot)) throw new Error('Invalid runtime slot');
    workerSlot = active.slot;
    const child = fork(path.join(home, active.slot, 'src', 'daemon.mjs'), process.argv.slice(2), {
      cwd: home, env: { ...process.env, METER_COMPANION_RELEASE: active.tag }, ...backgroundProcessOptions(),
      stdio: ['ignore', logFd ?? 'inherit', logFd ?? 'inherit', 'ipc'], execArgv: [],
    });
    worker = child;
    clearTimeout(trialDeadline);
    if (active !== state) {
      trialDeadline = setTimeout(async () => {
        if (worker !== child || readState().trial?.slot !== active.slot) return;
        await stopWorker();
        start();
      }, Math.max(0, active.until * 1000 - Date.now()));
    }
    // `close` also waits for stdio/IPC bookkeeping. We explicitly disconnect
    // IPC for graceful shutdown; use the OS process-exit event as the boundary.
    workerExit = new Promise((resolve) => {
      child.once('exit', resolve);
      child.once('error', () => { if (!child.pid) resolve(); });
    });
    child.on('error', () => log('Could not start the companion worker.'));
    child.on('message', (message) => {
      if (child === worker && !stopping) beginUpdate(message?.displayRelease);
    });
    workerExit.then(() => {
      if (worker === child) {
        worker = undefined;
        if (!stopping) respawn = setTimeout(() => start(), 2_000);
      }
    });
  };
  const stopWorker = async () => {
    clearTimeout(respawn);
    clearTimeout(trialDeadline);
    const child = worker, exited = workerExit;
    worker = undefined;
    if (!child) return;
    if (child.connected) child.disconnect();
    const hardStop = setTimeout(() => child.kill('SIGKILL'), 4_000);
    try { await exited; } finally { clearTimeout(hardStop); }
  };
  function beginUpdate(tag) {
    if (installer || performance.now() - lastAttempt < 300_000) return;
    const state = readState();
    if (!state.python || !slotName.test(state.slot) || !newer(tag, state.tag)) return;
    lastAttempt = performance.now();
    const script = path.join(home, state.slot, 'scripts', 'release-install.py');
    const env = { ...process.env };
    for (const key of Object.keys(env)) {
      if (/^(NODE_OPTIONS|NODE_PATH|NODE_V8_COVERAGE|GH_TOKEN|GITHUB_TOKEN|METER_COMPANION_RELEASE)$/i.test(key)) delete env[key];
    }
    const child = spawn(python, ['-I', '-u', script, '--update-companion', '--version', tag, '--supervised-update', process.execPath], {
      cwd: home, env, ...backgroundProcessOptions(), stdio: ['pipe', 'pipe', logFd ?? 'inherit'],
    });
    installer = child;
    child.stdin.on('error', () => {});
    child.on('error', () => log('Companion sync could not start the configured Python executable.'));
    const timeout = setTimeout(() => child.kill(), 240_000);
    const lines = createInterface({ input: child.stdout, crlfDelay: Infinity });
    let restarting = Promise.resolve();
    lines.on('line', (line) => {
      if (line !== '@companion-restart') { log(line); return; }
      restarting = restarting.then(async () => {
        if (stopping) return;
        await stopWorker();
        start(true);
        child.stdin.write('ok\n');
      }).catch(() => child.kill());
    });
    child.once('close', async (code) => {
      await restarting;
      clearTimeout(timeout);
      if (!stopping && code !== 0 && workerSlot !== readState().slot) {
        await stopWorker();
        start(); // Interrupted or unhealthy candidate; always fall back to committed release.
      }
      installer = undefined;
    });
  }
  const shutdown = async () => {
    if (stopping) return;
    stopping = true;
    installer?.kill();
    await stopWorker();
  };
  process.once('SIGINT', shutdown);
  process.once('SIGTERM', shutdown);
  // Only an explicit manual manager restart can boot a manual trial. Interrupted
  // automatic trials are recovered from the committed record without guessing.
  start(!readState().trial?.supervised);
}
