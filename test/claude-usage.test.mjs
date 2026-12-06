import test from 'node:test';
import assert from 'node:assert/strict';
import { quotaWindows, pollClaude, currentClaude } from '../src/claude-usage.mjs';
import { toDevicePayload } from '../src/device-payload.mjs';
const now=1800000000000;
const ok={loggedIn:true,authMethod:'claude.ai',email:'synthetic@example.invalid',orgId:'orgA'};
const fake=(before,after=before,version='2.1.337',during=before)=>{let reads=0;return async(_,args,input)=>{
 if(args[0]==='auth')return JSON.stringify(reads++?after:before);
 if(args[0]==='--version')return version;
 assert.deepEqual(input.trim().split('\n').map(l=>JSON.parse(l).request),[{subtype:'initialize'},{subtype:'get_usage',skip_behaviors:true}]);
 return [['owner',{account:{email:during.email,apiProvider:'firstParty'}}],['quota',{rate_limits_available:true,rate_limits:{five_hour:{utilization:0,resets_at:new Date(now+1200000)},seven_day:{utilization:100,resets_at:new Date(now+1800000)}}}]].map(([request_id,response])=>JSON.stringify({type:'control_response',response:{request_id,response,subtype:'success'}})).join('\n');
};};
test('Claude refuses a late quota from A, switched organization, unknown identity or unsupported source',async()=>{
 for(const source of [fake(ok,{...ok,email:'b@example.invalid'}),fake(ok,{...ok,orgId:'orgB'}),fake(ok,ok,'2.1.336'),fake({...ok,email:null}),fake(ok,ok,'2.1.337',{...ok,email:'other'})])assert.deepEqual(await pollClaude(source),{status:'waiting'});
 assert.deepEqual(await pollClaude(fake({loggedIn:false})),{status:'signed-out'});
 assert.deepEqual(await pollClaude(fake({loggedIn:true,authMethod:'api_key'})),{status:'unsupported'});
 assert.deepEqual(await pollClaude(async()=>{throw Object.assign(new Error(),{code:'ENOENT'});}),{status:'not-installed'});
});
test('Claude verified control windows: zero, stale, timeouts and expiry', async()=>{
 const s=await pollClaude(fake(ok),()=>now); assert.equal(s.status,'ok');assert.doesNotMatch(JSON.stringify(s),/synthetic|orgA/);
 const stale=currentClaude(s,now+600001); assert.equal(stale.status,'stale');
 assert.deepEqual(toDevicePayload(null,{status:'error'},now+600000,{accounts:[],claude:stale}).claude,['stale',now/1000,[100,600],[0,1200]]);
 assert.deepEqual(Object.keys(currentClaude(s,now+1300000).windows),['seven_day']);assert.deepEqual(currentClaude(s,now+2000000),{status:'waiting'});
 for(const v of [-1,101,null,'0',Infinity])assert.deepEqual(quotaWindows({five_hour:{used_percentage:v}},now),{});
});
