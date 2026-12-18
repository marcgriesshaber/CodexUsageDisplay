import { fork, spawn } from 'node:child_process';
import { openSync, readFileSync, renameSync, statSync, writeSync, writeFileSync, unlinkSync } from 'node:fs';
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
export async function supervise(home, python, serviceLog, dependencies = {}) {
  // Injectable process/clock boundaries keep synchronization tests owner-isolated.
  const { fork: forkWorker = fork, spawn: spawnInstaller = spawn,
    now = Date.now, monotonic = () => performance.now(),
    setTimeout: later = setTimeout, clearTimeout: cancel = clearTimeout,
    signals = process } = dependencies;
  const retryMs = 6 * 60 * 60 * 1000;
  const staleMs = 7 * 24 * 60 * 60 * 1000;
  const observationFile = path.join(home, 'companion-sync.json');
  let observation = null;
  const validObservation = (value) => stableVersion(value?.displayRelease)
    && typeof value?.timestamp === 'string'
    && Number.isFinite(Date.parse(value.timestamp))
    && new Date(Date.parse(value.timestamp)).toISOString() === value.timestamp
    && Date.parse(value.timestamp) <= now();
  try {
    const saved = JSON.parse(readFileSync(observationFile, 'utf8'));
    if (validObservation(saved)) observation = {
      displayRelease: saved.displayRelease, timestamp: saved.timestamp,
    };
  } catch { /* Missing or damaged cache must never prevent the worker starting. */ }
  let sync = { displayRelease: observation?.displayRelease ?? null, autoUpdate: false,
    updateState: 'waiting', lastUpdate: null, lastCheck: null };
  let periodic;

  let worker, workerExit, workerSlot, installer, stopping = false, respawn, trialDeadline;
  if (serviceLog && (statSync(serviceLog, { throwIfNoEntry: false })?.size ?? 0) > 1024 * 1024) {
    renameSync(serviceLog, `${serviceLog}.previous`);
  }
  const logFd = serviceLog ? openSync(serviceLog, 'a', 0o600) : undefined;
  const log = (line) => logFd === undefined ? console.log(line) : writeSync(logFd, `${line}\n`);
  let lastAttempt = -Infinity, lastCheckAt = -Infinity, lastManual = -Infinity;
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
    const active = trial && now() < state.trial?.until * 1000 ? state.trial : state;
    if (!slotName.test(active.slot)) throw new Error('Invalid runtime slot');
    workerSlot = active.slot;
    const child = forkWorker(path.join(home, active.slot, 'src', 'daemon.mjs'), process.argv.slice(2), {
      cwd: home, env: { ...process.env, METER_COMPANION_RELEASE: active.tag }, ...backgroundProcessOptions(),
      stdio: ['ignore', logFd ?? 'inherit', logFd ?? 'inherit', 'ipc'], execArgv: [],
    });
    worker = child;
    sendState();
    cancel(trialDeadline);
    if (active !== state) {
      trialDeadline = later(async () => {
        if (worker !== child || readState().trial?.slot !== active.slot) return;
        await stopWorker();
        start();
      }, Math.max(0, active.until * 1000 - now()));
    }
    // `close` also waits for stdio/IPC bookkeeping. We explicitly disconnect
    // IPC for graceful shutdown; use the OS process-exit event as the boundary.
    workerExit = new Promise((resolve) => {
      child.once('exit', resolve);
      child.once('error', () => { if (!child.pid) resolve(); });
    });
    child.on('error', () => log('Could not start the companion worker.'));
    child.on('message', (message) => {
      if (child !== worker || stopping) return;
      if (message?.companionReady === true) sendState();
      if (stableVersion(message?.displayRelease)) {
        observe(message.displayRelease);
        check();
      } else if (message?.checkCompanion === true && monotonic() - lastManual >= 10_000) {
        lastManual = monotonic();
        check();
      }
    });
    workerExit.then(() => {
      if (worker === child) {
        worker = undefined;
        if (!stopping) respawn = later(() => start(), 2_000);
      }
    });
  };
  const stopWorker = async () => {
    cancel(respawn);
    cancel(trialDeadline);
    const child = worker, exited = workerExit;
    worker = undefined;
    if (!child) return;
    if (child.connected) child.disconnect();
    const hardStop = later(() => child.kill('SIGKILL'), 4_000);
    try { await exited; } finally { cancel(hardStop); }
  };
  function sendState() {
    if (!worker?.connected) return;
    try { worker.send({ companionSync: { ...sync } }, () => {}); }
    catch { /* Workers from older releases may have disconnected or ignore IPC. */ }
  }
  function publish(patch) {
    const next = { ...sync, ...patch };
    if (JSON.stringify(next) === JSON.stringify(sync)) return;
    sync = next;
    sendState();
  }
  function observe(tag) {
    // Coalesce recurring authenticated polls; refresh liveness at most six-hourly.
    if (observation?.displayRelease === tag && now() - Date.parse(observation.timestamp) < retryMs) return;
    observation = { displayRelease: tag, timestamp: new Date(now()).toISOString() };
    publish({ displayRelease: tag });
    const temporary = `${observationFile}.tmp`;
    try {
      writeFileSync(temporary, `${JSON.stringify(observation)}\n`, { mode: 0o600, flag: 'wx' });
      renameSync(temporary, observationFile);
    } catch {
      try { unlinkSync(temporary); } catch { /* best effort */ }
      log('Could not persist the authenticated display release.');
    }
  }
  function check() {
    if (stopping || installer) return;
    if (monotonic() - lastCheckAt >= 300_000) {
      lastCheckAt = monotonic();
      publish({ lastCheck: new Date(now()).toISOString() });
    }
    let state;
    try { state = readState(); }
    catch { publish({ autoUpdate: false, updateState: 'failed' }); return; }
    const enabled = Boolean(state.python && python && slotName.test(state.slot));
    publish({ autoUpdate: enabled });
    if (!enabled) { publish({ updateState: 'disabled' }); return; }
    if (state.trial) { publish({ updateState: 'waiting' }); return; }
    if (!observation || !validObservation(observation)
        || now() - Date.parse(observation.timestamp) > staleMs) {
      publish({ updateState: 'waiting' }); return;
    }
    const tag = observation.displayRelease;
    const current = state.tag?.replace(/^v/, '');
    if (!stableVersion(current)) { publish({ updateState: 'failed' }); return; }
    if (tag === current) { publish({ updateState: 'current' }); return; }
    if (!newer(tag, current)) { publish({ updateState: 'ahead' }); return; }
    if (monotonic() - lastAttempt < 300_000) return;
    lastAttempt = monotonic();
    publish({ lastCheck: new Date(now()).toISOString(), updateState: 'updating' });
    try { beginUpdate(tag, state); }
    catch {
      installer = undefined;
      publish({ updateState: 'failed' });
      log('Companion sync could not start.');
    }
  }
  function beginUpdate(tag, state) {
    const script = path.join(home, state.slot, 'scripts', 'release-install.py');
    const env = { ...process.env };
    for (const key of Object.keys(env)) {
      if (/^(NODE_OPTIONS|NODE_PATH|NODE_V8_COVERAGE|GH_TOKEN|GITHUB_TOKEN|METER_COMPANION_RELEASE)$/i.test(key)) delete env[key];
    }
    const child = spawnInstaller(python, ['-I', '-u', script, '--update-companion', '--version', tag, '--supervised-update', process.execPath], {
      cwd: home, env, ...backgroundProcessOptions(), stdio: ['pipe', 'pipe', logFd ?? 'inherit'],
    });
    installer = child;
    child.stdin.on('error', () => {});
    let failed = false;
    child.on('error', () => {
      failed = true;
      publish({ updateState: 'failed' });
      log('Companion sync could not start the configured Python executable.');
    });
    const timeout = later(() => { failed = true; child.kill(); }, 240_000);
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
      cancel(timeout);
      try {
        const committed = readState();
        const success = !failed && code === 0 && !committed.trial && committed.tag?.replace(/^v/, '') === tag;
        if (!stopping && !success && workerSlot !== committed.slot) {
          await stopWorker();
          start(); // Interrupted or unhealthy candidate falls back to committed release.
        }
        publish({ updateState: success ? (observation?.displayRelease === tag ? 'current' : 'waiting') : 'failed',
          ...(success ? { lastUpdate: new Date(now()).toISOString() } : {}) });
      } catch { publish({ updateState: 'failed' }); }
      finally { installer = undefined; }
    });
  }
  const shutdown = async () => {
    if (stopping) return;
    stopping = true;
    cancel(periodic);
    installer?.kill();
    await stopWorker();
  };
  signals.once('SIGINT', shutdown);
  signals.once('SIGTERM', shutdown);
  // Only an explicit manual manager restart can boot a manual trial. Interrupted
  // automatic trials are recovered from the committed record without guessing.
  start(!readState().trial?.supervised);
  check();
  const schedule = () => {
    periodic = later(() => { check(); schedule(); }, retryMs);
    periodic.unref?.();
  };
  schedule();
  return { shutdown };
}
