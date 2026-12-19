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
test('local midnight, Monday boundary, timer, daily targets, empty and lump sums',()=>{
  const {D,W,K}=summarize([...rows,{type:2},{type:3}],now,28800);
  assert.equal(D.value,'2:00');assert.equal(D.detail,'1h 00m');assert.equal(D.chart,'900000000900000000000000');
  assert.equal(D.label,'Current task');assert.equal(summarize([],now).D.label,'No running timer');
  const night=summarize([{...rows[1],time_since:date(14,23)}],now+5*60000).D;
  assert.equal(night.value,'10:05');assert.equal(night.detail,'11h 05m');
  assert.equal(W.value,'3:00');assert.equal(W.chart,'5900000');assert.equal(K.label,'Target today   8:00');
  assert.equal(K.detail,'6:00 remaining');assert.equal(K.chart,'99999'+'0'.repeat(15));
  assert.equal(summarize([],now).K.detail,'Target unavailable');
  assert.equal(summarize([],now,0).K.detail,'No hours scheduled');
  assert.equal(summarize(rows,now,5400).K.detail,'0:30 over target');
  assert.equal(summarize(rows,now,7200).K.detail,'Target reached');
  assert.equal(summarize([{...rows[0],time_since:date(13,23),time_until:date(14,1)}],now).W.value,'1:00');
});
test('only Today resolves the active project, without exposing descriptions or losing time on permission errors',async t=>{
  const dir=mkdtempSync(join(tmpdir(),'clockodo-'));
  t.after(()=>rmSync(dir,{recursive:true,force:true}));
  let time=now, deny=false, stopped=false;
  const calls=[];
  const request=async (url,options)=>{
    const path=new URL(url).pathname;
    calls.push([options.method,path]);
    if(path==='/api/v4/users/me')return Response.json({data:{id:42}});
    if(path==='/api/v2/entries')return Response.json({entries:[{...rows[1],projects_id:7,text:'private',time_until:stopped?date(15,10):null}],paging:{current_page:1,count_pages:1,count_items:1}});
    return deny?new Response(null,{status:403}):Response.json({data:{id:7,name:'Büro | Test'}});
  };
  const c=createClockodo({path:join(dir,'key'),clock:()=>time,request});
  c.snapshot('W');assert.ok(await c.connect('demo@example.com','fixture-only'));assert.equal(calls.length,2);
  async function poll(){c.snapshot('D');await new Promise(r=>setImmediate(r));return c.snapshot('D').D;}
  const d=await poll();assert.equal(d.note,'Buro Test');assert.doesNotMatch(JSON.stringify(d),/private/);
  assert.deepEqual(calls.at(-1),['GET','/api/v4/projects/7']);
  deny=true;time+=60000;const missing=await poll();assert.equal(missing.note,'Project unavailable');assert.equal(missing.detail,'1h 01m');
  stopped=true;time+=60000;const idle=await poll();assert.equal(idle.note,'');assert.equal(idle.detail,'');assert.equal(calls.filter(x=>x[1].includes('projects')).length,2);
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
  const before=calls;assert.equal(c.snapshot('DW').W.value,'3:00');assert.equal(calls,before);
  const restored=createClockodo(opts);restored.snapshot('rb');assert.equal(calls,before);
  restored.snapshot('D');await new Promise(r=>setImmediate(r));assert.equal(restored.snapshot('D').D.value,'2:00');
  const inflight=login();c.disconnect();assert.equal(await inflight,false);
  assert.equal(c.status(),'off');assert.ok(!existsSync(path));assert.ok(!c.snapshot('D').D.value);
});
test('only the target page reads the personal report; cache, access denial and midnight',async t=>{
  const dir=mkdtempSync(join(tmpdir(),'clockodo-'));
  t.after(()=>rmSync(dir,{recursive:true,force:true}));
  let time=now,calls=0;
  const c=createClockodo({path:join(dir,'clockodo.json'),clock:()=>time,request:async(url,options)=>{
    assert.equal(options.method,'GET');
    if(url.endsWith('/me'))return Response.json({data:{id:42}});
    if(url.includes('/entries?'))return Response.json({entries:[],paging:{current_page:1,count_items:0,count_pages:0}});
    assert.equal(url,'https://my.clockodo.com/api/userreports/42?year=2026&type=3');
    if(++calls===2)return new Response(null,{status:403});
    const day_details=[{date:'2026-12-15',target:27000,target_raw:28800},{date:'2026-12-16',target:0}];
    return Response.json({userreport:{users_id:42,month_details:[{week_details:[{day_details}]}]}});
  }});
  assert.ok(await c.connect('demo@example.com','fixture'));assert.equal(calls,0);
  async function poll(){c.snapshot('K');await new Promise(r=>setImmediate(r));return c.snapshot('K');}
  assert.equal((await poll()).K.label,'Target today   7:30');
  time+=60001;await poll();assert.equal(calls,1);
  time+=300001;const missing=await poll();assert.equal(missing.K.detail,'Target unavailable');assert.equal(missing.D.value,'0:00');
  time=+date(16,1);assert.equal((await poll()).K.detail,'No hours scheduled');
});
test('signed capability gates Clockodo; encrypted summaries reach firmware without GitHub',()=>{
  const key='fixture',nonce='ab'.repeat(16),id='cd'.repeat(8);
  const panels=displaySettings(key,Date.now,{snapshot:()=>({state:'off'})},()=>summarize(rows,now,28800));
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
