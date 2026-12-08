import { spawn } from 'node:child_process';
import path from 'node:path';
import os from 'node:os';
import { backgroundProcessOptions } from './background-process.mjs';

const periods = { five_hour: 300, seven_day: 10080 };
const waiting = () => ({status:'waiting'});
function execute(cmd, args, stdin = '') {
  // Also support owner-selected, directly executable Node CLI entry scripts without a shell.
  const script = /\.[cm]?js$/i.test(cmd);
  return new Promise((resolve,reject) => {
    const child = spawn(script ? process.execPath : cmd, script ? [cmd,...args] : args,
      { ...backgroundProcessOptions(), stdio: ['pipe', 'pipe', 'ignore'], signal: AbortSignal.timeout(15000) });
    let length = 0;
    const chunks = [];
    child.stdout.on('data', (chunk) => {
      length += chunk.length;
      if (length <= 512 * 1024) chunks.push(chunk);
      else { child.kill(); reject(new Error('Claude CLI output exceeds the limit')); }
    });
    child.once('error', reject);
    child.once('close', (code) => {
      const stdout = Buffer.concat(chunks).toString('utf8');
      if (code === 0) return resolve(stdout);
      if (code === 1 && args[0] === 'auth') {
        try { if (JSON.parse(stdout).loggedIn === false) return resolve(stdout); } catch { /* not a sign-out response */ }
      }
      reject(new Error('Claude CLI did not complete'));
    });
    child.stdin.on('error',()=>{}); child.stdin.end(stdin);
  });
}

export function quotaWindows(limits, now) {
  const result = {};
  for (const key of Object.keys(periods)) {
    const w = limits?.[key];
    if (!Number.isFinite(w?.used_percentage) || w.used_percentage < 0 || w.used_percentage > 100) continue;
    if (w.resets_at != null && (!Number.isSafeInteger(w.resets_at) || w.resets_at <= now / 1000)) continue;
    result[key] = { used_percentage: w.used_percentage, resets_at: w.resets_at ?? null };
  }
  return result;
}

export async function pollClaude(run = execute, now = Date.now, observe = () => {}) {
  const name = process.platform === 'win32' ? 'claude.exe' : 'claude';
  const override = process.env.CLAUDE_EXECUTABLE;
  if (override && !path.isAbsolute(override)) return {status:'unavailable'};
  const candidates = override ? [override] : [path.join(os.homedir(),'.local','bin',name), ...(process.env.PATH ?? '').split(path.delimiter).filter(p => path.isAbsolute(p)).map(p => path.join(p,name))];
  for (const cmd of new Set(candidates)) {
    let before;
    const auth = async () => JSON.parse(await run(cmd,['auth','status']));
    try { before = await auth(); } catch(e) { if(e.code==='ENOENT')continue; return {status:'unavailable'}; }
    observe(before?.loggedIn && before.authMethod==='claude.ai' ? JSON.stringify([before.email,before.orgId]) : null);
    if(before?.loggedIn!==true) return {status:before?.loggedIn===false?'signed-out':'unavailable'};
    if(before.authMethod!=='claude.ai')return {status:'unsupported'};
    if(typeof before.email!=='string' || !before.email.trim())return waiting();
    try {
      // Do not send get_usage to older clients that may ignore skip_behaviors and scan transcripts.
      const v = /^(\d+)\.(\d+)\.(\d+)\b/.exec(await run(cmd,['--version']));
      if(!v || +v[1]!==2 || +v[2]!==1 || +v[3]<337)return waiting();
      const req = (id,subtype,params={}) => JSON.stringify({type:'control_request',request_id:id,request:{subtype,...params}})+'\n';
      const replies = new Map();
      const output = await run(cmd,['-p','--input-format','stream-json','--output-format','stream-json','--verbose','--no-session-persistence','--strict-mcp-config','--tools','','--settings','{"disableAllHooks":true}'],req('owner','initialize')+req('quota','get_usage',{skip_behaviors:true}));
      for(const line of output.trim().split('\n')) {
        const m=JSON.parse(line), r=m.response;
        if(m.type==='control_response' && r?.subtype==='success') replies.set(r.request_id,r.response);
      }
      const account=replies.get('owner')?.account, quota=replies.get('quota');
      const after=await auth();
      if(after.loggedIn!==true || after.authMethod!=='claude.ai' || before.email!==after.email || before.orgId!==after.orgId || account?.email!==before.email || account.apiProvider!=='firstParty' || !quota?.rate_limits_available)return waiting();
      const limits={};
      for(const k of Object.keys(periods)) { const w=quota.rate_limits?.[k]; if(w)limits[k]={used_percentage:w.utilization,resets_at:w.resets_at==null?null:Math.floor(Date.parse(w.resets_at)/1000)}; }
      const at=now(), windows=quotaWindows(limits,at);
      return Object.keys(windows).length ? {status:'ok',capturedAt:Math.floor(at/1000),windows} : waiting();
    } catch { return waiting(); }
  }
  return {status:'not-installed'};
}

export function currentClaude(state, now = Date.now()) {
  if (!state.windows) return state;
  const windows = quotaWindows(state.windows, now);
  if (!Object.keys(windows).length) return waiting();
  return { ...state, windows, status: now / 1000 - state.capturedAt > 600 ? 'stale' : state.status };
}

export function claudeAccount(state) {
  const buckets = Object.fromEntries(Object.entries(state.windows ?? {}).map(([key, w]) => [key, {
    limitId: key, limitName: key === 'five_hour' ? '5-hour limit' : '7-day limit',
    primary: { usedPercent: w.used_percentage, remainingPercent: 100 - w.used_percentage,
      windowDurationMins: periods[key], resetsAt: w.resets_at },
  }]));
  const preferred = buckets.five_hour ?? buckets.seven_day;
  return { id: '@claude', label: 'Claude Code', status: state.status,
    usage: preferred ? { capturedAt: new Date(state.capturedAt * 1000).toISOString(),
      account: { type: 'claude.ai' }, preferred, buckets } : null };
}
