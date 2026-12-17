import test from 'node:test';
import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import {displaySettings,settingsProof} from '../src/display-settings.mjs';

const id = 'a'.repeat(16), key = 'fixture', nonce = 'b'.repeat(32);
const base = `${id}:65:0:1:64:1:2:-:1:idle:`;
const sample = {state:'connected',login:'octocat',prs:3,prRepo:'tools',prNum:321,reviews:0,issues:4,issueRepo:'web',issueNum:1};
function fixture() {
  const actions=[];
  const panels=displaySettings(key,Date.now,{
    action(a){actions.push(a);return true;},
    snapshot(){return actions.length ? sample : {state:'off'};}
  });
  function poll(suffix,proofNonce=nonce) {
    const text=base+suffix;
    return panels.report(nonce,text,settingsProof(key,'report',proofNonce,text),'192.0.2.1');
  }
  return {panels,actions,poll};
}

test('GitHub capability, phone requests, separate MAC, duplicate receipts and desktop commands',()=>{
  const {panels,actions,poll}=fixture();
  poll('rb:np0');
  assert.equal(panels.enqueue(id,'gh-off'),400);
  assert.equal(panels.enqueue(id,'pages-rp'),400);
  const phone='prvib:np0|1|gh-user-octocat';
  assert.equal(poll(phone,'c'.repeat(32)),undefined);
  assert.equal(poll('pp:np0|1|gh-user-octocat'),undefined);
  assert.deepEqual(actions,[]);
  const h=poll(phone);poll(phone);
  assert.deepEqual(actions,['gh-user-octocat']);
  assert.equal(h['X-Meter-GitHub'],'1|connected|octocat||3|tools|321|0|||4|web|1');
  assert.equal(h['X-Meter-GitHub-Proof'],settingsProof(key,'github',nonce,h['X-Meter-GitHub']));
  assert.equal(panels.list()[0].github.login,'octocat');
  assert.equal(panels.enqueue(id,'gh-off'),202);
  assert.equal(actions.at(-1),'gh-off');
  for(const order of ['pp','pvi','rpr','rs','bb','rbpviX']) assert.equal(panels.enqueue(id,'pages-'+order),400);
  assert.equal(panels.enqueue(id,'pages-rivbp'),202);
  assert.match(poll('prvib:np0|1|-')['X-Meter-Command'],/:pages-rivbp$/);
});

test('production controller exchanges phone request and parses companion fields without accepting stale data', {skip:!process.env.METER_TEST_SIMULATOR},()=>{
  const {poll}=fixture();
  const off=poll('rb|0|-')['X-Meter-GitHub'];
  const on=poll('rb|1|gh-user-octocat')['X-Meter-GitHub'];
  const script=[`github-in ${off}`,'gh-user-octocat','github-out',`github-in ${off}`,`github-in ${on}`,'github-out','pages-ivprb','pages-ivp','pages-rpr',`github-in ${on}x`];
  const sim=spawnSync(process.env.METER_TEST_SIMULATOR,['--settings-stdin'],{env:{...process.env,SDL_VIDEODRIVER:'dummy'},input:script.join('\n')+'\n',encoding:'utf8'});
  assert.equal(sim.status,0,sim.stderr);
  const lines=sim.stdout.trim().split('\n');
  assert.equal(lines[0],'off::::');assert.equal(lines[2],'|1|gh-user-octocat');
  assert.equal(lines[3],'loading::::');assert.equal(lines[4],'connected:octocat:3:0:4');
  assert.equal(lines[5],'|1|-');
  assert.deepEqual(lines.slice(6,9).map(r=>[r.split(':')[7],r.split(':')[9]]),[['1','ivprb'],['0','ivprb'],['0','ivprb']]);
  assert.equal(lines[9],'invalid');
});
