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
const validPages = d => typeof d?.pages === 'string' && /^(rb|br|r|b)$/.test(d.pages);
function renderWidgets(d, ready) {
  const supported = validPages(d), pages = supported ? d.pages : '';
  for (const key of ['r', 'b']) {
    const input = el(`widget-${key}`);
    input.checked = pages.includes(key);
    input.disabled = !ready || !supported || (pages === key);
  }
  const names = {r:'Usage rings', b:'Usage bars'};
  const rows = [...pages].map((key, index) => {
    const row = document.createElement('li');
    const label = document.createElement('span'); label.textContent = names[key]; row.append(label);
    if (pages.length === 2) {
      const button = document.createElement('button'); button.type = 'button';
      button.textContent = index === 0 ? 'Move down' : 'Move up';
      button.setAttribute('aria-label', `${button.textContent}: ${names[key]}`);
      button.disabled = !ready;
      const id = d.id, original = pages;
      button.onclick = () => {
        if (current()?.id === id && current()?.pages === original) sendAction(`pages-${[...original].reverse().join('')}`);
      };
      row.append(button);
    }
    return row;
  });
  const fixed = document.createElement('li');
  fixed.textContent = 'Settings';
  const note = document.createElement('small'); note.textContent = 'Always last · required'; fixed.append(note); rows.push(fixed);
  el('widget-order').replaceChildren(...rows);
  el('widgets-state').textContent = !supported ? 'Widget pages unavailable. Update the display firmware to configure them.' :
    d.pending || sending ? 'Waiting for display confirmation…' : !d.online ? 'Last reported order. Display is offline.' : 'Order confirmed by display. Settings always stays last.';
}
for (const key of ['r', 'b']) el(`widget-${key}`).onchange = () => {
  const d = current();
  if (!validPages(d)) return render();
  const pages = el(`widget-${key}`).checked ? d.pages + key : d.pages.replace(key, '');
  if (!/^(rb|br|r|b)$/.test(pages)) return render();
  sendAction(`pages-${pages}`);
};
function render() {
  const d = current(), ready = d?.online && !d.pending && !sending;
  renderWidgets(d, ready);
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
let refreshSequence = 0;
async function refresh() {
  const sequence = ++refreshSequence;
  try {
    const r = await fetch('/api/display-settings',{cache:'no-store',credentials:'same-origin'}); if (expired(r)) return; if (!r.ok) throw Error();
    const data = await r.json();
    if (sequence !== refreshSequence || ended) return;
    panels = data.devices;
    if (!current()) { selected = (panels.find(d => d.online) || panels[0])?.id || ''; edited = false; }
    el('panel').replaceChildren(...panels.map(d => new Option(`${d.address.replace(/^::ffff:/,'')} · ${d.id.slice(-4)}${d.online?'':' (offline)'}`, d.id, false, d.id === selected)));
    render();
  } catch { if (sequence !== refreshSequence || ended) return; panels = []; render(); el('feedback').textContent = phone ? 'Display unavailable. Check your Wi-Fi connection.' : 'Companion unavailable. Check that the local service is running.'; }
}
el('panel').onchange = e => {selected=e.target.value;edited=false;render();};
el('brightness').oninput = () => {edited=true;el('level').textContent=`${el('brightness').value}%`;};
async function sendAction(a) {
  const d=current(); if (!d?.online || d.pending || sending) return;
  if (a==='brightness') a+=`-${el('brightness').value}`;
  if (a==='night') a+=d.night?'-0':'-1';
  if (a==='dim') a+=d.autoDim?'-0':'-1';
  ++refreshSequence; sending=true;render();let failed=false;
  try {const r=await fetch('/api/display-settings?'+new URLSearchParams({id:d.id,action:a}),{method:'POST',credentials:'same-origin',headers:{'X-Meter-Dashboard':'1'}});if(expired(r)) return;failed=!r.ok;} catch {failed=true;}
  sending=false;edited=false;await refresh();if(failed) el('feedback').textContent='Request not accepted. Check the display connection and retry.';
}
for (const b of buttons) b.onclick = () => sendAction(b.dataset.action);
async function poll(){if(ended)return;await refresh();if(!ended)setTimeout(poll,2500);} poll();
