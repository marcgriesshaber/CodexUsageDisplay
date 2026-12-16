import test from 'node:test';
import assert from 'node:assert/strict';
import { mkdtempSync, readFileSync, writeFileSync, existsSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { createGitHub } from '../src/github.mjs';

const tick = async () => { for (let i = 0; i < 50; i++) await new Promise(resolve => setImmediate(resolve)); };
const response = (data, headers) => new Response(JSON.stringify(data), { headers });
function harness(handler) {
  let time = 0, id = 0;
  const timers = new Map(), calls = [];
  const options = { clientId:'1234567890', readToken: '', now: () => time,
    setTimeoutImpl: (fn, delay) => { timers.set(++id, { fn, at: time + delay }); return id; },
    clearTimeoutImpl: id => timers.delete(id),
    fetchImpl: async (url, opts) => { calls.push({ url, ...opts }); return handler(url, opts, calls); } };
  return { options, calls, advance: async ms => {
    time += ms;
    for (const [id, timer] of [...timers]) if (timer.at <= time) { timers.delete(id); timer.fn(); }
    await tick();
  } };
}
const publicData = url => url.includes('/search/') ? response({ total_count: 1, incomplete_results: false,
  items: [{ repository_url: 'https://api.github.com/repos/example/abcdefghijklmnopqrstuvwxyz', number: 42 }] }) : response({ login: 'Example', type: 'User' });
const device = { user_code: 'ABCD-EFGH', device_code: 'synthetic_device_code_12345', verification_uri: 'https://github.com/login/device', expires_in: 30, interval: 5 };

test('strict actions, public searches, flat snapshots and login-only persistence', async () => {
  const dir = mkdtempSync(join(tmpdir(), 'github-test-')), path = join(dir, 'connection.json');
  const h = harness(publicData), gh = createGitHub({ ...h.options, path });
  try {
    for (const action of [null, '', 'gh-user--bad', 'gh-user-a--b', 'gh-user-a/b', 'gh-auth-short', 'gh-auth-123456789!']) assert.equal(gh.action(action), false);
    assert.deepEqual(gh.snapshot(), { state: 'off' });
    assert.equal(gh.action('gh-user-example'), true); await tick();
    assert.deepEqual(gh.snapshot(), { state: 'connected', login: 'Example', prs: 1, reviews: 1, issues: 1,
      prRepo: 'abcdefghijklmnopqrstuv', reviewRepo: 'abcdefghijklmnopqrstuv', issueRepo: 'abcdefghijklmnopqrstuv', prNum: 42, reviewNum: 42, issueNum: 42 });
    assert.deepEqual(JSON.parse(readFileSync(path)), { login: 'Example' });
    for (const call of h.calls) { assert.equal(call.method, 'GET'); assert.equal(call.headers.Authorization, undefined); assert.equal(call.redirect, 'error'); }
    const queries = h.calls.slice(1).map(c => new URL(c.url).searchParams);
    assert.deepEqual(queries.map(q => q.get('q')), ['is:public is:open is:pr author:example', 'is:public is:open is:pr review-requested:example', 'is:public is:open is:issue assignee:example']);
    for (const q of queries) { assert.equal(q.get('per_page'), '1'); assert.equal(q.get('sort'), 'updated'); }
    const snap = gh.snapshot(); snap.login = 'mutated'; assert.equal(gh.snapshot().login, 'Example');
    gh.action('gh-off'); assert.equal(existsSync(path), false); assert.deepEqual(gh.snapshot(), { state: 'off' });
  } finally { gh.action('gh-off'); rmSync(dir, { recursive: true }); }
});

test('refresh caches verified data on failure; unknown results and organizations fail closed', async () => {
  let broken = false;
  const h = harness(url => broken ? response({}) : publicData(url)), gh = createGitHub(h.options);
  gh.action('gh-user-example'); await tick(); broken = true; await h.advance(300000);
  assert.equal(gh.snapshot().state, 'cached'); assert.equal(gh.snapshot().prs, 1); gh.action('gh-off');
  for (const data of [{ login: 'Example', type: 'Organization' }, { login: 'other', type: 'User' }]) {
    const x = createGitHub({ fetchImpl: async () => response(data) }); x.action('gh-user-example'); await tick(); assert.equal(x.snapshot().state, 'error'); x.action('gh-off');
  }
});

test('device flow: no scopes, slowdown, authenticated identity and token privacy', async () => {
  let polls = 0;
  const h = harness(url => url.endsWith('/device/code') ? response(device) : url.endsWith('/access_token') ? response(++polls === 1 ? { error: 'slow_down' } : { access_token: 'synthetic-only-token', scope: '', token_type: 'bearer' }) : publicData(url));
  const gh = createGitHub(h.options); gh.action('gh-connect'); await tick();
  assert.deepEqual(gh.snapshot(), { state: 'pending', code: 'ABCD-EFGH' });
  await h.advance(5000); await h.advance(5000); assert.equal(polls, 1); await h.advance(5000);
  assert.equal(gh.snapshot().state, 'connected');
  for (const c of h.calls.filter(c => c.method === 'POST')) assert.equal(new URLSearchParams(c.body).has('scope'), false);
  assert.ok(h.calls.some(c => c.url.endsWith('/user') && c.headers.Authorization === 'Bearer synthetic-only-token'));
  assert.ok(h.calls.filter(c => c.url.includes('/search/')).every(c => c.headers.Authorization === 'Bearer synthetic-only-token' && !new URL(c.url).searchParams.get('q').includes('is:public')));
  assert.equal(gh.snapshot().authenticated, true);
  assert.equal(gh.snapshot().prRepo, 'Latest');
  assert.deepEqual(gh.credential(), { token: 'synthetic-only-token', generation: 1 });
  assert.doesNotMatch(JSON.stringify(gh.snapshot()), /token|ABCD|device/); gh.action('gh-off');
});

test('granted scopes, denial and expiry stop authorization', async () => {
  for (const [reply, expected] of [[{ error: 'access_denied' }, 'denied'], [{ error: 'expired_token' }, 'expired'], [{ access_token: 'synthetic', scope: 'repo', token_type: 'bearer' }, 'error']]) {
    const h = harness(url => response(url.endsWith('/device/code') ? device : reply));
    const gh = createGitHub(h.options); gh.action('gh-connect'); await tick(); await h.advance(5000);
    assert.deepEqual(gh.snapshot(), { state: expected }); await h.advance(60000); assert.equal(h.calls.length, 2); gh.action('gh-off');
  }
  const h = harness(() => response(device)), gh = createGitHub(h.options);
  gh.action('gh-connect'); await tick(); await h.advance(30000); assert.deepEqual(gh.snapshot(), { state: 'expired' }); assert.equal(h.calls.length, 1);
});

test('one-button connection, missing login and cancellation', async () => {
  const h = harness(publicData);
  const gh = createGitHub({...h.options,clientId:'',getCliToken:async()=>''});
  assert.equal(gh.action('gh-auth-1234567890'), false);
  gh.action('gh-user-Example'); await tick(); assert.equal(gh.snapshot().state,'connected');
  gh.action('gh-off');
  gh.action('gh-connect'); await tick(); assert.deepEqual(gh.snapshot(),{state:'signin'});
  gh.action('gh-connect'); gh.action('gh-off'); await tick();
  assert.deepEqual(gh.snapshot(),{state:'off'}); assert.equal(h.calls.length,4);
});

test('disconnect and account switch ignore late responses', async () => {
  let finish;
  const h = harness(url => url.endsWith('/users/old') ? new Promise(resolve => { finish = resolve; }) : publicData(url));
  const gh = createGitHub(h.options); gh.action('gh-user-old'); gh.action('gh-off');
  finish(response({ login: 'old', type: 'User' })); await tick(); assert.deepEqual(gh.snapshot(), { state: 'off' });
  gh.action('gh-user-old'); gh.action('gh-user-example'); await tick(); finish(response({ login: 'old', type: 'User' })); await tick(); assert.equal(gh.snapshot().login, 'Example'); gh.action('gh-off');
});

test('bounded body, timeout, scope headers and incomplete searches fail closed', async () => {
  for (const handler of [() => new Response(' '.repeat(65537)), () => response({}, { 'x-oauth-scopes': 'repo' }), url => url.includes('/search/') ? response({ total_count: 0, incomplete_results: true, items: [] }) : publicData(url)]) {
    const h = harness(handler), gh = createGitHub(h.options); gh.action('gh-user-example'); await tick(); assert.equal(gh.snapshot().state, 'error'); assert.equal(gh.snapshot().prs, undefined); gh.action('gh-off');
  }
  const h = harness(() => new Promise(() => {})), gh = createGitHub(h.options);
  gh.action('gh-user-example'); await h.advance(10000); assert.equal(gh.snapshot().state, 'error'); gh.action('gh-off');
});


test('explicit read token is verified before use, remains secret, and revocation clears cached data', async () => {
  let revoked = false;
  const h = harness(url => revoked ? new Response('{}', { status: 401 }) : publicData(url));
  let cliCalls = 0;
  const gh = createGitHub({ ...h.options, clientId: '', readToken: 'synthetic-read', getCliToken: async () => { cliCalls++; throw new Error('unused'); } });
  assert.equal(gh.credential(), undefined);
  gh.action('gh-connect'); assert.equal(gh.credential(), undefined); await tick();
  assert.equal(cliCalls, 0);
  assert.equal(h.calls[0].url, 'https://api.github.com/user');
  assert.equal(gh.snapshot().authenticated, true);
  assert.equal(gh.snapshot().prRepo, 'Latest');
  assert.equal(gh.credential().token, 'synthetic-read');
  assert.doesNotMatch(JSON.stringify(gh.snapshot()), /synthetic|abcdefghijklmnopqrstuvwxyz/);
  revoked = true; await h.advance(300000);
  assert.equal(gh.credential(), undefined); assert.equal(gh.snapshot().prs, undefined);
  assert.equal(gh.snapshot().authenticated, undefined); gh.action('gh-off');
});

test('CLI persistence re-verifies same owner; legacy public persistence never reads CLI token', async () => {
  const dir = mkdtempSync(join(tmpdir(), 'github-cli-')), path = join(dir, 'connection.json');
  let cliCalls = 0;
  const h = harness(publicData);
  const options = { ...h.options, clientId: '', readToken: '', path, getCliToken: async () => { cliCalls++; return 'synthetic-cli'; } };
  let gh = createGitHub(options);
  try {
    assert.equal(cliCalls, 0); gh.action('gh-connect'); await tick();
    assert.deepEqual(JSON.parse(readFileSync(path)), { login: 'Example', mode: 'cli' });
    const saved = readFileSync(path); gh.action('gh-off'); writeFileSync(path, saved);
    gh = createGitHub(options); await tick(); assert.equal(cliCalls, 2); assert.equal(gh.snapshot().authenticated, true);
    gh.action('gh-off'); writeFileSync(path, saved);
    gh = createGitHub({ ...options, fetchImpl: async () => response({ login: 'Other', type: 'User' }) });
    await tick(); assert.equal(gh.snapshot().state, 'error'); assert.equal(gh.credential(), undefined); assert.equal(existsSync(path), false);
    gh.action('gh-off'); writeFileSync(path, JSON.stringify({ login: 'Example' }));
    gh = createGitHub(options); await tick(); assert.equal(cliCalls, 3); assert.equal(gh.credential(), undefined);
    assert.equal(gh.snapshot().authenticated, undefined);
  } finally { gh.action('gh-off'); rmSync(dir, { recursive: true }); }
});

test('late CLI and verification results cannot revive disconnected or switched credentials', async () => {
  let finish;
  const h = harness(publicData);
  const gh = createGitHub({ ...h.options, clientId: '', readToken: '', getCliToken: () => new Promise(resolve => { finish = resolve; }) });
  gh.action('gh-connect'); gh.action('gh-user-example'); finish('synthetic-late'); await tick();
  assert.equal(gh.credential(), undefined); assert.equal(gh.snapshot().authenticated, undefined);
  gh.action('gh-off');
  let verify;
  const x = createGitHub({ ...h.options, clientId: '', readToken: 'synthetic', fetchImpl: () => new Promise(resolve => { verify = resolve; }) });
  x.action('gh-connect'); x.action('gh-off'); verify(response({ login: 'Example', type: 'User' })); await tick();
  assert.deepEqual(x.snapshot(), { state: 'off' }); assert.equal(x.credential(), undefined);
});

test('expiring GitHub App tokens clear data and reauthorize through scope-free device flow', async () => {
  const h = harness(url => url.endsWith('/device/code') ? response(device) : url.endsWith('/access_token') ? response({ access_token: 'synthetic-expiring', token_type: 'bearer', scope: '', expires_in: 2, refresh_token: 'must-not-persist' }) : publicData(url));
  const gh = createGitHub(h.options); gh.action('gh-connect'); await tick(); await h.advance(5000);
  const previous = gh.credential(); assert.equal(previous.token, 'synthetic-expiring');
  await h.advance(2000); assert.equal(gh.credential(), undefined); assert.equal(gh.snapshot().prs, undefined);
  assert.equal(gh.snapshot().state, 'pending');
  assert.equal(h.calls.filter(c => c.url.endsWith('/device/code')).length, 2);
  await h.advance(5000); assert.ok(gh.credential().generation > previous.generation);
  gh.action('gh-user-example'); await tick(); assert.equal(gh.credential(), undefined); assert.equal(gh.snapshot().authenticated, undefined);
  gh.action('gh-off');
});

test('authenticated transient search failures cache data; changed identities and redirects clear or reject', async () => {
  let phase = 'ok';
  const h = harness(url => phase === 'changed' ? response({ login: 'Other', type: 'User' }) : phase === 'failure' && url.includes('/search/') ? new Response('{}', { status: 503 }) : publicData(url));
  const gh = createGitHub({ ...h.options, clientId: '', readToken: 'synthetic' });
  gh.action('gh-connect'); await tick(); phase = 'failure'; await h.advance(300000);
  assert.equal(gh.snapshot().state, 'cached'); assert.equal(gh.snapshot().authenticated, true);
  phase = 'changed'; await h.advance(300000); assert.equal(gh.credential(), undefined); assert.equal(gh.snapshot().prs, undefined); gh.action('gh-off');
  for (const target of ['https://evil.invalid/user', 'https://api.github.com/elsewhere']) {
    const x = createGitHub({ ...h.options, clientId: '', readToken: 'synthetic', fetchImpl: async () => {
      const r = response({ login: 'Example', type: 'User' }); Object.defineProperty(r, 'url', { value: target }); return r;
    } });
    x.action('gh-connect'); await tick(); assert.equal(x.snapshot().state, 'error'); assert.equal(x.credential(), undefined); x.action('gh-off');
  }
});


test('CLI only runs for explicit connect, never for public actions', async () => {
  let calls = 0;
  const h = harness(publicData);
  const gh = createGitHub({ ...h.options, clientId: '', getCliToken: async () => { calls++; return 'synthetic-cli'; } });
  gh.action('gh-user-example'); await tick(); assert.equal(calls, 0); assert.equal(gh.credential(), undefined);
  gh.action('gh-connect'); await tick(); assert.equal(calls, 1); assert.equal(gh.snapshot().authenticated, true);
  gh.action('gh-off');
});

test('CLI logout or switch drops the old account before the next search', async () => {
  for (const next of ['', 'synthetic-other']) {
    const h = harness(publicData);
    let active = 'synthetic-cli';
    const gh = createGitHub({...h.options,clientId:'',getCliToken:async()=>active});
    gh.action('gh-connect'); await tick(); assert.equal(gh.snapshot().authenticated,true);
    const previous = h.calls.length;
    active = next; await h.advance(300000);
    assert.equal(h.calls.length,previous); assert.equal(gh.credential(),undefined);
    assert.deepEqual(gh.snapshot(),{state:next ? 'error' : 'signin'});
  }
});

test('missing CLI, execution error, invalid login and inaccessible searches are distinct from success', async () => {
  let fault='ENOENT', status=401;
  const h=harness(url=>status===401 || (status===403 && url.includes('/search/')) ? new Response('{}',{status}) : publicData(url));
  const gh=createGitHub({...h.options,clientId:'',getCliToken:async()=>{
    if(fault) throw Object.assign(new Error('not for UI'),{code:fault});
    return 'synthetic';
  }});
  for(const [code,http,state] of [['ENOENT',0,'missing'],['EACCES',0,'error'],['',401,'signin'],['',403,'error'],['',200,'connected']]) {
    fault=code;status=http;gh.action('gh-connect');await tick();
    assert.equal(gh.snapshot().state,state);
    if(code) assert.equal(h.calls.length,0);
    if(state!=='connected') assert.equal(gh.credential(),undefined);
  }
  assert.equal(gh.snapshot().prs,1);gh.action('gh-off');
});
