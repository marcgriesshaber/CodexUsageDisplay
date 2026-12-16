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
  if(p.endsWith(`/commits/${sha}`)) return json({stats:{additions:15,deletions:6}});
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
  assert.equal(s.d.value,'--');assert.match(s.d.detail,/Read token/);assert.match(s.n.detail,/notifications access/);
  assert.match(s.c.detail,/Record/);
  assert.ok(calls.length<48);for(const c of calls){assert.equal(c.method,'GET');assert.equal(c.headers.Authorization,undefined);assert.equal(c.redirect,'error');}
  const count=calls.length; s.a.value='mutated';assert.equal(p.snapshot('example','ahmngctoldx').a.value,'42');assert.equal(calls.length,count);
  p.snapshot('','');
});

test('repository notifications are read only, identity gated and reduced to public counts',async()=>{
  const h=setup(url=>new URL(url).pathname==='/repos/example/project/notifications' ? json([
    {unread:true,repository:repo,reason:'mention',subject:{title:'not for display'}},
    {unread:true,repository:repo,reason:'review_requested'},
    {unread:false,repository:repo,reason:'mention'},
    {unread:true,repository:{...repo,private:true},reason:'mention'}
  ]) : fixture(url),{env:{METER_GITHUB_READ_TOKEN:'synthetic'}});
  h.provider.snapshot('example','n');await tick();const tile=h.provider.snapshot('example','n').n;
  assert.equal(tile.value,'2');assert.equal(tile.detail,'1 mentions 1 reviews');
  assert.doesNotMatch(JSON.stringify(tile),/not for display/);assert.ok(h.calls.every(c=>c.method==='GET'));
});

test('only enabled data is fetched, strict repository override and public default selection', async()=>{
  const {provider:p,calls}=setup(); p.snapshot('example','n');await tick();assert.equal(calls.length,0);
  p.snapshot('example','o');await tick();assert.equal(calls.length,2);assert.ok(calls[1].url.endsWith('/example/project'));
  for(const override of ['bad/../path','https://evil.test/repo','example/..','bad--owner/repo']) {
    const h=setup(fixture,{env:{METER_GITHUB_REPO:override}});h.provider.snapshot('example','o');await tick();assert.equal(h.calls.length,0);assert.match(h.provider.snapshot('example','o').o.detail,/Invalid repository/);
  }
  for(const login of ['a--b','/user','-bad','x'.repeat(40)]) assert.deepEqual(p.snapshot(login,'o'),{});
});

test('explicit synthetic token owner verified before public-repo alert read; no ambient token',async()=>{
  const h=setup(fixture,{env:{METER_GITHUB_READ_TOKEN:'synthetic-fixture-only',METER_GITHUB_REPO:'example/project',GH_TOKEN:'must-not-be-used'}});
  h.provider.snapshot('example','d');await tick();const s=h.provider.snapshot('example','d');assert.equal(s.d.value,'2');assert.equal(s.d.detail,'C1 H1 M0 L0');
  const authed=h.calls.filter(c=>c.headers.Authorization);assert.deepEqual(authed.map(c=>new URL(c.url).pathname),['/user','/repos/example/project/dependabot/alerts']);
  assert.ok(authed.every(c=>c.headers.Authorization==='Bearer synthetic-fixture-only'));assert.doesNotMatch(JSON.stringify(s),/synthetic|token/i);
  const bad=setup(url=>new URL(url).pathname==='/user'?json({login:'other',type:'User'}):fixture(url),{env:{METER_GITHUB_READ_TOKEN:'synthetic'}});
  bad.provider.snapshot('example','d');await tick();assert.match(bad.provider.snapshot('example','d').d.detail,/owner mismatch/);assert.ok(!bad.calls.some(c=>c.url.includes('/dependabot/')));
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
