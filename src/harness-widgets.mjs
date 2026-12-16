import { createHash } from 'node:crypto';
import { mkdir, open, rename, writeFile } from 'node:fs/promises';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const DAY = 86400000, HOUR = 3600000, LIMIT = 128 * 1024;
const hash = value => createHash('sha256').update(value).digest('hex');
const clean = (s, n) => String(s ?? '').replace(/[^\x20-\x7e]|[|~]/g, '').slice(0, n);
const widget = (value, label, detail = '', note = '', extra = {}) => ({
  value: clean(value, 12), label: clean(label, 26), detail: clean(detail, 28), note: clean(note, 28), ...extra,
});
const missing = label => widget('Unavailable', label, 'No fresh measurement', '', { stale: true });
const duration = ms => ms <= 0 ? 'Now' : ms < HOUR ? `${Math.ceil(ms / 60000)}m` : ms < DAY ? `${(ms / HOUR).toFixed(1)}h` : `${(ms / DAY).toFixed(1)}d`;
async function readBounded(file) {
  const handle = await open(file, 'r');
  try {
    if ((await handle.stat()).size > LIMIT) throw new Error('oversize');
    const buffer = Buffer.alloc(LIMIT + 1);
    const { bytesRead } = await handle.read(buffer, 0, buffer.length, 0);
    if (bytesRead > LIMIT) throw new Error('oversize');
    return JSON.parse(buffer.subarray(0, bytesRead).toString());
  } finally { await handle.close(); }
}
async function atomic(file, data) {
  await mkdir(path.dirname(file), { recursive: true, mode: 0o700 });
  const temp = `${file}.${process.pid}.tmp`;
  await writeFile(temp, JSON.stringify(data), { mode: 0o600 });
  await rename(temp, file);
}
const validEvent = (e, time) => e && /^[a-f0-9]{64}$/.test(e.id) &&
  ['working', 'needs_input', 'finished'].includes(e.type) && Number.isFinite(e.at) && e.at <= time && time - e.at <= DAY;

/** No account discovery or transcript access. All I/O is asynchronous and bounded. */
export function createHarnessWidgets({ stateDirectory, now = Date.now, staleAfterMs = 600000,
  sessionTtlMs = 1800000, claudeIdentity = null } = {}) {
  let records = {}, events = [], loaded = false, ioError = false, lastSave = -Infinity, lastRead = -Infinity;
  let pending = Promise.resolve();
  const file = stateDirectory && path.join(stateDirectory, 'harness-widgets.json');
  const eventFile = stateDirectory && path.join(stateDirectory, 'harness-events.json');
  const ready = (async () => {
    if (file) try {
      const saved = await readBounded(file);
      if (saved.v === 1 && Array.isArray(saved.records)) for (const r of saved.records.slice(-32)) {
        if (/^[a-f0-9]{64}$/.test(r.id) && Number.isFinite(r.at) && Number.isFinite(r.used) &&
            r.used >= 0 && r.used <= 100 && Number.isFinite(r.reset) && Array.isArray(r.bins)) {
          records[r.id] = { id: r.id, at: r.at, used: r.used, reset: r.reset,
            startAt: Number.isFinite(r.startAt) && r.startAt <= r.at ? r.startAt : r.at,
            startUsed: Number.isFinite(r.startUsed) && r.startUsed >= 0 && r.startUsed <= r.used ? r.startUsed : r.used, bins: r.bins.filter(b => Array.isArray(b) && b.length === 2 &&
            Number.isInteger(b[0]) && Number.isFinite(b[1]) && b[1] >= 0 && b[1] <= 10000).slice(-84) };
        }
      }
    } catch (e) { if (e.code !== 'ENOENT') ioError = true; }
    loaded = true;
  })();
  function recordEvent({ sessionId, type, at = now() } = {}) {
    if (typeof sessionId !== 'string' || !sessionId.length || sessionId.length > 256) return false;
    const e = { id: hash(sessionId), type, at };
    if (!validEvent(e, now())) return false;
    events = [...events.filter(v => v.id !== e.id && validEvent(v, now())), e].slice(-128);
    return true;
  }
  function save(force = false) {
    if (!loaded || !file || (!force && now() - lastSave < 30000)) return pending;
    lastSave = now();
    const data = { v: 1, records: Object.values(records).slice(-32) };
    pending = pending.then(() => atomic(file, data)).catch(() => { ioError = true; });
    return pending;
  }
  function snapshot({ accounts = [], snapshot: usage = null, claude = null } = {}, pages = '') {
    const time = now(), bucket = Math.floor(time / (2 * HOUR));
    if (loaded && eventFile && time - lastRead >= 5000) {
      lastRead = time;
      pending = pending.then(async () => {
        try {
          const data = await readBounded(eventFile);
          if (data.v === 1 && Array.isArray(data.events)) {
            for (const e of data.events.slice(-128)) if (validEvent(e, now())) {
              const old = events.find(v => v.id === e.id);
              if (!old || old.at < e.at) events = [...events.filter(v => v.id !== e.id), e].slice(-128);
            }
          }
        } catch { /* Missing hooks are unavailable, never inferred idle. */ }
      });
    }
    const sources = accounts.slice(0, 32).map((a, i) => ({ usage: a.usage, status: a.status,
      name: `Codex ${i + 1}`, identity: a.usage?.account?.email ? `${a.id}:${a.usage.account.email}` : null }));
    if (!sources.length && usage) sources.push({ usage, status: 'ok', name: 'Codex', identity: usage.account?.email ?? null });
    if (claude?.windows) {
      const w = claude.windows.five_hour ?? claude.windows.seven_day;
      if (w && Number.isFinite(claude.capturedAt) && Math.abs(claude.capturedAt * 1000) <= 8640000000000000) sources.push({ name: 'Claude', status: claude.status, identity: claudeIdentity,
        usage: { capturedAt: new Date(claude.capturedAt * 1000).toISOString(), preferred: {
          limitId: claude.windows.five_hour ? 'five_hour' : 'seven_day', primary: {
            usedPercent: w.used_percentage, resetsAt: w.resets_at,
            windowDurationMins: claude.windows.five_hour ? 300 : 10080 } } } });
    }
    const measured = sources.map(s => {
      const w = s.usage?.preferred?.primary, at = Date.parse(s.usage?.capturedAt);
      const fresh = s.status === 'ok' && Number.isFinite(at) && at <= time && time - at <= staleAfterMs &&
        Number.isFinite(w?.usedPercent) && w.usedPercent >= 0 && w.usedPercent <= 100 &&
        Number.isFinite(w.resetsAt) && w.resetsAt * 1000 > time;
      let record, rate;
      if (fresh && loaded && s.identity) {
        const id = hash(JSON.stringify([s.name === 'Claude' ? 'claude' : 'codex', s.identity,
          s.usage.preferred.limitId ?? 'primary', w.windowDurationMins]));
        record = records[id];
        if (!record) record = records[id] = { id, at, used: w.usedPercent, reset: w.resetsAt, startAt: at, startUsed: w.usedPercent, bins: [] };
        if (at > record.at) {
          const continuous = record.reset === w.resetsAt && w.usedPercent >= record.used && at - record.at <= staleAfterMs;
          if (!continuous) { record.startAt = at; record.startUsed = w.usedPercent; }
          const delta = continuous ? w.usedPercent - record.used : 0;
          record.bins = record.bins.filter(b => b[0] >= bucket - 83 && b[0] <= bucket);
          // Attribute only short, observed intervals to their ending bucket.
          if (continuous) {
            const b = Math.floor(at / (2 * HOUR));
            const bin = record.bins.find(v => v[0] === b);
            if (bin) bin[1] += delta; else record.bins.push([b, delta]);
          }
          Object.assign(record, { at, used: w.usedPercent, reset: w.resetsAt });
        }
        if (at - record.startAt >= 60000) rate = (w.usedPercent - record.startUsed) / ((at - record.startAt) / HOUR);
      }
      return { ...s, w, fresh, record, rate };
    });
    records = Object.fromEntries(Object.values(records).filter(r => time - r.at < 7 * DAY && r.at <= time).slice(-32).map(r => [r.id, r]));
    void save();
    const s = measured.find(v => v.fresh) ?? measured[0];
    const out = {};
    for (const key of new Set(String(pages))) {
      let result;
      if (key === 'A' || key === 'S') {
        const recent = events.filter(e => validEvent(e, time) && time - e.at <= sessionTtlMs);
        const active = recent.filter(e => e.type !== 'finished');
        result = !recent.length ? missing(key === 'A' ? 'Agent status' : 'Coding sessions') : key === 'S'
          ? widget(active.length, 'Coding sessions', 'Reported active sessions', 'Hook heartbeat required')
          : widget(active.some(e => e.type === 'needs_input') ? 'Needs input' : active.length ? 'Working' : 'Finished', 'Agent status', `${active.length} active sessions`, 'Metadata hooks only');
      } else if ('BFHRPMCT'.includes(key)) {
        result = missing(({ B: 'Burn rate', F: 'Quota forecast', H: '7 day usage', R: 'Reset countdown', P: 'Usage pace', M: 'Account remaining', C: 'Provider comparison', T: 'Activity heatmap' })[key]);
        if (s?.fresh) {
          const remaining = 100 - s.w.usedPercent, resetMs = s.w.resetsAt * 1000 - time;
          if (key === 'B') result = s.rate == null ? widget('Collecting', 'Burn rate', 'Need 1 minute of samples') : widget(`${s.rate.toFixed(1)}pp/h`, 'Burn rate', s.name, 'Observed quota points/hour');
          if (key === 'R') result = widget(duration(resetMs), 'Reset countdown', s.name, 'Primary quota window');
          if (key === 'F') {
            if (remaining === 0) result = widget('Exhausted', 'Quota forecast', `Reset in ${duration(resetMs)}`);
            else if (s.rate == null) result = widget('Collecting', 'Quota forecast', 'Need observed burn rate');
            else { const exhaustion = s.rate > 0 ? remaining / s.rate * HOUR : Infinity;
              result = widget(exhaustion < resetMs ? duration(exhaustion) : 'Reset first', 'Quota forecast', `Reset in ${duration(resetMs)}`, 'Assumes observed pace'); }
          }
          if (key === 'P' && Number.isFinite(s.w.windowDurationMins) && s.w.windowDurationMins > 0) {
            const target = Math.max(0, Math.min(100, 100 * (1 - resetMs / (s.w.windowDurationMins * 60000))));
            result = widget(`${Math.round(s.w.usedPercent)}% used`, 'Usage pace', `Target ${Math.round(target)}% used`, 'Linear window budget');
          }
          if (key === 'M') {
            const chosen = measured[Math.floor(time / 5000) % measured.length];
            result = chosen.fresh ? widget(`${Math.round(100 - chosen.w.usedPercent)}% left`, 'Account remaining', chosen.name, `${measured.length} accounts; 5s cycle`) : missing(chosen.name);
          }
          if (key === 'C') {
            const codex = measured.find(v => v.name.startsWith('Codex') && v.fresh), cl = measured.find(v => v.name === 'Claude' && v.fresh);
            result = codex && cl ? widget('Remaining', 'Provider comparison', `Codex ${Math.round(100 - codex.w.usedPercent)}% Claude ${Math.round(100 - cl.w.usedPercent)}%`, 'Separate primary quotas') : missing('Provider comparison');
          }
          if (key === 'H' || key === 'T') {
            const bins = s.record?.bins ?? [], day = Math.floor(time / DAY);
            const start = key === 'T' ? bucket - 83 : (day - 6) * 12;
            const coverage = Array.from({ length: 84 }, (_, i) => bins.find(b => b[0] === start + i));
            const days = Array.from({ length: 7 }, (_, i) => coverage.slice(i * 12, i * 12 + 12));
            const complete = key === 'T' ? coverage.every(Boolean) : days.every(d => d.some(Boolean));
            const digit = v => String(Math.min(9, Math.floor(v / 10)));
            result = widget(complete ? 'Observed' : 'Collecting', key === 'H' ? '7 day usage' : 'Activity heatmap', s.name, 'UTC; observed quota points', complete ? { chart: key === 'H'
              ? days.map(d => digit(d.reduce((n, b) => n + (b?.[1] ?? 0), 0))).join('')
              : coverage.map(b => digit(b[1])).join('') } : {});
          }
        }
      }
      if (result) { if (ioError) result.note = 'History storage unavailable'; out[key] = result; }
    }
    return out;
  }
  return { snapshot, recordEvent, ready, flush: async () => { await ready; await save(true); await pending; } };
}

// Runnable metadata-only hook; no transcript parsing or process enumeration.
if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const [directory, sessionId, type] = process.argv.slice(2);
  if (!directory || !sessionId || !['working', 'needs_input', 'finished'].includes(type)) {
    process.stderr.write('Usage: node src/harness-widgets.mjs STATE_DIR SESSION_ID working|needs_input|finished\n');
    process.exitCode = 2;
  } else {
    const file = path.join(directory, 'harness-events.json'), time = Date.now();
    let events = [];
    try { events = (await readBounded(file)).events.filter(e => validEvent(e, time)); } catch {}
    const id = hash(sessionId);
    await atomic(file, { v: 1, events: [...events.filter(e => e.id !== id), { id, type, at: time }].slice(-128) });
  }
}
