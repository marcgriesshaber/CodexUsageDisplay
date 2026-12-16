import test from 'node:test';
import assert from 'node:assert/strict';
import {createDecipheriv,createHmac} from 'node:crypto';
import {spawnSync} from 'node:child_process';
import {displaySettings,settingsProof} from '../src/display-settings.mjs';

const nonce='a'.repeat(32), key='synthetic-key';
function open(kind, field) {
  const secret=createHmac('sha256',key).update(`codex-meter-v2\nprivate-${kind}\n${nonce}`).digest();
  const bytes=Buffer.from(field.slice(1),'base64');
  const d=createDecipheriv('aes-256-gcm',secret,bytes.subarray(0,12));
  d.setAuthTag(bytes.subarray(-16));
  return Buffer.concat([d.update(bytes.subarray(12,-16)),d.final()]).toString();
}

test('private snapshots use distinct nonce-bound encrypted headers, never send credentials, clear on disconnect',()=>{
  let state={state:'connected',login:'fixture',authenticated:true,prs:4,prRepo:'Latest',prNum:9,reviews:0,issues:0,token:'never-send'};
  const panels=displaySettings(key,Date.now,{snapshot:()=>state,action(){state={state:'off'};return true;}},g=>g.authenticated?{a:{value:'17',label:'Private runs'}}:{});
  function poll(action='-') {
    const text=`0123456789abcdef:65:0:1:64:1:2:-:1:idle:rpa:np0|0|${action}|a`;
    return panels.report(nonce,text,settingsProof(key,'report',nonce,text));
  }
  const headers=poll();
  assert.equal(panels.list()[0].github.authenticated,true);
  assert.doesNotMatch(JSON.stringify([panels.list(),headers]),/never-send|Private runs/);
  for(const name of ['GitHub','Widgets']) {
    const field='X-Meter-'+name,kind=name.toLowerCase(), encrypted=headers[field];
    assert.ok(encrypted.startsWith('!'));assert.notEqual(encrypted,poll()[field]);
    const plain=open(kind,encrypted);
    assert.equal(settingsProof(key,kind,nonce,plain),headers[field+'-Proof']);
    assert.match(plain,name==='GitHub'?/fixture\|auth\|4\|Latest/:/Private runs/);
    assert.throws(()=>open('other',encrypted));
    if(process.env.METER_PRIVATE_DECODER){
      const run=(value,n=nonce)=>spawnSync(process.env.METER_PRIVATE_DECODER,[value,key,n,kind],{encoding:'utf8'});
      assert.equal(run(encrypted).stdout,plain);
      assert.equal(run(encrypted,'b'.repeat(32)).status,1);
      assert.equal(run(encrypted.slice(0,3)+(encrypted[3]==='F'?'A':'F')+encrypted.slice(4)).status,1);
    }
  }
  const cleared=poll('gh-off');assert.match(cleared['X-Meter-GitHub'],/^0\|off\|/);
  assert.doesNotMatch(JSON.stringify(cleared),/fixture|Private runs/);
  state={state:'pending',code:'DEMO-1234'};
  assert.match(open('github',poll()['X-Meter-GitHub']),/DEMO-1234/);
});
