import test from 'node:test';
import assert from 'node:assert/strict';
import { mkdtemp, readFile, rm } from 'node:fs/promises';
import path from 'node:path';
import os from 'node:os';
import { quotaWindows, recordQuota, claudeState, claudeAuth } from '../src/claude-usage.mjs';
import { toDevicePayload } from '../src/device-payload.mjs';

test('Claude CLI auth states, never raw output or API-key usage', async () => {
  for (const [result, expected] of [[{ loggedIn: true, authMethod: 'claude.ai' }, 'subscription'], [{ loggedIn: true, authMethod: 'api_key' }, 'unsupported'], [{ loggedIn: false }, 'signed-out'], [null, 'unavailable']]) {
    assert.equal(await claudeAuth(async (_, args) => { assert.deepEqual(args, ['auth','status']); return { stdout: JSON.stringify(result) }; }), expected);
  }
  for (const [err, expected] of [[{code:'ENOENT'},'not-installed'],[{code:1, stdout:'{"loggedIn":false}'},'signed-out'],[{killed:true},'unavailable']]) assert.equal(await claudeAuth(async () => { throw err; }),expected);
});

test('Claude percentages, optional windows, stale, reset, logout and minimal cache', async t => {
  const dir = await mkdtemp(path.join(os.tmpdir(), 'quota-')); t.after(() => rm(dir, {recursive:true,force:true}));
  const now = 1800000000000;
  for (const invalid of [-1,101,null,'0',Infinity]) assert.deepEqual(quotaWindows({five_hour:{used_percentage:invalid}}, now), {});
  assert.deepEqual(await claudeState('subscription',dir,now), {status:'waiting'});
  const data = { project:'never-persist', rate_limits:{five_hour:{used_percentage:0,resets_at:now/1000+1200},seven_day:{used_percentage:100,resets_at:now/1000+1800},spend_limit:{limit_usd:999}} };
  await recordQuota(data,dir,now);
  assert.doesNotMatch(await readFile(path.join(dir,'claude-quota.json'),'utf8'), /project|persist|spend|usd/);
  await recordQuota(data,dir,now+600001);
  const state = await claudeState('subscription',dir,now+600001);
  assert.equal(state.status,'stale'); assert.equal(state.capturedAt,now/1000);
  const packet = toDevicePayload(null,{status:'error'},now+600000,{accounts:[],claude:state});
  assert.deepEqual(packet.claude,['stale',now/1000,[100,600],[0,1200]]);
  assert.deepEqual(Object.keys((await claudeState('subscription',dir,now+1300000)).windows),['seven_day']);
  assert.deepEqual(await claudeState('subscription',dir,now+2000000), {status:'waiting'});
  await claudeState('signed-out',dir,now); assert.deepEqual(await claudeState('subscription',dir,now),{status:'waiting'});
});
