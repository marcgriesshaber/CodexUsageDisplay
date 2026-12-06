import { execFile } from 'node:child_process';
import { promisify } from 'node:util';
import { mkdir, readFile, rename, rm, writeFile } from 'node:fs/promises';
import { randomUUID } from 'node:crypto';
import path from 'node:path';
import os from 'node:os';
import { defaultStateDirectory } from './host-identity.mjs';

const run = promisify(execFile);
const periods = { five_hour: 300, seven_day: 10080 };
const file = dir => path.join(dir, 'claude-quota.json');

export function quotaWindows(limits, now) {
  const result = {};
  for (const key of Object.keys(periods)) {
    const w = limits?.[key];
    if (!Number.isFinite(w?.used_percentage) || w.used_percentage < 0 || w.used_percentage > 100) continue;
    if (w.resets_at != null && (!Number.isSafeInteger(w.resets_at) || w.resets_at <= now / 1000)) continue;
    result[key] = { used_percentage: w.used_percentage, resets_at: w.resets_at ?? null };
  }
  return result;
}

export async function recordQuota(input, dir = defaultStateDirectory(), now = Date.now()) {
  const windows = quotaWindows(input?.rate_limits, now);
  // Repainting an unchanged status line is not a new provider observation.
  const old = await readFile(file(dir), 'utf8').then(JSON.parse).catch(() => null);
  if (JSON.stringify(old?.windows) === JSON.stringify(windows)) return;
  await mkdir(dir, { recursive: true, mode: 0o700 });
  const tmp = `${file(dir)}.${randomUUID()}.tmp`;
  try {
    await writeFile(tmp, JSON.stringify({ at: now, windows }), { mode: 0o600, flag: 'wx' });
    await rename(tmp, file(dir));
  } finally { await rm(tmp, { force: true }); }
}

export async function claudeAuth(execute = run) {
  const name = process.platform === 'win32' ? 'claude.exe' : 'claude';
  const native = path.join(os.homedir(), '.local', 'bin', name);
  const override = process.env.CLAUDE_EXECUTABLE;
  if (override && !path.isAbsolute(override)) return 'unavailable';
  const candidates = override ? [override] : [native, ...(process.env.PATH ?? '').split(path.delimiter)
    .filter(p => path.isAbsolute(p)).map(p => path.join(p, name))];
  for (const cmd of new Set(candidates)) {
    try {
      const { stdout } = await execute(cmd, ['auth', 'status'], { timeout: 5000, windowsHide: true, maxBuffer: 32768 });
      const auth = JSON.parse(stdout);
      if (auth.loggedIn !== true) return auth.loggedIn === false ? 'signed-out' : 'unavailable';
      return auth.authMethod === 'claude.ai' ? 'subscription' : 'unsupported';
    } catch (e) {
      if (e.code === 'ENOENT') continue;
      if (e.code === 1) {
        try { if (JSON.parse(e.stdout).loggedIn === false) return 'signed-out'; } catch { /* not an auth response */ }
      }
      return 'unavailable';
    }
  }
  return 'not-installed';
}

export async function claudeState(auth, dir = defaultStateDirectory(), now = Date.now()) {
  if (auth !== 'subscription') {
    if (['not-installed', 'signed-out', 'unsupported'].includes(auth)) await rm(file(dir), { force: true });
    return { status: auth };
  }
  const sample = await readFile(file(dir), 'utf8').then(JSON.parse).catch(() => null);
  if (!Number.isSafeInteger(sample?.at) || sample.at <= 0 || sample.at > now) return { status: 'waiting' };
  const windows = quotaWindows(sample.windows, now);
  if (!Object.keys(windows).length) return { status: 'waiting' };
  return { status: now - sample.at > 600000 ? 'stale' : 'ok', capturedAt: Math.floor(sample.at / 1000), windows };
}

export function currentClaude(state, now = Date.now()) {
  if (!state.windows) return state;
  const windows = quotaWindows(state.windows, now);
  if (!Object.keys(windows).length) return { status: 'waiting' };
  return { ...state, windows, status: now / 1000 - state.capturedAt > 600 ? 'stale' : state.status };
}

export function claudeAccount(state) {
  const buckets = Object.fromEntries(Object.entries(state.windows ?? {}).map(([key, w]) => [key, {
    limitId: key, limitName: key === 'five_hour' ? '5-hour limit' : '7-day limit',
    primary: { usedPercent: w.used_percentage, remainingPercent: 100 - w.used_percentage,
      windowDurationMins: periods[key], resetsAt: w.resets_at },
  }]));
  const preferred = buckets.five_hour ?? buckets.seven_day;
  return { id: '@claude', label: 'Claude Code', status: state.status,
    usage: preferred ? { capturedAt: new Date(state.capturedAt * 1000).toISOString(),
      account: { type: 'claude.ai' }, preferred, buckets } : null };
}
