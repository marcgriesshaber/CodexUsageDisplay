import test from 'node:test';
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { displaySettings, settingsProof } from '../src/display-settings.mjs';

const key = 'fixture-only', id = 'a'.repeat(16), other = 'b'.repeat(16), nonce = 'c'.repeat(32);
const report = (session=id, ack='-', level=65, flags=31) => `${session}:${level}:0:1:${flags}:1:2:${ack}:1:Verified update available. Install and restart?`;
test('settings require a valid panel report, target one boot session and wait for an authenticated receipt', () => {
  let now=100; const s=displaySettings(key,()=>now);
  const poll=text=>s.report(nonce,text,settingsProof(key,'report',nonce,text),'192.0.2.1','1.2.3');
  assert.equal(s.enqueue(id,'reset'),409);
  s.report(nonce,report(),settingsProof(key,'report','0'.repeat(32),report()),'other',null);
  assert.deepEqual(s.list(),[]);
  poll(report()); assert.equal(s.enqueue(id,'brightness-101'),400);
  assert.equal(s.enqueue(id,'brightness-80'),202); assert.equal(s.enqueue(id,'reset'),409);
  assert.equal(poll(report(other)),undefined);
  const headers=poll(report()); const cmd=headers['X-Meter-Command'];
  assert.equal(headers['X-Meter-Command-Proof'],settingsProof(key,'command',nonce,cmd));
  const [target,token,action]=cmd.split(':'); assert.equal(target,id);assert.equal(action,'brightness-80');
  assert.equal(poll(report())['X-Meter-Command'],cmd);
  assert.equal(poll(report(id,token,80)),undefined);
  const updated=s.list().find(d=>d.id===id);assert.equal(updated.brightness,80);assert.equal(updated.pending,null);assert.equal(updated.result,'Display acknowledged');
  poll(report(id,'-',80,0));assert.equal(s.enqueue(id,'install'),400);assert.equal(s.enqueue(id,'dim-1'),400);
  assert.equal(s.enqueue(id,'night-1'),202);now+=150000;
  assert.equal(s.enqueue(id,'night-0'),409);assert.equal(poll(report()),undefined);assert.equal(s.list().find(d=>d.id===id).result,'Expired without confirmation');
});
test('shared production UI applies remote preferences and rejects invalid values', {skip:!process.env.METER_TEST_SIMULATOR}, () => {
  const r=spawnSync(process.env.METER_TEST_SIMULATOR,['--settings-stdin'],{env:{...process.env,SDL_VIDEODRIVER:'dummy'},input:'brightness-55\nnight-1\ndim-0\nbrightness-200\nreset\nread\n',encoding:'utf8'});
  assert.equal(r.status,0,r.stderr);const rows=r.stdout.split('\n').filter(l=>/^\d+:/.test(l)).map(l=>l.split(':'));
  assert.equal(rows.length,6);assert.deepEqual(rows[2].slice(0,3),['55','1','0']);assert.equal(rows[3][7],'0');assert.equal(rows[4][7],'1');assert.deepEqual(rows[5].slice(0,3),['55','1','0']);
});
