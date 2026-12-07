// Exercise the real service with isolated, synthetic CLI processes, never the owner's clients.
import test from 'node:test';
import assert from 'node:assert/strict';
import { spawn, spawnSync } from 'node:child_process';
import { once } from 'node:events';
import { cp, mkdir, mkdtemp, writeFile, rm } from 'node:fs/promises';
import net from 'node:net';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { setTimeout as sleep } from 'node:timers/promises';
const root = process.env.METER_TEST_PACKAGE ?? fileURLToPath(new URL('../',import.meta.url));
for (const [codex,claude] of [[false,false],[false,true],[true,false],[true,true]]) {
  test(`HTTP quota fixture: Codex=${codex}, Claude=${claude}`,async t => {
    const home = await mkdtemp(path.join(os.tmpdir(),'meter-fixture-'));
    let child, exited;
    t.after(async()=>{if(child){child.kill(); await exited;} await rm(home,{recursive:true,force:true,maxRetries:5});});
    const missing = path.join(home,'not-installed');
    const env = { HOME:home, USERPROFILE:home, PATH:home, METER_STATE_DIR:home, CODEX_HOME:path.join(home,'codex'),
      SYSTEMROOT:process.env.SYSTEMROOT ?? '',
      CODEX_EXECUTABLE:codex?process.execPath:missing, CLAUDE_EXECUTABLE:claude?path.join(home,'claude.cjs'):missing };
    let daemon = path.join(root,'src/daemon.mjs'), hook = path.join(root,'scripts/claude-statusline.mjs');
    if (process.env.METER_TEST_PACKAGE) {
      // Exercise the real packaged dispatcher and read its actual active version via /healthz.
      const slots = path.join(home,'.codex-meter-releases'), anchor = path.join(slots,'slot-anchor');
      await cp(root,path.join(slots,'slot-tested'),{recursive:true});
      await mkdir(path.join(anchor,'scripts'),{recursive:true});
      daemon = path.join(anchor,'scripts/companion-entry.mjs');
      await cp(path.join(root,'scripts/companion-entry.mjs'),daemon); await writeFile(path.join(anchor,'.managed'),'');
      await writeFile(path.join(slots,'current.json'),JSON.stringify({tag:'0.0.1',slot:'slot-tested',anchor:'slot-anchor'}));
      hook = path.join(slots,'statusline.cjs'); await writeFile(hook,"import('./slot-anchor/scripts/companion-entry.mjs');");
    }
    let c='A', x='A', fault=false, empty=false, tick=0;
    // Simulate restart with a legacy unbound A cache. No generation of the new daemon consumes it.
    await writeFile(path.join(home,'claude-quota.json'),JSON.stringify({at:Date.now(),windows:{five_hour:{used_percentage:99}}}));
    const config=()=>writeFile(path.join(home,'fixture.json'), JSON.stringify({c,x,fault,empty,tick})); await config();
    await writeFile(path.join(home,'claude.cjs'),`const {c,empty}=JSON.parse(require('fs').readFileSync('fixture.json')); const email=c+'-private-fixture@example.invalid'; if(process.argv[2]==='auth')console.log(JSON.stringify({loggedIn:true,authMethod:'claude.ai',email})); else if(process.argv[2]==='--version') console.log('2.1.337'); else require('readline').createInterface({input:process.stdin}).on('line',line=>{const {request_id,request}=JSON.parse(line);if(request.subtype==='get_usage' && require('fs').existsSync('switch-during-rpc')){require('fs').unlinkSync('switch-during-rpc');const f=JSON.parse(require('fs').readFileSync('fixture.json'));f.c='B';require('fs').writeFileSync('fixture.json',JSON.stringify(f));}const response=request.subtype==='initialize'?{account:{email,apiProvider:'firstParty'}}:{rate_limits_available:!empty,rate_limits:{five_hour:{utilization:c==='A'?26:63,resets_at:new Date(Date.now()+3600000)},seven_day:{utilization:91,resets_at:new Date(Date.now()+86400000)}}}; console.log(JSON.stringify({type:'control_response',response:{request_id,subtype:'success',response}}));});`);
    await writeFile(path.join(home,'app-server'),`
      const {x,fault}=JSON.parse(require('fs').readFileSync('fixture.json'));
      const window=usedPercent=>({usedPercent,windowDurationMins:300,resetsAt:Math.floor(Date.now()/1000)+3600});
      require('node:readline').createInterface({input:process.stdin}).on('line',line=>{
        const {id,method}=JSON.parse(line);
        if(id==null)return;
        let result={};
        if(method==='account/read')result={account:{type:'chatgpt',email:x+'-private-fixture@example.invalid',planType:'pro'}};
        if(method==='account/rateLimits/read')result={
          rateLimits:{limitId:'codex',primary:window(x==='A'?7:69)},
          rateLimitsByLimitId:{codex_spark:{limitId:'codex_spark',limitName:'Codex Spark',primary:window(36)}},
        };
        console.log(JSON.stringify(fault&&method==='account/rateLimits/read'?{id,error:{message:'private-fixture'}}:{id,result}));
      });`);
    // Let the test advance only the service's minute scheduler; real HTTP/CLI calls are unchanged.
    const clock=path.join(home,'clock.cjs'); await writeFile(clock,`const read=()=>{try{return JSON.parse(require('fs').readFileSync('fixture.json')).tick}catch{return 0}}; const now=Date.now.bind(Date); Date.now=()=>now()+read()*180000; const timer=setTimeout; global.setTimeout=(fn,ms,...a)=>{if(ms<60000||ms>65000)return timer(fn,ms,...a);const old=read();const h=setInterval(()=>{if(read()>old){clearInterval(h);fn(...a)}},10);return h;};`);
    if (claude) {
      const reset = Math.floor(Date.now()/1000)+3600;
      const ingest = spawnSync(process.execPath,[hook],{cwd:home,env,input:JSON.stringify({rate_limits:{five_hour:{used_percentage:26,resets_at:reset},seven_day:{used_percentage:91,resets_at:reset+86400}},cwd:'private-fixture'})});
      assert.equal(ingest.status,0); assert.equal(ingest.stdout.length,0);
    }
    const listener = net.createServer().listen(0,'127.0.0.1'); await once(listener,'listening'); const {port} = listener.address(); await new Promise(resolve=>listener.close(resolve));
    const url = `http://127.0.0.1:${port}`;
    child = spawn(process.execPath,['--require',clock,daemon,`--port=${port}`,'--owner-auth-only'],{env,cwd:home,stdio:['ignore','pipe','pipe']});
    exited = once(child,'exit');
    let logs=''; for(const stream of [child.stdout,child.stderr])stream.on('data',d=>logs+=d);
    let usage; for(let i=0;i<200;i++){
      usage=await fetch(url+'/api/usage').then(r=>r.json()).catch(()=>null);
      if(usage?.service.nextPollAt)break; await sleep(30);
    }
    assert.ok(usage?.service.nextPollAt,logs); assert.equal(usage.accounts.length, Number(codex)+Number(claude));
    const reply=await fetch(url+'/api/device'); const packet=await reply.json();
    assert.equal(reply.status,200); assert.equal(Boolean(packet.noProviders),!codex && !claude); assert.equal(packet.preferred?.primary.remaining ?? null,codex?93:null);
    assert.equal(packet.extras?.[0]?.primary.remaining ?? null,codex?64:null);
    assert.equal(packet.claude?.[2]?.[0] ?? null,claude?74:null);
    if(claude){ const account=usage.accounts.find(a=>a.id==='@claude'); assert.equal(account.status,'ok'); assert.equal(account.usage.account.type,'claude.ai'); assert.equal(packet.claude[3][0],9); }
    assert.doesNotMatch(JSON.stringify(usage)+logs,/private-fixture/);
    assert.equal((await (await fetch(url+'/healthz')).json()).release,process.env.METER_TEST_PACKAGE?'0.0.1':null);
    if(process.env.METER_TEST_SIMULATOR){
      const views = codex && claude
        ? [['default','codex'],['@claude','claude'],['@claude','claude-details','details']]
        : codex ? [['default','codex-only'],['default','codex-only-details','details']]
        : claude ? [['@claude','claude-only']] : [['','no-providers']];
      for(const [id,basename,page='overview'] of views){
        const out=path.join(process.env.METER_TEST_FRAMES??home,`${basename}.bmp`);
        const sim=spawnSync(process.env.METER_TEST_SIMULATOR,['--device-stdin','--account',id,'--page',page,'--screenshot',out],{env:{...process.env,SDL_VIDEODRIVER:'dummy'},input:JSON.stringify(packet)});
        assert.equal(sim.status,0,sim.stderr.toString());
      }
    }
    if(codex && claude){
      const late=()=>assert.equal(spawnSync(process.execPath,[hook],{env,cwd:home,input:JSON.stringify({rate_limits:{five_hour:{used_percentage:26}}})}).status,0);
      async function expectPair(cx,cl){
        ++tick; await config(); let p,u;
        for(let i=0;i<300;i++){u=await (await fetch(url+'/api/usage')).json();p=await (await fetch(url+'/api/device')).json();if(Date.parse(u.service.nextPollAt)>Date.now()+tick*180000 && (p.preferred?.primary.remaining??null)===cx && (p.claude?.[2]?.[0]??null)===cl)break;await sleep(30);}
        assert.equal(p.preferred?.primary.remaining??null,cx);assert.equal(p.claude?.[2]?.[0]??null,cl);
        assert.equal(u.usage?.preferred?.primary.remainingPercent??null,cx);assert.equal(u.accounts.find(a=>a.id==='@claude').usage?.preferred.primary.remainingPercent??null,cl);assert.doesNotMatch(JSON.stringify(u)+JSON.stringify(p)+logs,/private-fixture/);
        if(process.env.METER_TEST_SIMULATOR)for(const id of ['default','@claude']) {const render=spawnSync(process.env.METER_TEST_SIMULATOR,['--device-stdin','--account',id,'--screenshot',path.join(home,'switch.bmp')],{input:JSON.stringify(p),env:{...process.env,SDL_VIDEODRIVER:'dummy'}});assert.equal(render.status,0,render.stderr.toString());}
      }
      await writeFile(path.join(home,'switch-during-rpc'),'');await expectPair(93,null);
      c='B';empty=true;late();await expectPair(93,null);empty=false;await expectPair(93,37);late();await expectPair(93,37);
      x='B';fault=true;await expectPair(null,37);fault=false;await expectPair(31,37);
    }
  });
}
