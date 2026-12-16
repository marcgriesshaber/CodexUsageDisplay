import test from 'node:test';
import assert from 'node:assert/strict';
import { mkdtemp, readFile, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { execFile } from 'node:child_process';
import { promisify } from 'node:util';
import { createHarnessWidgets } from '../src/harness-widgets.mjs';
const H = 3600000, D = H * 24, base = Date.UTC(2026, 0, 1);
function fixture(time, used = 20, reset = (base + 5 * H) / 1000, email = 'synthetic@example.invalid') {
  const usage = { capturedAt: new Date(time).toISOString(), account: { email }, preferred: {
    limitId: 'codex', primary: { usedPercent: used, resetsAt: reset, windowDurationMins: 300 } } };
  return { snapshot: usage, accounts: [{ id: 'fixture', status: 'ok', usage }] };
}
test('accurate observed rate, forecast, pace and reset; repeat panel calls do not add usage', async () => {
  let time = base;
  const w = createHarnessWidgets({ now: () => time, staleAfterMs: 2 * H }); await w.ready;
  assert.equal(w.snapshot(fixture(time), 'B').B.value, 'Collecting');
  time += H;
  const input = fixture(time, 40);
  const a = w.snapshot(input, 'BFRP');
  assert.equal(a.B.value, '20.0pp/h');
  assert.equal(a.F.value, '3.0h');
  assert.equal(a.R.value, '4.0h');
  assert.equal(a.P.detail, 'Target 20% used');
  assert.deepEqual(w.snapshot(input, 'BFRP'), a);
  time += H;
  assert.equal(w.snapshot(fixture(time, 40), 'F').F.value, 'Reset first');
});
test('missing, expired, malformed and stale values never imply full quota', async () => {
  let time = base;
  const w = createHarnessWidgets({ now: () => time }); await w.ready;
  for (const input of [{}, fixture(time, null), fixture(time, 101), fixture(time, 20, time / 1000)]) {
    assert.equal(w.snapshot(input, 'BFRPMCHT').R.stale, true);
  }
  const input = fixture(time); time += H;
  assert.equal(w.snapshot(input, 'R').R.value, 'Unavailable');
  assert.equal(w.snapshot({}, 'AS').A.value, 'Unavailable');
  assert.deepEqual(w.snapshot({}, 'XYZ'), {});
});
test('resets, identity changes and observation gaps restart rate collection', async () => {
  let time = base;
  const w = createHarnessWidgets({ now: () => time }); await w.ready;
  w.snapshot(fixture(time), 'B'); time += 60000;
  assert.equal(w.snapshot(fixture(time, 30), 'B').B.value, '600.0pp/h');
  time += 60000;
  assert.equal(w.snapshot(fixture(time, 5, (base + 6 * H) / 1000), 'B').B.value, 'Collecting');
  time += 60000;
  assert.equal(w.snapshot(fixture(time, 20, undefined, 'other@example.invalid'), 'B').B.value, 'Collecting');
  time += H;
  assert.equal(w.snapshot(fixture(time, 25), 'B').B.value, 'Collecting');
});
test('account rotation, provider comparison and strict wire bounds', async () => {
  let time = base;
  const w = createHarnessWidgets({ now: () => time }); await w.ready;
  const input = fixture(time);
  input.accounts.push({ ...fixture(time, 80).accounts[0], id: 'two' });
  input.claude = { status: 'ok', capturedAt: time / 1000, windows: { five_hour: { used_percentage: 50, resets_at: time / 1000 + 1000 } } };
  assert.equal(w.snapshot(input, 'C').C.detail, 'Codex 80% Claude 50%');
  assert.equal(w.snapshot(input, 'M').M.detail, 'Codex 1');
  time += 5000;
  assert.equal(w.snapshot(input, 'M').M.detail, 'Codex 2');
  for (const item of Object.values(w.snapshot(input, 'BFHRPMC TAS'))) {
    for (const [key, max] of [['value', 12], ['label', 26], ['detail', 28], ['note', 28]]) {
      assert.ok(item[key].length <= max); assert.match(item[key], /^[\x20-\x7e]*$/); assert.doesNotMatch(item[key], /[|~]/);
    }
  }
});
test('bounded persisted aggregates restore without identity or content retention', async () => {
  const dir = await mkdtemp(path.join(tmpdir(), 'widgets-'));
  try {
    let time = base;
    const w = createHarnessWidgets({ stateDirectory: dir, now: () => time }); await w.ready;
    w.snapshot(fixture(time), 'B'); time += 60000;
    w.snapshot(fixture(time, 25), 'B'); await w.flush();
    const raw = await readFile(path.join(dir, 'harness-widgets.json'), 'utf8');
    assert.doesNotMatch(raw, /synthetic|example|fixture|email/);
    const restored = createHarnessWidgets({ stateDirectory: dir, now: () => time }); await restored.ready;
    assert.equal(restored.snapshot(fixture(time, 25), 'B').B.value, '300.0pp/h');
    await restored.flush();
  } finally { await rm(dir, { recursive: true, force: true }); }
});
test('seven-day history and 84 bucket heatmap use measured deltas only', async () => {
  let time = base;
  const w = createHarnessWidgets({ now: () => time, staleAfterMs: 3 * H }); await w.ready;
  const reset = (base + 10 * D) / 1000;
  assert.equal(w.snapshot(fixture(time, 0, reset), 'HT').H.chart, undefined);
  for (let i = 0; i <= 84; i++) {
    time = base + i * 2 * H;
    w.snapshot(fixture(time, i, reset), 'HT');
  }
  const result = w.snapshot(fixture(time, 84, reset), 'HT');
  assert.match(result.H.chart, /^[0-9]{7}$/);
  assert.match(result.T.chart, /^[0-9]{84}$/);
  assert.equal(result.T.chart, '0'.repeat(84)); // each observed delta <10pp
});
test('metadata hooks reflect real reported transitions, expire, and CLI runs', async () => {
  let time = base;
  const w = createHarnessWidgets({ now: () => time }); await w.ready;
  assert.equal(w.recordEvent({ sessionId: 'synthetic', type: 'prompt', content: 'ignored' }), false);
  assert.ok(w.recordEvent({ sessionId: 'synthetic', type: 'working', content: 'ignored' }));
  assert.equal(w.snapshot({}, 'AS').A.value, 'Working');
  assert.equal(w.snapshot({}, 'AS').S.value, '1');
  w.recordEvent({ sessionId: 'synthetic', type: 'needs_input' });
  assert.equal(w.snapshot({}, 'A').A.value, 'Needs input');
  w.recordEvent({ sessionId: 'synthetic', type: 'finished' });
  assert.equal(w.snapshot({}, 'AS').A.value, 'Finished');
  assert.equal(w.snapshot({}, 'AS').S.value, '0');
  time += H; assert.equal(w.snapshot({}, 'AS').S.value, 'Unavailable');
  const dir = await mkdtemp(path.join(tmpdir(), 'widgets-hook-'));
  try {
    await promisify(execFile)(process.execPath, ['src/harness-widgets.mjs', dir, 'synthetic-hook', 'working']);
    const live = createHarnessWidgets({ stateDirectory: dir }); await live.ready;
    live.snapshot({}, 'AS'); await live.flush();
    assert.equal(live.snapshot({}, 'AS').A.value, 'Working');
    assert.doesNotMatch(await readFile(path.join(dir, 'harness-events.json'), 'utf8'), /synthetic-hook/);
    await live.flush();
  } finally { await rm(dir, { recursive: true, force: true }); }
});
