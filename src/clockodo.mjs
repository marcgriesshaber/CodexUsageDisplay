import {readFileSync, writeFileSync, renameSync, rmSync} from 'node:fs';
import {randomUUID} from 'node:crypto';

const pad = n => String(n).padStart(2,'0');
const duration = ms => `${Math.floor(ms/3600000)}:${pad(Math.floor(ms/60000)%60)}`;
const localTime = d => `${pad(d.getHours())}:${pad(d.getMinutes())}`;
const scale = (values,max) => values.map(v => v ? Math.min(9,Math.max(1,Math.round(v*9/max))) : 0).join('');
function week(now) {
  const d = new Date(now);
  return Array.from({length:8},(_,i) => +new Date(d.getFullYear(),d.getMonth(),d.getDate()-(d.getDay()+6)%7+i));
}
function valid(c) {
  return typeof c?.email === 'string' && c.email.length <= 254 && /^[^\s;:@]+@[^\s;:@]+$/.test(c.email) &&
    typeof c.apiKey === 'string' && /^[!-~]{1,256}$/.test(c.apiKey);
}

// Only numeric summaries leave this module. Split at local midnight, not fixed 24-hour intervals.
export function summarize(entries, now, targetSeconds) {
  const edges = week(now), today = edges.findIndex(x=>x>now)-1;
  const hours = Array(24).fill(0), days = Array(7).fill(0);
  let running='', elapsed='';
  for (const e of entries) {
    if ([2,3].includes(e.type)) continue;
    const start=Date.parse(e.time_since), stop=e.time_until === null ? now : Date.parse(e.time_until);
    if (e.type!==1 || !Number.isFinite(start+stop) || stop<start ||
        (e.time_until===null && e.clocked!==true)) throw Error('Invalid entry');
    if (e.time_until===null && start<=now) {
      running=localTime(new Date(start));
      const minutes=Math.floor((now-start)/60000);
      elapsed=`${Math.floor(minutes/60)}h ${pad(minutes%60)}m`;
    }
    for (let i=0;i<=today;i++) {
      const a=Math.max(start,edges[i]), b=Math.min(stop,edges[i+1],now);
      if (b<=a) continue;
      days[i]+=b-a;
      if (i!==today) continue;
      for (let t=a;t<b;) {
        const d=new Date(t), end=Math.min(b,t+3600000-d.getMinutes()*60000-d.getSeconds()*1000-d.getMilliseconds());
        hours[d.getHours()]+=end-t;
        t=end;
      }
    }
  }
  const total=days.reduce((a,b)=>a+b), active=days.filter(Boolean).length;
  const actual=Math.floor(days[today]/60000);
  const known=Number.isFinite(targetSeconds) && targetSeconds>=0 && targetSeconds<=86400;
  const target=known ? Math.round(targetSeconds/60) : null;
  const delta=actual-target;
  const filled=target ? Math.min(20,Math.floor(20*actual/target)) : 0;
  return {
    D:{value:duration(days[today]),label:running?'Current task':'No running timer',
      detail:elapsed,note:'',chart:scale(hours,3600000)},
    W:{value:duration(total),label:`${active} ${active===1?'day':'days'} tracked`,
      detail:active ? `${duration(total/active)} per active day` : 'No time tracked yet',note:`${duration(days[today])} today`,chart:scale(days,Math.max(...days))},
    K:{value:duration(days[today]),label:known ? `Target today   ${duration(target*60000)}` : 'Tracked today',
      detail:!known ? 'Target unavailable' : !delta ? (target ? 'Target reached' : 'No hours scheduled') :
        `${duration(Math.abs(delta)*60000)} ${delta<0?'remaining':'over target'}`,
      note:running ? `Tracking since ${running}` : '',chart:target ? '9'.repeat(filled)+'0'.repeat(20-filled) : ''},
  };
}

async function readWeek(c, now, request, targets, today) {
  const headers={'X-ClockodoApiUser':c.email,'X-ClockodoApiKey':c.apiKey,'X-Clockodo-External-Application':`CodexMeter;${c.email}`};
  const signal=AbortSignal.timeout(15000);
  async function get(resource) {
    const response=await request('https://my.clockodo.com/api/'+resource,{method:'GET',redirect:'error',headers,signal});
    if (!response.ok) throw Error('Clockodo unavailable');
    return response.json();
  }
  const id=(await get('v4/users/me')).data?.id;
  if (!Number.isSafeInteger(id) || id<1) throw Error('Missing user');
  const iso=t=>new Date(t).toISOString().replace(/\.\d{3}Z$/,'Z');
  const entries=[], seen=new Set();
  for (let page=1;page<=10;page++) {
    // Include Sunday for shifts spanning Monday midnight. Never fetch the team's entries.
    const params=new URLSearchParams({'filter[users_id]':id,time_since:iso(week(now)[0]-26*3600000),time_until:iso(now),page,items_per_page:500});
    const {entries:rows,paging}=await get('v2/entries?'+params);
    if (!Array.isArray(rows) || paging?.current_page!==page || !Number.isInteger(paging.count_pages) || paging.count_pages<0) throw Error('Invalid page');
    for (const row of rows) {
      if (row.users_id!==id || !Number.isSafeInteger(row.id) || seen.has(row.id)) throw Error('Invalid entry');
      seen.add(row.id);
      entries.push(row);
    }
    if (page>=paging.count_pages && entries.length===paging.count_items) {
      const d=new Date(now), year=d.getFullYear();
      const date=`${year}-${pad(d.getMonth()+1)}-${pad(d.getDate())}`;
      // The report spans a whole year. Retain only today's adjusted target, never absence details.
      if (targets && (targets.id!==id || targets.date!==date || now>=targets.until)) {
        Object.assign(targets,{id,date,seconds:null,until:now+300000});
        try {
          const {userreport:r}=await get(`userreports/${id}?year=${year}&type=3`);
          if (r.users_id===id) {
            const day=r.month_details.flatMap(m=>m.week_details??[]).flatMap(w=>w.day_details??[]).find(x=>x.date===date);
            if (Number.isFinite(day?.target)) targets.seconds=day.target;
          }
        } catch { /* Missing report permission should not disable the entry widgets. */ }
      }
      const result=summarize(entries,now,targets?.seconds);
      if (result.D.detail) {
        const project=entries.findLast(e=>e.type===1 && e.time_until===null && Date.parse(e.time_since)<=now)?.projects_id;
        if (!Number.isSafeInteger(project) || project<=0) result.D.note='No project assigned';
        else if (today) {
          result.D.note='Project unavailable';
          try {
            const {data}=await get(`v4/projects/${project}`);
            if (data?.id===project && typeof data.name==='string') {
              const name=data.name.replace(/ß/g,'ss').normalize('NFKD').replace(/\p{M}/gu,'').replace(/[^ -~]|[|~]/g,' ').replace(/\s+/g,' ').trim();
              if (name) result.D.note=name.length>28 ? name.slice(0,25)+'...' : name;
            }
          } catch { /* A missing project permission must not hide the timer. */ }
        }
      }
      return result;
    }
    if (page>=paging.count_pages) break;
  }
  throw Error('Incomplete week');
}

export function createClockodo({path,request=fetch,clock=Date.now}) {
  let credentials, data, flight, next=0, state='off', generation=0;
  let targets={}, wantsTarget=false, wantsToday=false;
  try {
    const saved=JSON.parse(readFileSync(path,'utf8'));
    if (valid(saved)) { credentials=saved; state='loading'; }
    else state='error';
  } catch (e) { if (e.code!=='ENOENT') state='error'; }
  function update(c,save) {
    const epoch=++generation, now=clock();
    const cache=save ? {} : targets;
    flight=readWeek(c,now,request,wantsTarget ? cache : null,wantsToday).then(result=>{
      if (epoch!==generation) return false;
      if (save) {
        const tmp=path+'.'+randomUUID();
        try {
          writeFileSync(tmp,JSON.stringify(c),{mode:0o600,flag:'wx'});
          renameSync(tmp,path);
        } finally { rmSync(tmp,{force:true}); }
        credentials=c;
        targets=cache;
      }
      data=result; state='connected'; next=now+60000;
      return true;
    }).catch(()=>{
      if (epoch===generation && !save) { state='error'; data=null; next=clock()+120000; }
      return false;
    }).finally(()=>{ if (generation===epoch) flight=null; });
    return flight;
  }
  return {
    status:()=>state,
    async connect(email,apiKey) {
      if (!valid({email,apiKey})) return false;
      return update({email,apiKey},true);
    },
    disconnect() {
      rmSync(path,{force:true});
      generation++; credentials=data=flight=null; state='off';
      targets={};
    },
    snapshot(pages) {
      wantsTarget=pages.includes('K');
      wantsToday=pages.includes('D');
      if (!/[DWK]/.test(pages)) return {};
      if (credentials && !flight && (clock()>=next || (data && wantsTarget && !targets.date) ||
          (wantsToday && data?.D.detail && !data.D.note))) update(credentials,false);
      if (data && clock()<next+60000) return data;
      const empty={label:state==='off'?'Connect Clockodo':state==='loading'?'Loading Clockodo':'Clockodo unavailable',detail:'Companion settings',note:'Account / Clockodo'};
      return {D:empty,W:empty,K:empty};
    },
  };
}
