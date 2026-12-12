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

test('only signed GPIO18-capable reports enable shortcuts and identification', () => {
  const s = displaySettings(key);
  const poll = text => s.report(nonce, text, settingsProof(key,'report',nonce,text), 'local');
  poll(report()+':rb');
  for (const action of ['key-fst','identify-key']) assert.equal(s.enqueue(id,action),400);
  poll(report()+':rb:np0');
  assert.equal(s.list()[0].bindings,'np0');
  for (const action of ['key-xxx','key-fff0','key-0','key-reset','key-boot','key-fst\n']) assert.equal(s.enqueue(id,action),400);
  assert.equal(s.enqueue(id,'key-fst'),202);
  const token = poll(report()+':rb:np0')['X-Meter-Command'].split(':')[1];
  poll(report(id,token)+':rb:fst');
  assert.equal(s.list()[0].bindings,'fst');
  assert.equal(s.enqueue(id,'identify-key'),202);
});

test('themes require a capable panel and a valid signed selection', () => {
  const s = displaySettings(key);
  function poll(flags) {
    const text = report(id, '-', 65, flags) + ':rb';
    s.report(nonce, text, settingsProof(key, 'report', nonce, text), '192.0.2.1', 'fixture');
  }
  poll(31);
  assert.equal(s.enqueue(id, 'theme-light'), 400);
  poll(127);
  poll(128);
  poll(63);
  assert.equal(s.list()[0].flags, 127);
  assert.equal(s.enqueue(id, 'theme-other'), 400);
  assert.equal(s.enqueue(id, 'theme-dark'), 202);
});

test('page layouts require signed capability reports and authenticated acknowledgements', () => {
  const s = displaySettings(key);
  const poll = text => s.report(nonce, text, settingsProof(key, 'report', nonce, text), '192.0.2.1', 'fixture');
  poll(report());
  assert.equal(s.list()[0].pages, undefined);
  assert.equal(s.enqueue(id, 'pages-rb'), 400);
  for (const pages of ['rb', 'br', 'r', 'b']) {
    poll(`${report()}:${pages}`);
    assert.equal(s.list()[0].pages, pages);
    assert.equal(s.list()[0].ota, 'Verified update available. Install and restart?');
    for (const invalid of ['', 'rr', 'bb', 'RB', 'rb:r', 'rb ', 'none', 'rb\n'])
      assert.equal(s.enqueue(id, `pages-${invalid}`), 400);
    assert.equal(s.enqueue(id, `pages-${pages}`), 202);
    const command = poll(`${report()}:${pages}`)['X-Meter-Command'];
    const token = command.split(':')[1];
    assert.equal(command.split(':')[2], `pages-${pages}`);
    assert.equal(s.enqueue(id, 'pages-br'), 409);
    const text = `${report(id, token)}:${pages}`;
    s.report(nonce, text, '0'.repeat(64), 'other', null);
    assert.equal(s.list()[0].pending, `pages-${pages}`);
    for (const invalid of ['', 'rr', 'bb', 'RB', 'rb:r', 'rb ', 'none', 'rb\n']) {
      poll(`${report(id, token)}:${invalid}`);
      assert.equal(s.list()[0].pending, `pages-${pages}`);
      assert.equal(s.list()[0].pages, pages);
    }
    poll(text);
    assert.equal(s.list()[0].pending, null);
    assert.equal(s.list()[0].result, 'Display acknowledged');
  }
  for (const prefix of ['4:0:1:0:1:1', '65:2:1:0:1:1', '65:0:1:32:1:1', '65:0:1:0:2:1', '65:0:1:0:0:1']) {
    poll(`${id}:${prefix}:-:1:idle:rb`);
    assert.equal(s.list()[0].pages, 'b');
  }
  assert.equal(s.enqueue(id, 'pages-rb'), 202);
  const token = poll(`${report()}:b`)['X-Meter-Command'].split(':')[1];
  poll(`${report(id, token).replace(':1:Verified', ':0:Verified')}:b`);
  assert.equal(s.list()[0].pages, 'b');
  assert.equal(s.list()[0].result, 'Display could not apply the request');
  poll(report());
  assert.equal(s.list()[0].pages, undefined);
  assert.equal(s.enqueue(id, 'pages-r'), 400);
  assert.equal(s.enqueue(id, 'night-1'), 202);
});
