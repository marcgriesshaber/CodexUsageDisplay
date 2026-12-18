import test from 'node:test';
import assert from 'node:assert/strict';
import {displaySettings, settingsProof} from '../src/display-settings.mjs';
const key='synthetic-key', id='ab'.repeat(8), nonce='cd'.repeat(16);
const base=`${id}:65:0:1:64:1:2:-:1:idle:rb:np0|0|-|r`;
function session() {
  const panels=displaySettings(key,Date.now,{snapshot:()=>({state:'off'})},()=>({}));
  const poll=(suffix='',valid=true)=>{
    const text=base+suffix;
    return panels.report(nonce,text,settingsProof(key,'report',nonce,text+(valid?'':'x')));
  };
  return {panels,poll};
}
test('V6 automation is authenticated and gates separate schedule and carousel commands',()=>{
  const {panels,poll}=session();
  poll();
  for(const a of ['schedule-1-1320-420-20-0','carousel-15','offline-1-10']) assert.equal(panels.enqueue(id,a),400);
  poll('|1-1320-420-20-0-15-1-0-0-10',false);
  assert.equal(panels.list()[0].automation,undefined);
  poll('|1-1320-420-20-0-15-1-0-0-10');
  assert.deepEqual(panels.list()[0].automation,{enabled:true,start:1320,end:420,cap:20,zone:0,seconds:15,clock:true,active:false,minutes:0,offlineCap:10});
  const invalid=['schedule-1-0-0-20-0','schedule-1-0-1440-20-0','schedule-2-0-1-20-0',
    'schedule-1-0-1-4-0','schedule-1-0-1-101-0','schedule-1-0-1-20-1562',
    'schedule-01-0-1-20-0','schedule-1-00-1-20-0','schedule-1-0-1-20--1',
    'schedule-1-0-1-20-0\n','carousel-1','carousel-2','carousel-3601','carousel-03',
    'carousel-3\n','carousel--3','carousel-3.0',null];
  for(const a of invalid) assert.equal(panels.enqueue(id,a),400,String(a));
  assert.equal(panels.enqueue(id,'schedule-0-0-1439-100-1561'),202);
  const h=poll('|1-1320-420-20-0-15-1-0-0-10');
  assert.ok(h['X-Meter-Command'].endsWith(':schedule-0-0-1439-100-1561'));
  assert.equal(h['X-Meter-Command-Proof'],settingsProof(key,'command',nonce,h['X-Meter-Command']));
  assert.equal(poll()['X-Meter-Command'],undefined);
  assert.equal(panels.list()[0].automation,undefined);
  assert.equal(panels.list()[0].pending,null);
});
test('V6 rejects noncanonical and out of range state without changing the last valid state',()=>{
  const {panels,poll}=session();
  poll('|0-0-1439-5-1-0-0-1-0-10');
  const valid=panels.list()[0].automation;
  for(const suffix of ['1-0-0-5-0-0-0-0-0-10','2-0-1-5-0-0-0-0-0-10','1-1440-1-5-0-0-0-0-0-10',
    '1-0-1-4-0-0-0-0-0-10','1-0-1-101-0-0-0-0-0-10','1-0-1-5-1562-0-0-0-0-10','1-0-1-5-0-2-0-0-0-10',
    '1-0-1-5-0-3601-0-0-0-10','1-0-1-5-0-0-2-0-0-10','1-0-1-5-0-0-0-2-0-10','01-0-1-5-0-0-0-0-0-10',
    '1-00-1-5-0-0-0-0-0-10','1-0-1-5--1-0-0-0','1-0-1-5-0-0-0-0-0-10\n','1-0-1-5-0-0-0-0-0-10|x']) {
    assert.equal(poll('|'+suffix),undefined,suffix);
    assert.deepEqual(panels.list()[0].automation,valid,suffix);
  }
  for(const seconds of [0,3,9,10,999,1000,3599,3600]) {
    const {panels,poll}=session();poll('|1-0-1-100-1561-3600-1-1-0-10');
    assert.equal(panels.enqueue(id,'carousel-'+seconds),202);
  }
});

test('offline commands are canonical, signed, independent and withdrawn on V5 fallback',()=>{
  const invalid=['offline-1441-10','offline-1-4','offline-0-101','offline-01-10',
    'offline-1-010','offline--1-10','offline-1-10x','offline-1-10\n',
    'offline-1','offline-1-10-0','offline-1.0-10','offline-999999999999-10'];
  const {panels,poll}=session();
  poll('|0-0-1-5-0-0-0-0-0-10');
  for(const action of invalid) assert.equal(panels.enqueue(id,action),400,action);
  for(const suffix of ['1-0-1-5-0-0-0-0','1-0-1-5-0-0-0-0-1441-10',
    '1-0-1-5-0-0-0-0-1-4','1-0-1-5-0-0-0-0-0-101',
    '1-0-1-5-0-0-0-0-01-10','1-0-1-5-0-0-0-0-1-010']) {
    assert.equal(poll('|'+suffix),undefined,suffix);
    assert.equal(panels.list()[0].automation.minutes,0);
  }
  for(const [minutes,cap] of [[0,10],[1,5],[1440,100]]) {
    const {panels,poll}=session();
    poll(`|0-0-1-5-0-0-0-0-${minutes}-${cap}`);
    assert.equal(panels.list()[0].automation.minutes,minutes);
    assert.equal(panels.list()[0].automation.offlineCap,cap);
    const action=`offline-${minutes}-${cap}`;
    assert.equal(panels.enqueue(id,action),202);
    const h=poll(`|0-0-1-5-0-0-0-0-${minutes}-${cap}`);
    assert.ok(h['X-Meter-Command'].endsWith(':'+action));
    assert.equal(h['X-Meter-Command-Proof'],settingsProof(key,'command',nonce,h['X-Meter-Command']));
    assert.equal(poll()['X-Meter-Command'],undefined);
    assert.equal(panels.list()[0].pending,null);
    assert.equal(panels.enqueue(id,action),400);
    assert.equal(panels.enqueue(id,'brightness-55'),202);
  }
});
