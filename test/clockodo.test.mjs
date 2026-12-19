import test from 'node:test';
import assert from 'node:assert/strict';
import {mkdtempSync,existsSync,statSync,rmSync} from 'node:fs';
import {tmpdir} from 'node:os';
import {join} from 'node:path';
import {spawnSync} from 'node:child_process';
import {createClockodo,summarize} from '../src/clockodo.mjs';
import {displaySettings,settingsProof} from '../src/display-settings.mjs';

const date=(d,h)=>new Date(2026,11,d,h), now=+date(15,10);
const rows=[{id:1,type:1,users_id:42,billable:2,time_since:date(14,23),time_until:date(15,1)},
  {id:2,type:1,users_id:42,billable:0,time_since:date(15,9),time_until:null,clocked:true}];
test('local midnight, Monday boundary, timer, billed time, empty and lump sums',()=>{
  const {D,W,K}=summarize([...rows,{type:2},{type:3}],now);
  assert.equal(D.value,'2:00');assert.equal(D.detail,'Tracking since 09:00');assert.equal(D.chart,'900000000900000000000000');
  assert.equal(W.value,'3:00');assert.equal(W.chart,'5900000');assert.equal(K.label,'67% of 3:00 tracked');
  assert.equal(summarize([],now).K.chart,'0'.repeat(20));
  assert.equal(summarize([{...rows[0],time_since:date(13,23),time_until:date(14,1)}],now).W.value,'1:00');
});
test('verify before save, GET only, own paginated entries, restore and disconnect during refresh',async t=>{
  const dir=mkdtempSync(join(tmpdir(),'clockodo-')), path=join(dir,'clockodo.json');
  t.after(()=>rmSync(dir,{recursive:true,force:true}));
  let calls=0, deny=true, other=false;
  const request=async (url,options)=>{
    calls++;
    const u=new URL(url);
    assert.equal(u.origin,'https://my.clockodo.com');assert.equal(options.method,'GET');assert.equal(options.redirect,'error');
    assert.equal(options.headers['X-ClockodoApiKey'],'fixture-only');assert.equal(options.headers['X-Clockodo-External-Application'],'CodexMeter;demo@example.com');
    if (u.pathname==='/api/v4/users/me') return Response.json({data:{id:42}});
    assert.equal(u.pathname,'/api/v2/entries');assert.equal(u.searchParams.get('filter[users_id]'),'42');
    const page=Number(u.searchParams.get('page'));
    if (deny) return new Response(null,{status:403});
    return Response.json({entries:[{...rows[page-1],users_id:other?43:42}],paging:{current_page:page,count_pages:2,count_items:2}});
  };
  const opts={path,request,clock:()=>now}, c=createClockodo(opts);
  const login=()=>c.connect('demo@example.com','fixture-only');
  assert.equal(await login(),false);assert.ok(!existsSync(path));
  deny=false;other=true;assert.equal(await login(),false);assert.ok(!existsSync(path));
  other=false;assert.equal(await login(),true);assert.equal(c.status(),'connected');
  if(process.platform!=='win32')assert.equal(statSync(path).mode&0o777,0o600);
  const before=calls;assert.equal(c.snapshot('DWK').W.value,'3:00');assert.equal(calls,before);
  const restored=createClockodo(opts);restored.snapshot('rb');assert.equal(calls,before);
  restored.snapshot('D');await new Promise(r=>setImmediate(r));assert.equal(restored.snapshot('D').D.value,'2:00');
  const inflight=login();c.disconnect();assert.equal(await inflight,false);
  assert.equal(c.status(),'off');assert.ok(!existsSync(path));assert.ok(!c.snapshot('D').D.value);
});
test('signed capability gates Clockodo; encrypted summaries reach firmware without GitHub',()=>{
  const key='fixture',nonce='ab'.repeat(16),id='cd'.repeat(8);
  const panels=displaySettings(key,Date.now,{snapshot:()=>({state:'off'})},()=>summarize(rows,now));
  const poll=(pages,suffix)=>{
    const text=`${id}:65:0:1:64:1:2:-:1:idle:${pages}:np0|0|-|r|0-0-1-5-0-0-0-0-0-10${suffix}`;
    return panels.report(nonce,text,settingsProof(key,'report',nonce,text));
  };
  poll('rb','');assert.equal(panels.enqueue(id,'pages-rDWK'),400);
  assert.equal(poll('rDWK',''),undefined);
  poll('rb','|6');assert.equal(panels.enqueue(id,'pages-rDWK'),202);
  const headers=poll('rDWK','|6'), encrypted=headers['X-Meter-Widgets'];
  assert.match(encrypted,/^!/);assert.doesNotMatch(JSON.stringify(headers),/Tracking|billable/);
  if(process.env.METER_PRIVATE_DECODER){
    const {stdout,status}=spawnSync(process.env.METER_PRIVATE_DECODER,[encrypted,key,nonce,'widgets'],{encoding:'utf8'});
    assert.equal(status,0);assert.match(stdout,/D\|0\|2:00/);assert.match(stdout,/W\|0\|3:00/);assert.match(stdout,/K\|0\|2:00/);
    if(process.env.METER_TEST_SIMULATOR){
      const p=spawnSync(process.env.METER_TEST_SIMULATOR,['--settings-stdin'],{encoding:'utf8',env:{...process.env,SDL_VIDEODRIVER:'dummy'},input:`pages-rDWK\nwidgets-in ${stdout}\n`});
      assert.equal(p.status,0);assert.match(p.stdout,/rDWK/);assert.match(p.stdout,/^accepted$/m);
    }
  }
});
