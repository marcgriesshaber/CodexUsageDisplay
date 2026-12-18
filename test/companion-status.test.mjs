import test from 'node:test';
import assert from 'node:assert/strict';
import { EventEmitter } from 'node:events';
import { mkdtemp, mkdir, writeFile, rm } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { setTimeout as delay } from 'node:timers/promises';
import { companionStatus, nativeState } from '../src/companion-status.mjs';

test('standalone conflict requires independent manager evidence and never exposes install metadata', async t => {
  const home=await mkdtemp(path.join(tmpdir(),'meter-conflict-'));
  t.after(()=>rm(home,{recursive:true,force:true}));
  const folder=path.join(home,'.codex-meter-releases');
  await mkdir(folder);
  await writeFile(path.join(folder,'current.json'), JSON.stringify({tag:'1.2.17',slot:'slot-do-not-expose'}));
  for(const service of ['unknown','running','stopped']) {
    const c=companionStatus({home,host:{platform:'win32',env:{}},probe:async()=>service});
    for(let i=0;i<100 && !c.snapshot().registeredRelease;i++) await delay(10);
    const info=c.snapshot();
    assert.equal(info.registeredRelease,'1.2.17');
    assert.ok(!JSON.stringify(info).includes('slot-do-not-expose'));
    assert.equal(info.issues.includes('MANAGED_SERVICE_STOPPED'),service==='stopped');
    assert.equal(info.autoUpdate,false);
    assert.equal(c.check(),409);
  }
});
test('local check only requests a comparison, never supplies a version; throttle and handle old supervisors',()=>{
  const messages=[];
  const host=Object.assign(new EventEmitter(),{env:{METER_COMPANION_RELEASE:'1.3.5'},platform:'linux',connected:true,send:m=>messages.push(m)});
  const c=companionStatus({host});
  assert.equal(c.check(),409);
  c.observe('latest'); c.observe('1.3.6');
  host.emit('message',{companionSync:{autoUpdate:true,updateState:'current'}});
  assert.equal(c.check(),202);
  assert.equal(c.check(),429);
  assert.deepEqual(messages,[{companionReady:true},{displayRelease:'1.3.6'},{checkCompanion:true}]);
  assert.equal(c.snapshot().displayRelease,'1.3.6');
  host.connected=false; assert.equal(c.check(),409);
});
test('native probes fail closed on ambiguous service state',async()=>{
  const output=stdout=>async()=>({stdout});
  assert.equal(await nativeState('linux',output('LoadState=not-found\nActiveState=inactive')),'unknown');
  assert.equal(await nativeState('linux',output('LoadState=loaded\nActiveState=failed')),'stopped');
  if(process.getuid) assert.equal(await nativeState('darwin',output(' state = running')),'running');
  if(process.platform==='win32') assert.equal(await nativeState('win32',output('Stopped')),'stopped');
});
