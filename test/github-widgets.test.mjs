import test from 'node:test';
import assert from 'node:assert/strict';
import { createGitHubWidgets } from '../src/github-widgets.mjs';
const tick = async () => { for (let i=0;i<80;i++) await new Promise(r=>setImmediate(r)); };
const json = (data, status=200, headers={}) => new Response(JSON.stringify(data), {status, headers});
const sha = 'a'.repeat(40);
const repo = { full_name:'example/project', private:false, visibility:'public', fork:false, owner:{login:'example'}, stargazers_count:12, forks_count:3, subscribers_count:4 };
const date = Date.parse('2026-12-16T12:00:00Z');
function fixture(url) {
  const u = new URL(url), p=u.pathname;
  if (u.hostname==='github.com') {
    return new Response(Array.from({length:365},(_,i)=>`<td data-level="${i%5}" data-date="${new Date(date-(364-i)*86400000).toISOString().slice(0,10)}"></td>`).reverse().join(''));
  }
  if (p==='/user') return json({login:'example',type:'User'});
  if (p==='/search/commits') return json({total_count:2,incomplete_results:false});
  if (p.endsWith('/repos') && p.startsWith('/users/')) return json([{...repo,private:true,full_name:'example/private'}, {...repo,fork:true}, repo]);
  if (p.endsWith('/events/public')) return json([
    {type:'PushEvent',actor:{login:'example'},created_at:'2026-12-16T10:00:00Z',payload:{commits:[{},{}]}},
    {type:'PullRequestEvent',actor:{login:'example'},created_at:'2026-12-16T10:00:00Z',payload:{action:'opened'}},
    {type:'PullRequestReviewEvent',actor:{login:'example'},created_at:'2026-12-16T10:00:00Z',payload:{action:'created'}}]);
  if(p==='/repos/example/project') return json(repo);
  if(p.endsWith('/actions/runs')) return json({total_count:42,workflow_runs:[{status:'in_progress'},{status:'completed',conclusion:'failure'}]});
  if(p.endsWith('/releases/latest')) return json({tag_name:'v1|bad~',assets:[{download_count:10},{download_count:2}]});
  if(p.endsWith('/dependabot/alerts')) return json([{security_advisory:{severity:'high'}},{security_advisory:{severity:'critical'}}]);
  if(p.endsWith('/pulls')) return json([{number:1}]);
  if(p.endsWith('/pulls/1')) return json({state:'open',draft:false,mergeable:true,mergeable_state:'clean',base:{repo},head:{sha}});
  if(p.endsWith('/check-runs')) return json({total_count:1,check_runs:[{status:'completed',conclusion:'success'}]});
  if(p.endsWith('/status')) return json({total_count:0,state:'pending'});
  if(p.endsWith('/reviews')) return json([{state:'APPROVED'}]);
  if(p.endsWith('/commits')) return json([{sha}]);
  if(p.endsWith(`/commits/${sha}`)) return u.searchParams.get('per_page')==='1'
    ? json({stats:{additions:15,deletions:6}}) : new Response(' '.repeat(1048577));
  throw Error(`Unexpected fixture request ${url}`);
}
function setup(handler=fixture, extra={}) {
  const calls=[]; let time=date;
  const provider=createGitHubWidgets({env:{},now:()=>time,fetchImpl:async(url,opts)=>{calls.push({url,...opts});return handler(url,opts);},...extra});
  return {provider,calls,advance:n=>{time+=n;}};
}
const assertFields = map => { for(const f of Object.values(map)) {
  for(const [key,max] of [['value',12],['label',26],['detail',28],['note',28]]) {assert.equal(typeof f[key],'string');assert.ok(f[key].length<=max);assert.match(f[key],/^[\x20-\x7e]*$/);assert.doesNotMatch(f[key],/[|~]/);}
  if(f.chart) assert.match(f.chart,/^[0-9]{1,84}$/);
}};

test('all eleven pages use bounded real fixtures and public-only requests', async()=>{
  const {provider:p,calls}=setup();
  assert.deepEqual(p.snapshot('', 'ahmngctoldx'),{}); assert.equal(calls.length,0);
  const first=p.snapshot('example','ahmngctoldx'); assert.equal(Object.keys(first).length,11); assertFields(first);
  await tick(); const s=p.snapshot('example','ahmngctoldx'); assertFields(s);
  assert.equal(s.a.value,'42'); assert.equal(s.h.value,'1');assert.equal(s.m.value,'1');assert.equal(s.g.chart.length,84);
  assert.equal(s.t.value,'2');assert.equal(s.o.value,'12');assert.equal(s.l.value,'12');assert.equal(s.x.value,'+15');
  assert.equal(s.d.value,'--');assert.match(s.d.detail,/Credential/);assert.match(s.n.detail,/notifications access/);
  assert.match(s.c.detail,/Record/);
  assert.ok(calls.length<48);for(const c of calls){assert.equal(c.method,'GET');assert.equal(c.headers.Authorization,undefined);assert.equal(c.redirect,'error');}
  const count=calls.length; s.a.value='mutated';assert.equal(p.snapshot('example','ahmngctoldx').a.value,'42');assert.equal(calls.length,count);
  p.snapshot('','');
});

test('only enabled data is fetched, strict repository override and public default selection', async()=>{
  const {provider:p,calls}=setup(); p.snapshot('example','n');await tick();assert.equal(calls.length,0);
  p.snapshot('example','o');await tick();assert.equal(calls.length,2);assert.ok(calls[1].url.endsWith('/example/project'));
  for(const override of ['bad/../path','https://evil.test/repo','example/..','bad--owner/repo']) {
    const h=setup(fixture,{env:{METER_GITHUB_REPO:override}});h.provider.snapshot('example','o');await tick();assert.equal(h.calls.length,0);assert.match(h.provider.snapshot('example','o').o.detail,/Invalid repository/);
  }
  for(const login of ['a--b','/user','-bad','x'.repeat(40)]) assert.deepEqual(p.snapshot(login,'o'),{});
});

test('private repository and unknown mergeability fail closed; draft or blocked is never ready',async()=>{
  const privateRepo=setup(url=>new URL(url).pathname==='/repos/example/project'?json({...repo,private:true}):fixture(url),{env:{METER_GITHUB_READ_TOKEN:'synthetic'}});
  privateRepo.provider.snapshot('example','d');await tick();assert.equal(privateRepo.calls.length,2);assert.equal(privateRepo.provider.snapshot('example','d').d.value,'--');
  for(const delta of [{draft:true},{mergeable:null},{mergeable_state:'unstable'},{mergeable_state:'blocked'},{mergeable_state:'unknown'},{state:'closed'}]){
    const h=setup(url=>new URL(url).pathname.endsWith('/pulls/1')?json({state:'open',draft:false,mergeable:true,mergeable_state:'clean',base:{repo},...delta}):fixture(url));
    h.provider.snapshot('example','m');await tick();assert.equal(h.provider.snapshot('example','m').m.value,'0');
  }
});

test('expiry preserves stale data on failure; rate limits prevent repeated requests',async()=>{
  let fail=false; const h=setup(url=>fail?json({},503):fixture(url));h.provider.snapshot('example','o');await tick();fail=true;h.advance(300001);
  assert.equal(h.provider.snapshot('example','o').o.stale,true);await tick();assert.equal(h.provider.snapshot('example','o').o.value,'12');assert.equal(h.provider.snapshot('example','o').o.stale,true);
  const limited=setup(()=>json({},429,{'retry-after':'600'}));limited.provider.snapshot('example','o');await tick();limited.advance(300001);limited.provider.snapshot('example','o');await tick();assert.equal(limited.calls.length,1);
});

test('generation cancellation rejects late account and selection results',async()=>{
  let resolve; const h=setup(url=>url.includes('/users/old/')?new Promise(r=>{resolve=r;}):fixture(url));
  h.provider.snapshot('old','o');h.provider.snapshot('example','a');await tick();resolve(json([repo]));await tick();assert.equal(h.provider.snapshot('example','a').a.value,'42');assert.ok(h.calls[0].signal.aborted);
  h.provider.snapshot('example','o');h.provider.snapshot('','');await tick();assert.deepEqual(h.provider.snapshot('',''),{});
});

test('deadline settles even if fetch ignores abort; malformed and oversized responses fail safely',async()=>{
  let fire;const h=setup(()=>new Promise(()=>{}),{setTimeoutImpl:fn=>{fire=fn;return 1;},clearTimeoutImpl:()=>{}});
  h.provider.snapshot('example','o');fire();await tick();assert.match(h.provider.snapshot('example','o').o.detail,/timed out/);assert.ok(h.calls[0].signal.aborted);
  for(const handler of [()=>new Response(' '.repeat(1048577)),()=>json({}),()=>new Response('not json')]){
    const x=setup(handler);x.provider.snapshot('example','o');await tick();const s=x.provider.snapshot('example','o');assert.equal(s.o.value,'--');assertFields(s);
  }
});

test('observed star trend, calendar gaps and failing checks are explicit',async()=>{
  let stars=12;
  const h=setup(url=>new URL(url).pathname==='/repos/example/project'?json({...repo,stargazers_count:stars}):fixture(url));
  h.provider.snapshot('example','o');await tick();assert.match(h.provider.snapshot('example','o').o.note,/another refresh/);
  stars=15;h.advance(300001);h.provider.snapshot('example','o');await tick();assert.match(h.provider.snapshot('example','o').o.note,/\+3 since refresh/);
  const badCalendar=setup(url=>url.startsWith('https://github.com/')?new Response('<td data-date="2026-12-16" data-level="3">'):fixture(url));
  badCalendar.provider.snapshot('example','gc');await tick();assert.equal(badCalendar.provider.snapshot('example','gc').g.value,'--');assert.equal(badCalendar.calls.length,1);
  const failed=setup(url=>url.includes('/check-runs')?json({total_count:1,check_runs:[{status:'completed',conclusion:'failure'}]}):fixture(url));
  failed.provider.snapshot('example','h');await tick();assert.equal(failed.provider.snapshot('example','h').h.value,'0');
});

test('request budget survives selection changes and suppresses further network load',async()=>{
  const h=setup();
  for(let i=0;i<30;i++){h.provider.snapshot('example',i%2?'o':'a');await tick();}
  assert.equal(h.calls.length,50);
  assertFields(h.provider.snapshot('example','a'));
  h.advance(3600001);h.provider.snapshot('example','o');await tick();assert.ok(h.calls.length>50);
});

const credential = {token:'synthetic-fixture-only',generation:1};
const privateOrg = {...repo, full_name:'fixture-org/private-project', private:true, visibility:'private', owner:{login:'fixture-org'}};
function authenticatedFixture(url, opts) {
  const u = new URL(url), p = u.pathname;
  if (p === '/user/repos') return json([{...privateOrg,fork:true},privateOrg]);
  if (p === '/graphql') {
    assert.equal(opts.method,'POST');
    const {query,variables}=JSON.parse(opts.body);
    assert.deepEqual(variables,{login:'example'});
    assert.match(query,/^query\(/);
    assert.doesNotMatch(query,/mutation|example/);
    return json({data:{user:{contributionsCollection:{contributionCalendar:{weeks:[{contributionDays:Array.from({length:365},(_,i)=>({date:new Date(date-(364-i)*86400000).toISOString().slice(0,10),contributionCount:i%5,contributionLevel:['NONE','FIRST_QUARTILE','SECOND_QUARTILE','THIRD_QUARTILE','FOURTH_QUARTILE'][i%5]}))}]}}}}});
  }
  if (p === '/notifications') return json([
    {unread:true,repository:privateOrg,reason:'mention'},
    {unread:true,repository:repo,reason:'review_requested'},
    {unread:false,repository:privateOrg,reason:'mention'}]);
  if (p === '/users/example/events') return fixture(url.replace('/events?','/events/public?'));
  if (p === '/repos/fixture-org/private-project') return json(privateOrg);
  if (p.endsWith('/pulls/1')) return json({state:'open',draft:false,mergeable:true,mergeable_state:'clean',base:{repo:privateOrg},head:{sha}});
  return fixture(url.replace('/fixture-org/private-project','/example/project'));
}
test('all authenticated widgets include private organization data with read-only fixed origins',async()=>{
  const h=setup(authenticatedFixture);
  h.provider.snapshot('example','ahmngctoldx',credential);await tick();
  const s=h.provider.snapshot('example','ahmngctoldx',credential);assertFields(s);
  for(const [key,value] of Object.entries({a:'42',h:'1',m:'1',n:'2',t:'2',o:'12',l:'12',d:'2',x:'+15'})) assert.equal(s[key].value,value,key);
  assert.equal(s.g.chart.length,84);assert.match(s.c.detail,/Record/);
  assert.equal(h.calls[0].url,'https://api.github.com/user/repos?affiliation=owner,collaborator,organization_member&sort=pushed&direction=desc&per_page=100');
  for(const c of h.calls){assert.equal(c.method,c.url==='https://api.github.com/graphql'?'POST':'GET');assert.equal(c.redirect,'error');assert.equal(new URL(c.url).origin,'https://api.github.com');assert.equal(c.headers.Authorization,'Bearer synthetic-fixture-only');}
  assert.ok(!h.calls.some(c=>new URL(c.url).pathname==='/user'));
  assert.doesNotMatch(JSON.stringify(s),/synthetic|private-project/);
});
test('no release and missing alert permissions leave authorized widgets available',async()=>{
  const h=setup((url,opts)=>url.includes('/releases/latest')?json({},404):url.includes('/dependabot/')?json({},403):authenticatedFixture(url,opts));
  h.provider.snapshot('example','dlno',credential);await tick();
  const data=h.provider.snapshot('example','dlno',credential);
  assert.deepEqual([data.d.value,data.l.value,data.n.value,data.o.value],['--','--','2','12']);
  assert.equal(data.l.label,'No visible release');
  assert.equal(data.d.detail,'No access to alerts');
  const disabled=setup((url,opts)=>url.includes('/dependabot/')?json({message:'Dependabot alerts are disabled for this repository.'},403):authenticatedFixture(url,opts));
  disabled.provider.snapshot('example','d',credential);await tick();
  assert.equal(disabled.provider.snapshot('example','d',credential).d.detail,'Alerts disabled for repo');
});
test('today uses local author dates and counts merges independently of push events',async()=>{
  const start=new Date(date).setHours(0,0,0,0);
  const event=(action,at=start,login='example',merged=false)=>({type:'PullRequestEvent',created_at:new Date(at).toISOString(),actor:{login},payload:{action,pull_request:{merged}}});
  const h=setup(url=>{
    const u=new URL(url);
    if(u.pathname==='/search/commits'){
      const [from,to]=u.searchParams.get('q').split('author:example author-date:')[1].split('..');
      assert.equal(Date.parse(from),start);
      assert.equal(Date.parse(to),new Date(date).setHours(23,59,59,0));
      return json({total_count:4,incomplete_results:false});
    }
    return json([event('merged'),event('closed',start,'Example',true),event('opened'),event('closed'),event('merged',start-1),event('merged',start,'other')]);
  });
  h.provider.snapshot('example','t',credential);await tick();
  const t=h.provider.snapshot('example','t',credential).t;
  assert.equal(t.value,'4');assert.equal(t.detail,'1 opened  2 merged');
  const partial=setup(()=>json({total_count:0,incomplete_results:true}));
  partial.provider.snapshot('example','t');await tick();
  assert.equal(partial.provider.snapshot('example','t').t.value,'--');
});
test('private override and PR base validation; ambient tokens ignored',async()=>{
  const h=setup(authenticatedFixture,{env:{METER_GITHUB_REPO:privateOrg.full_name}});
  h.provider.snapshot('example','m',credential);await tick();assert.equal(h.provider.snapshot('example','m',credential).m.value,'1');assert.ok(!h.calls.some(c=>c.url.includes('/user/repos')));
  const bad=setup((url,opts)=>new URL(url).pathname.endsWith('/pulls/1')?json({base:{repo},head:{sha}}):authenticatedFixture(url,opts));
  bad.provider.snapshot('example','hm',credential);await tick();assert.equal(bad.provider.snapshot('example','hm',credential).h.value,'--');assert.equal(bad.provider.snapshot('example','hm',credential).m.value,'--');assert.ok(!bad.calls.some(c=>c.url.includes('/check-runs')));
  const anon=setup(fixture,{env:{METER_GITHUB_READ_TOKEN:'must-be-ignored',GH_TOKEN:'must-be-ignored'}});
  anon.provider.snapshot('example','nd');await tick();assert.equal(anon.calls.length,2);assert.ok(anon.calls.every(c=>!c.headers.Authorization));
});
test('credential changes clear private values and permission loss clears all cached pages',async()=>{
  let fail=false; const h=setup((url,opts)=>fail?json({},403):authenticatedFixture(url,opts));
  h.provider.snapshot('example','ol',credential);await tick();assert.equal(h.provider.snapshot('example','ol',credential).o.value,'12');
  const switched=h.provider.snapshot('example','ol',{...credential,generation:2});assert.equal(switched.o.value,'--');await tick();
  fail=true;h.advance(300001);h.provider.snapshot('example','ol',{...credential,generation:2});await tick();
  const denied=h.provider.snapshot('example','ol',{...credential,generation:2});assert.equal(denied.o.value,'--');assert.equal(denied.l.value,'--');
  const count=h.calls.length;h.advance(3600001);h.provider.snapshot('example','ol',{...credential,generation:2});await tick();assert.equal(h.calls.length,count);
  h.provider.snapshot('example','ol');await tick();assert.ok(h.calls.slice(count).every(c=>!c.headers.Authorization));
});
test('authenticated refresh budget does not starve extended pages',async()=>{
 const h=setup(authenticatedFixture);
 for(let i=0;i<4;i++){h.provider.snapshot('example','ahmngctoldx',credential);await tick();h.advance(300001);}
 assert.ok(h.calls.length>50);const s=h.provider.snapshot('example','ahmngctoldx',credential);assert.equal(s.x.value,'+15');assert.equal(s.t.value,'2');await tick();
});

test('full PR and commit windows leave budget for every authenticated page',async()=>{
 const h=setup((url,opts)=>{
  const p=new URL(url).pathname;
  if(p.endsWith('/pulls'))return json(Array.from({length:8},(_,i)=>({number:i+1})));
  if(/\/pulls\/[1-8]$/.test(p))return json({state:'open',draft:false,mergeable:true,mergeable_state:'clean',base:{repo:privateOrg},head:{sha}});
  if(p.startsWith('/repos/') && p.endsWith('/commits'))return json(Array.from({length:20},()=>({sha})));
  return authenticatedFixture(url,opts);
 });
 h.provider.snapshot('example','ahmngctoldx',credential);await tick();
 const s=h.provider.snapshot('example','ahmngctoldx',credential);
 assert.equal(s.h.value,'8');assert.equal(s.m.value,'8');assert.equal(s.x.value,'+300');
 for(const tile of Object.values(s))assert.notEqual(tile.value,'--');
 assert.ok(h.calls.length>50);assert.ok(h.calls.length<=128);
});
test('401 and hidden private repository 404 revoke cached authenticated data',async()=>{
 for(const status of [401,404]){
  let fail=false;const h=setup((url,opts)=>fail?json({},status):authenticatedFixture(url,opts));
  h.provider.snapshot('example','o',credential);await tick();fail=true;h.advance(300001);
  h.provider.snapshot('example','o',credential);await tick();assert.equal(h.provider.snapshot('example','o',credential).o.value,'--');
 }
});
