import test from 'node:test';
import assert from 'node:assert/strict';
import { EventEmitter } from 'node:events';
import { PassThrough } from 'node:stream';
import { mkdtempSync, readFileSync, writeFileSync, statSync, rmSync } from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { supervise } from '../scripts/companion-supervisor.mjs';

const SIX_HOURS = 6 * 3600_000;
const flush = async () => { for (let i = 0; i < 10; i++) await Promise.resolve(); };
async function fixture(t, { saved, state: extra = {}, spawnError = false } = {}) {
  const home = mkdtempSync(path.join(os.tmpdir(), 'companion-sync-owner-'));
  let clock = Date.parse('2026-12-01T00:00:00.000Z');
  const timers = new Map(), workers = [], installers = [];
  const state = { slot: 'slot-old', tag: '2.0.0', python: '/synthetic/python', ...extra };
  const save = (next) => writeFileSync(path.join(home, 'current.json'), JSON.stringify(next));
  save(state);
  if (saved) writeFileSync(path.join(home, 'companion-sync.json'), JSON.stringify(saved));
  function child() {
    const c = new EventEmitter();
    Object.assign(c, { connected: true, pid: 123, sent: [], stdin: new PassThrough(), stdout: new PassThrough(),
      send(message, callback) { this.sent.push(message); callback?.(); },
      disconnect() { this.connected = false; this.emit('exit', 0); },
      kill() { this.connected = false; this.emit('exit', 1); this.emit('close', 1); },
    });
    return c;
  }
  const control = await supervise(home, '/synthetic/python', undefined, {
    now: () => clock, monotonic: () => clock,
    signals: new EventEmitter(),
    setTimeout(fn, delay) { const id = { unref() {} }; timers.set(id, { fn, at: clock + delay }); return id; },
    clearTimeout(id) { timers.delete(id); },
    fork(...args) { const c = child(); c.args = args; workers.push(c); return c; },
    spawn(...args) { if (spawnError) throw Error('synthetic spawn failure'); const c = child(); c.args = args; installers.push(c); return c; },
  });
  t.after(async () => { await control.shutdown(); rmSync(home, { recursive: true, force: true }); });
  return { home, workers, installers, save, state,
    get status() { return workers.at(-1).sent.at(-1).companionSync; },
    message(value) { workers.at(-1).emit('message', value); },
    async tick(ms) {
      const end = clock + ms;
      while (true) {
        const due = [...timers].filter(([, v]) => v.at <= end).sort((a, b) => a[1].at - b[1].at)[0];
        if (!due) break;
        clock = due[1].at; timers.delete(due[0]); due[1].fn(); await flush();
      }
      clock = end; await flush();
    },
  };
}

test('authenticated stable observation only; private minimal persistence and no writes each poll', async (t) => {
  const f = await fixture(t);
  for (const displayRelease of [null, 'v2.0.1', '2.0.1-rc1', {}, '../bad']) f.message({ displayRelease });
  assert.equal(f.installers.length, 0);
  f.message({ displayRelease: '2.0.1' });
  const file = path.join(f.home, 'companion-sync.json');
  const before = statSync(file);
  assert.deepEqual(JSON.parse(readFileSync(file)), { displayRelease: '2.0.1', timestamp: '2026-12-01T00:00:00.000Z' });
  if (process.platform !== 'win32') assert.equal(before.mode & 0o777, 0o600);
  await f.tick(1000);
  for (let i = 0; i < 30; i++) f.message({ displayRelease: '2.0.1' });
  assert.equal(statSync(file).mtimeMs, before.mtimeMs);
  assert.equal(f.installers.length, 1);
  assert.equal(f.status.updateState, 'updating');
  assert.deepEqual(f.installers[0].args[1].slice(3, 7), ['--update-companion', '--version', '2.0.1', '--supervised-update']);
});

test('startup exact catchup retries six-hourly; manual IPC shares cooldown', async (t) => {
  const f = await fixture(t, { saved: { displayRelease: '2.0.2', timestamp: '2026-11-30T23:00:00.000Z' } });
  assert.equal(f.installers.length, 1);
  f.installers[0].emit('close', 1); await flush();
  assert.equal(f.status.updateState, 'failed');
  assert.equal(f.status.lastUpdate, null);
  for (let i = 0; i < 10; i++) f.message({ checkCompanion: true });
  assert.equal(f.installers.length, 1);
  await f.tick(300_000);
  f.message({ checkCompanion: true });
  assert.equal(f.installers.length, 2);
  f.installers[1].emit('close', 1); await flush();
  await f.tick(SIX_HOURS - 300_000);
  assert.equal(f.installers.length, 3);
  assert.equal(f.installers[2].args[1][5], '2.0.2');
});

test('stale/future/corrupt caches, unfinished trials and disabled installations never update', async (t) => {
  for (const options of [
    { saved: { displayRelease: '2.1.0', timestamp: '2026-11-01T00:00:00.000Z' } },
    { saved: { displayRelease: '2.1.0', timestamp: '2027-01-01T00:00:00.000Z' } },
    { saved: { displayRelease: '2.1.0', timestamp: 'bad' } },
    { state: { trial: { slot: 'slot-trial', tag: '2.1.0', until: 0, supervised: true } } },
    { state: { python: null } },
  ]) {
    const f = await fixture(t, options);
    f.message({ checkCompanion: true });
    await f.tick(SIX_HOURS);
    assert.equal(f.installers.length, 0);
    if (options.state) {
      f.message({ displayRelease: '2.1.0' });
      assert.equal(f.installers.length, 0);
    }
  }
});

test('current and ahead never roll back; ready and replacement workers receive state', async (t) => {
  const f = await fixture(t);
  f.message({ displayRelease: '2.0.0' }); assert.equal(f.status.updateState, 'current');
  f.message({ displayRelease: '1.9.9' }); assert.equal(f.status.updateState, 'ahead');
  f.message({ companionReady: true });
  const expected = f.status;
  f.workers[0].emit('exit', 1); await flush(); await f.tick(2000);
  assert.deepEqual(f.status, expected);
  f.workers[0].emit('message', { displayRelease: '9.0.0' });
  assert.equal(f.installers.length, 0);
  assert.equal(f.status.displayRelease, '1.9.9');
});

test('success requires exact committed tag without trial, not installer exit alone', async (t) => {
  for (const commit of ['none', 'trial', 'exact']) {
    const f = await fixture(t);
    f.message({ displayRelease: '2.0.1' });
    if (commit !== 'none') f.save({ ...f.state, tag: '2.0.1', ...(commit === 'trial' ? { trial: {} } : {}) });
    f.installers[0].emit('close', 0); await flush();
    assert.equal(f.status.updateState, commit === 'exact' ? 'current' : 'failed');
    assert.equal(f.status.lastUpdate, commit === 'exact' ? '2026-12-01T00:00:00.000Z' : null);
  }
});

test('restart handshake boots candidate then failed update restores committed worker', async (t) => {
  const f = await fixture(t);
  f.message({ displayRelease: '2.0.1' });
  f.save({ ...f.state, trial: { slot: 'slot-new', tag: '2.0.1', until: Date.parse('2026-12-01T00:01:00Z') / 1000, supervised: true } });
  f.installers[0].stdout.write('@companion-restart\n'); await flush();
  assert.match(f.workers.at(-1).args[0], /slot-new/);
  assert.equal(f.status.updateState, 'updating');
  f.save(f.state);
  f.installers[0].emit('close', 1); await flush();
  assert.match(f.workers.at(-1).args[0], /slot-old/);
  assert.equal(f.status.updateState, 'failed');
});


test('safe installer spawn failures and timeouts preserve live worker and never claim success', async (t) => {
  const broken = await fixture(t, { spawnError: true });
  broken.message({ displayRelease: '2.0.1' });
  assert.equal(broken.status.updateState, 'failed');
  assert.equal(broken.workers.length, 1);
  const f = await fixture(t);
  f.message({ displayRelease: '2.0.1' });
  await f.tick(240_000);
  assert.equal(f.status.updateState, 'failed');
  assert.equal(f.status.lastUpdate, null);
  assert.equal(f.workers.length, 1);
  f.message({ companionReady: true });
  assert.equal(f.status.updateState, 'failed');
  for (const key of ['lastCheck', 'lastUpdate']) {
    assert.ok(f.status[key] === null || new Date(f.status[key]).toISOString() === f.status[key]);
  }
});
