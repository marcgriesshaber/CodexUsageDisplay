const el = id => document.getElementById(id);
const buttons = [...document.querySelectorAll('[data-action]')];
const phone = location.pathname === '/phone/settings';
let ended = false;
if (phone) {
  el('dashboard-link').hidden = true;
  el('settings-source').textContent = 'CodexMeter · Display';
  el('account-hint').textContent = 'Switches the account on the display.';
  el('phone-end').hidden = false;
  el('phone-end').onclick = async () => {
    el('phone-end').disabled = true;
    try {
      const r = await fetch('/phone/end', {method:'POST', credentials:'same-origin', headers:{'X-Meter-Dashboard':'1'}});
      if (!r.ok && r.status !== 403) throw Error();
      ended = true; panels = []; render(); el('phone-end').hidden = true;
      el('link').textContent = 'Disconnected'; el('feedback').textContent = 'Phone access ended. Scan a new code on the display to reconnect.';
    } catch { el('phone-end').disabled = false; el('feedback').textContent = 'Could not end access. Please retry.'; }
  };
}
function expired(r) {
  if (phone && r.status === 403) { ended = true; panels = []; render(); location.replace('/phone'); return true; }
  return false;
}
let panels = [], selected = '', edited = false, sending = false;
const current = () => panels.find(d => d.id === selected);
function render() {
  const d = current(), ready = d?.online && !d.pending && !sending;
  el('picker').hidden = panels.length < 2;
  el('link').textContent = d?.online ? 'Connected' : d ? 'Offline' : 'Waiting';
  el('feedback').textContent = !d ? 'No compatible display yet. Pair over Wi-Fi and update both the companion and display. Firmware 1.2.9 cannot report settings.' : !d.online ? 'Last reported settings. Reconnect your display to make changes.' : d.pending ? 'Waiting for the display to acknowledge the request…' : d.result || 'Settings reported by your paired display.';
  if (!edited && d) el('brightness').value = d.brightness;
  el('brightness').disabled = !ready;
  el('level').textContent = d ? `${edited ? el('brightness').value : d.brightness}%` : '—';
  el('address').textContent = d ? `Wi-Fi · ${d.address.replace(/^::ffff:/,'')}` : 'No display connected.';
  el('account').textContent = d?.count ? `Account ${d.index} of ${d.count}` : 'No account reported.';
  el('ota').textContent = d?.ota || 'No update status reported.';
  el('version').textContent = `Firmware: ${d?.release || '—'}`;
  const flag = {dim:1,wifi:2,check:4,install:8,reset:16};
  for (const b of buttons) {
    const a = b.dataset.action;
    b.disabled = !ready || (flag[a] && !(d.flags & flag[a])) || (['next','previous'].includes(a) && d.count < 2);
    if (a === 'night' || a === 'dim') {
      const on = d && (a === 'night' ? d.night : d.autoDim);
      b.hidden = !d;
      b.setAttribute('aria-checked', String(!!on));
    }
  }
}
async function refresh() {
  try {
    const r = await fetch('/api/display-settings',{cache:'no-store',credentials:'same-origin'}); if (expired(r)) return; if (!r.ok) throw Error();
    panels = (await r.json()).devices;
    if (!current()) { selected = (panels.find(d => d.online) || panels[0])?.id || ''; edited = false; }
    el('panel').replaceChildren(...panels.map(d => new Option(`${d.address.replace(/^::ffff:/,'')} · ${d.id.slice(-4)}${d.online?'':' (offline)'}`, d.id, false, d.id === selected)));
    render();
  } catch { panels = []; render(); el('feedback').textContent = phone ? 'Display unavailable. Check your Wi-Fi connection.' : 'Companion unavailable. Check that the local service is running.'; }
}
el('panel').onchange = e => {selected=e.target.value;edited=false;render();};
el('brightness').oninput = () => {edited=true;el('level').textContent=`${el('brightness').value}%`;};
for (const b of buttons) b.onclick = async () => {
  const d=current(); if (!d?.online || d.pending || sending) return;
  let a=b.dataset.action;
  if (a==='brightness') a+=`-${el('brightness').value}`;
  if (a==='night') a+=d.night?'-0':'-1';
  if (a==='dim') a+=d.autoDim?'-0':'-1';
  sending=true;render();let failed=false;
  try {const r=await fetch('/api/display-settings?'+new URLSearchParams({id:d.id,action:a}),{method:'POST',credentials:'same-origin',headers:{'X-Meter-Dashboard':'1'}});if(expired(r)) return;failed=!r.ok;} catch {failed=true;}
  sending=false;edited=false;await refresh();if(failed) el('feedback').textContent='Request not accepted. Check the display connection and retry.';
};
async function poll(){if(ended)return;await refresh();if(!ended)setTimeout(poll,2500);} poll();
