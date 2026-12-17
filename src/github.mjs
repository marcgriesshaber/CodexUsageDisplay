import { readFileSync, writeFileSync, unlinkSync, statSync } from 'node:fs';
import { execFile } from 'node:child_process';
import { promisify } from 'node:util';


async function cliToken() {
  const env = { ...process.env, GH_PROMPT_DISABLED: '1', GH_NO_UPDATE_NOTIFIER: '1' };
  delete env.GH_TOKEN; delete env.GITHUB_TOKEN;
  try {
    const { stdout } = await promisify(execFile)('gh', ['auth', 'token', '--hostname', 'github.com'],
      { timeout: 6000, windowsHide: true, maxBuffer: 4096, env });
    return stdout.trim();
  } catch (error) {
    if (error.code === 1 && !error.killed) return '';
    throw error;
  }
}
const validToken = t => typeof t === 'string' && /^[\x21-\x7e]{1,2048}$/.test(t);
const username = s => typeof s === 'string' && /^[a-z\d](?:[a-z\d-]{0,37}[a-z\d])?$/i.test(s) && !s.includes('--');
const integer = n => Number.isSafeInteger(n) && n >= 0;
const stale = Symbol('stale');

// No network activity is awaited by action/snapshot. Timers are unref'ed; gh-off
// also acts as disposal. Persistence contains only login and mode, never credentials.
export function createGitHub({ fetchImpl = globalThis.fetch, path, now = Date.now,
  getCliToken = cliToken, readToken = process.env.METER_GITHUB_READ_TOKEN, clientId = process.env.METER_GITHUB_CLIENT_ID,
  setTimeoutImpl = setTimeout, clearTimeoutImpl = clearTimeout,
  refreshMs = 300000, timeoutMs = 10000 } = {}) {
  refreshMs = Math.max(60000, Math.min(3600000, refreshMs || 300000));
  timeoutMs = Math.max(100, Math.min(30000, timeoutMs || 10000));
  let value = { state: 'off' }, generation = 0, timer, token, tokenUntil = Infinity, verified, mode;
  const active = new Set();
  const check = g => { if (g !== generation) throw stale; };
  function reset() {
    generation++; clearTimeoutImpl(timer); timer = undefined;
    for (const c of active) c.abort();
    active.clear(); token = undefined; tokenUntil = Infinity; verified = undefined; mode = undefined;
  }
  function persist(login, connectionMode) {
    if (!path) return;
    try { if (login) writeFileSync(path, JSON.stringify({ login, ...(connectionMode ? { mode: connectionMode } : {}) }), { mode: 0o600 }); else unlinkSync(path); } catch { /* Optional local persistence is best effort. */ }
  }
  function later(g, fn, delay) {
    check(g); timer = setTimeoutImpl(() => { if (g === generation) void fn(); }, delay); timer?.unref?.();
  }
  async function request(g, url, fields, bearer) {
    check(g);
    const target = new URL(url);
    if (target.origin !== 'https://api.github.com' && !(target.origin === 'https://github.com' && ['/login/device/code', '/login/oauth/access_token'].includes(target.pathname) && fields && !bearer)) throw new Error('origin');
    const controller = new AbortController(); active.add(controller);
    let deadline;
    try {
      const result = await Promise.race([
        (async () => {
          const headers = { Accept: 'application/json' };
          if (bearer) headers.Authorization = `Bearer ${bearer}`;
          if (fields) headers['Content-Type'] = 'application/x-www-form-urlencoded';
          const response = await fetchImpl(url, { method: fields ? 'POST' : 'GET', headers,
            ...(fields ? { body: new URLSearchParams(fields).toString() } : {}),
            redirect: 'error', signal: controller.signal });
          check(g);
          if (response.redirected || (response.url && response.url !== url)) throw new Error('redirect');
          if (!response.ok) { const error = new Error('request'); error.status = response.status; error.revoked = response.status === 401 || response.status === 403; throw error; }
          const scopes = response.headers?.get('x-oauth-scopes');
          if ((!bearer || mode === 'device') && scopes?.trim()) throw new Error('scopes');
          if (+response.headers?.get('content-length') > 65536) throw new Error('size');
          let text = '';
          if (!response.body?.getReader) throw new Error('body');
          const reader = response.body.getReader();
          try {
            let size = 0;
            const decoder = new TextDecoder();
            for (;;) {
              const { done, value: chunk } = await reader.read();
              check(g); if (done) break;
              size += chunk.byteLength; if (size > 65536) throw new Error('size');
              text += decoder.decode(chunk, { stream: true });
            }
            text += decoder.decode();
          } finally { await reader.cancel().catch(() => {}); }
          check(g); return JSON.parse(text);
        })(),
        new Promise((_, reject) => { deadline = setTimeoutImpl(() => { controller.abort(); reject(new Error('timeout')); }, timeoutMs); deadline?.unref?.(); }),
      ]);
      check(g); return result;
    } finally { clearTimeoutImpl(deadline); active.delete(controller); }
  }
  function fail(g) {
    if (g !== generation) return;
    value = value.prs !== undefined ? { ...value, state: 'cached' } : { state: 'error', ...(value.login ? { login: value.login } : {}) };
    if (value.login) later(g, () => refresh(g, value.login), Math.min(refreshMs, tokenUntil - now()));
  }
  function invalidate(g, state, login) {
    if (g !== generation) return;
    reset(); value = { state, ...(login ? { login } : {}) }; persist();
  }
  function expire(g, login) {
    const renew = mode === 'device';
    invalidate(g, 'expired', login);
    if (renew) void authorize(generation, clientId, login);
  }
  function credential() {
    if (token && now() >= tokenUntil) expire(generation, verified);
    return token && verified ? { token, generation } : undefined;
  }
  async function refresh(g, login, initialIdentity) {
    try {
      check(g);
      if (token && now() >= tokenUntil) {
        expire(g, login);
        return;
      }
      // Respect CLI sign-out/account changes without silently following a new identity.
      if (!initialIdentity && mode === 'cli') {
        let current;
        try { current = await getCliToken(); } catch (e) { return invalidate(g, e.code === 'ENOENT' ? 'missing' : 'error'); }
        check(g);
        if (!current) return invalidate(g, 'signin');
        if (current !== token) return invalidate(g, 'error');
      }
      const identity = initialIdentity ?? await request(g, `https://api.github.com/${token ? 'user' : `users/${encodeURIComponent(login)}`}`, null, token);
      check(g);
      if (!username(identity.login) || identity.type !== 'User' || identity.login.toLowerCase() !== login.toLowerCase()) { const error = new Error('identity'); error.revoked = true; throw error; }
      if (token) verified = identity.login;
      const result = { state: 'connected', login: identity.login, ...(verified ? { authenticated: true } : {}) };
      for (const [count, repo, num, query] of [
        ['prs', 'prRepo', 'prNum', `is:pr author:${login}`],
        ['reviews', 'reviewRepo', 'reviewNum', `is:pr review-requested:${login}`],
        ['issues', 'issueRepo', 'issueNum', `is:issue assignee:${login}`],
      ]) {
        const params = new URLSearchParams({ q: `${verified ? '' : 'is:public '}is:open ${query}`, sort: 'updated', order: 'desc', per_page: '1' });
        // Public searches deliberately never receive a token.
        const data = await request(g, `https://api.github.com/search/issues?${params}`, null, verified ? token : undefined);
        if (!integer(data.total_count) || data.incomplete_results !== false || !Array.isArray(data.items) || data.items.length > 1 || (data.total_count === 0) !== (data.items.length === 0)) throw new Error('search');
        result[count] = data.total_count;
        if (data.items.length) {
          const item = data.items[0];
          const match = /^https:\/\/api\.github\.com\/repos\/[A-Za-z\d_.-]+\/([A-Za-z\d_.-]+)$/.exec(item.repository_url);
          if (!match || !integer(item.number) || item.number === 0) throw new Error('item');
          result[repo] = verified ? 'Latest' : match[1].slice(0, 22); result[num] = item.number;
        }
      }
      check(g);
      if (token && now() >= tokenUntil) { expire(g, login); return; }
      value = result; persist(result.login, mode);
      later(g, () => refresh(g, result.login), Math.min(refreshMs, tokenUntil - now()));
    } catch (error) {
      if (g !== generation) return;
      if (mode === 'cli' && error.status === 401) invalidate(g, 'signin');
      else if (token && (error.revoked || !verified)) invalidate(g, 'error', login);
      else fail(g);
    }
  }
  async function authorize(g, clientId, expectedLogin) {
    try {
      const device = await request(g, 'https://github.com/login/device/code', { client_id: clientId });
      check(g);
      if (!/^[A-Za-z\d-]{4,16}$/.test(device.user_code) || !/^[A-Za-z\d_-]{20,256}$/.test(device.device_code) || device.verification_uri !== 'https://github.com/login/device' || !integer(device.expires_in) || device.expires_in < 1 || device.expires_in > 1800 || !integer(device.interval) || device.interval < 1 || device.interval > 60) throw new Error('device');
      const expires = now() + device.expires_in * 1000;
      let interval = Math.max(5, device.interval) * 1000;
      value = { state: 'pending', code: device.user_code };
      const poll = async () => {
        try {
          check(g);
          if (now() >= expires) { value = { state: 'expired' }; return; }
          const data = await request(g, 'https://github.com/login/oauth/access_token', { client_id: clientId, device_code: device.device_code, grant_type: 'urn:ietf:params:oauth:grant-type:device_code' });
          check(g);
          if (now() >= expires) { value = { state: 'expired' }; return; }
          if (data.error === 'authorization_pending' || data.error === 'slow_down') {
            if (data.error === 'slow_down') interval += 5000;
            later(g, poll, Math.min(interval, expires - now())); return;
          }
          if (data.error === 'access_denied' || data.error === 'expired_token') { value = { state: data.error === 'access_denied' ? 'denied' : 'expired' }; return; }
          if (data.error || (data.scope !== undefined && data.scope !== '') || data.token_type?.toLowerCase() !== 'bearer' || !validToken(data.access_token)) throw new Error('token');
          token = data.access_token; mode = 'device';
          if (data.expires_in !== undefined) {
            if (!integer(data.expires_in) || data.expires_in < 1) throw new Error('expiry');
            tokenUntil = now() + Math.min(data.expires_in, 86400) * 1000;
          }
          const user = await request(g, 'https://api.github.com/user', null, token);
          check(g);
          if (!username(user.login) || user.type !== 'User' || (expectedLogin && user.login.toLowerCase() !== expectedLogin.toLowerCase())) throw new Error('identity');
          verified = user.login;
          value = { state: 'loading', login: user.login, authenticated: true };
          await refresh(g, user.login, user);
        } catch { if (g === generation) { invalidate(g, 'error'); } }
      };
      later(g, poll, Math.min(interval, expires - now()));
    } catch { if (g === generation) value = { state: 'error' }; }
  }
  async function authenticate(g, candidate, connectionMode, expectedLogin) {
    try {
      check(g);
      if (!validToken(candidate)) throw new Error('token');
      const user = await request(g, 'https://api.github.com/user', null, candidate);
      check(g);
      if (!username(user.login) || user.type !== 'User' || (expectedLogin && user.login.toLowerCase() !== expectedLogin.toLowerCase())) throw new Error('identity');
      token = candidate; verified = user.login; mode = connectionMode;
      value = { state: 'loading', login: user.login, authenticated: true };
      await refresh(g, user.login, user);
    } catch (e) { invalidate(g, connectionMode === 'cli' && e.status === 401 ? 'signin' : 'error'); }
  }
  async function connectCli(g, expectedLogin) {
    let candidate;
    try { candidate = await getCliToken(); }
    catch (e) { return invalidate(g, e.code === 'ENOENT' ? 'missing' : 'error'); }
    if (g !== generation) return;
    if (!candidate) return invalidate(g, 'signin');
    return authenticate(g, candidate, 'cli', expectedLogin);
  }
  async function connect(g) {
    if (clientId && /^[A-Za-z\d]{10,32}$/.test(clientId)) return authorize(g, clientId);
    if (readToken) return authenticate(g, readToken, 'read');

    return connectCli(g);
  }
  function action(input) {
    if (input === 'gh-off') { reset(); value = { state: 'off' }; persist(); return true; }
    if (typeof input !== 'string') return false;
    if (input === 'gh-connect') {
      reset(); persist(); value = {state:'loading'};
      void connect(generation);
      return true;
    }
    const login = input.startsWith('gh-user-') ? input.slice(8) : null;
    if (!username(login)) return false;
    reset(); persist(); value = { state:'loading', login };
    void refresh(generation, login);
    return true;
  }
  if (path) {
    try {
      if (statSync(path).size > 256) throw new Error('size');
      const raw = readFileSync(path, 'utf8');
      if (raw.length <= 256) {
        const saved = JSON.parse(raw);
        if (username(saved.login)) {
          if (!saved.mode) {
            value = { state: 'loading', login: saved.login };
            void refresh(generation, saved.login);
          } else if (saved.mode === 'read' && readToken) {
            value = {state:'loading',login:saved.login};
            void authenticate(generation, readToken, 'read', saved.login);
          } else if (saved.mode === 'cli') {
            value = { state: 'loading', login: saved.login };
            void connectCli(generation, saved.login);
          }
        }
      }
    } catch { /* No saved public connection. */ }
  }
  return { action, snapshot: () => { credential(); return { ...value }; }, credential };
}
