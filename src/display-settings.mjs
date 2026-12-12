import { createHmac, randomBytes, timingSafeEqual } from 'node:crypto';

// A boot session identifies one live panel even when several share a host/pairing key.
// Never persist commands across a restart/re-pair; never infer settings from quota.
const LIVE = 75_000, WAIT = 145_000;
const reportPattern = /^([a-f0-9]{16}):(\d{1,3}):([01]):([01]):(\d{1,3}):(\d{1,2}):(\d{1,2}):([a-f0-9]{16}|-):([01]):([A-Za-z0-9 .?!-]{1,80})(?::(rb|br|r|b)(?::([0npfbrutsld]{3}))?)?(?![\s\S])/;
export function settingsProof(key, kind, nonce, text) {
  return createHmac('sha256', key).update(`codex-meter-v2\nsettings-${kind}\n${nonce}\n${text}`).digest('hex');
}
function permitted(action, s) {
  if (action === 'identify-key' || /^key-[0npfbrutsld]{3}$/.test(action)) return !!s.bindings;
  if (/^brightness-(?:[5-9]|[1-9]\d|100)$/.test(action) || /^night-[01]$/.test(action)) return true;
  if (['pages-rb','pages-br','pages-r','pages-b'].includes(action)) return ['rb','br','r','b'].includes(s.pages);
  if (/^dim-[01]$/.test(action)) return !!(s.flags & 1);
  if (action === 'theme-light' || action === 'theme-dark') return !!(s.flags & 64);
  if (action === 'previous' || action === 'next') return s.count > 1;
  const flag = {wifi:2, check:4, install:8, reset:16};
  return Object.hasOwn(flag, action) && Boolean(flag[action] & s.flags);
}
export function displaySettings(key, clock = Date.now) {
  const devices = new Map();
  function fresh(d) { return clock() - d.seen <= LIVE; }
  function expire(d) {
    if (d.pending && clock() >= d.pending.until) { d.pending = null; d.result = 'Expired without confirmation'; }
  }
  return {
    list() { return [...devices.values()].map(d => { expire(d); const {pending, ...view} = d; return {...view, online:fresh(d), pending:pending?.action ?? null}; }); },
    enqueue(id, action) {
      const d = devices.get(id);
      if (!d || !fresh(d)) return 409;
      expire(d);
      if (d.pending) return 409;
      if (!permitted(action, d)) return 400;
      d.pending = {id:randomBytes(8).toString('hex'), action, until:clock()+WAIT}; d.result = null;
      return 202;
    },
    report(nonce, text, mac, address, release) {
      if (!/^[a-f0-9]{32}$/.test(nonce) || typeof text !== 'string' || text.length > 200 || !/^[a-f0-9]{64}$/.test(mac ?? '')) return;
      const m = reportPattern.exec(text);
      if (!m || !timingSafeEqual(Buffer.from(mac,'hex'), Buffer.from(settingsProof(key,'report',nonce,text),'hex'))) return;
      const [,id,b,n,a,f,index,count,ack,ok,ota,pages,bindings] = m;
      if (+b < 5 || +b > 100 || +f > 127 || (+f & 96) === 32 || +index > +count || (+index === 0) !== (+count === 0)) return;
      const d = devices.get(id) ?? {id,pending:null,result:null};
      expire(d);
      if (ack === d.pending?.id) { d.result = ok === '1' ? 'Display acknowledged' : 'Display could not apply the request'; d.pending = null; }
      Object.assign(d,{brightness:+b, night:n==='1', autoDim:a==='1', flags:+f,index:+index,count:+count,ota,pages,bindings,address,release,seen:clock()});
      devices.delete(id); devices.set(id,d);
      if (devices.size > 16) devices.delete(devices.keys().next().value);
      if (!d.pending) return;
      const command = `${id}:${d.pending.id}:${d.pending.action}`;
      return {'X-Meter-Command':command,'X-Meter-Command-Proof':settingsProof(key,'command',nonce,command)};
    },
  };
}
