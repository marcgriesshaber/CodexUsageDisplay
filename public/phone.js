// Remove the fragment before loading or interacting with the page.
(() => {
  let secret = location.hash.slice(1);
  history.replaceState(null, '', location.pathname + location.search);
  const valid = /^[0-9a-f]{64}$/.test(secret);
  if (!valid) secret = '';
  document.addEventListener('DOMContentLoaded', () => {
    const el = id => document.getElementById(id);
    let stopped = false, timer;
    const message = text => { el('feedback').textContent = text; };
    const expired = () => {
      stopped = true;
      clearTimeout(timer);
      el('comparison').hidden = true;
      el('code').textContent = '';
      message('Phone access expired. Open a new QR code on the display.');
    };
    async function poll() {
      if (stopped) return;
      try {
        const r = await fetch('/phone/status', {cache: 'no-store', credentials: 'same-origin'});
        if (stopped) return;
        if (r.status === 403) { expired(); return; }
        if (!r.ok) throw Error();
        const result = await r.json();
        if (stopped) return;
        if (result.active === true) { location.replace('/phone/settings'); return; }
        if (result.active !== false) throw Error();
      } catch {
        if (stopped) return;
        message('Cannot reach the display. Reconnecting…');
      }
      timer = setTimeout(poll, 1500);
    }
    el('claim').disabled = !valid;
    message(valid ? 'Tap Connect, then compare the code with your display.' : 'Open a new QR code on the display to connect.');
    el('claim').onclick = async () => {
      if (!secret) return;
      el('claim').disabled = true;
      const body = secret;
      secret = '';
      try {
        const r = await fetch('/phone/claim', {method: 'POST', credentials: 'same-origin', cache: 'no-store', headers: {'X-Meter-Dashboard': '1', 'Content-Type': 'text/plain'}, body});
        if (!r.ok) throw Error();
        const result = await r.json();
        if (typeof result.code !== 'string' || !result.code.length) throw Error();
        el('code').textContent = result.code;
        el('comparison').hidden = false;
        el('end').hidden = false;
        message('Waiting for approval on the display…');
        poll();
      } catch { expired(); }
    };
    el('end').onclick = async () => {
      stopped = true;
      clearTimeout(timer);
      el('end').disabled = true;
      try {
        const r = await fetch('/phone/end', {method: 'POST', credentials: 'same-origin', headers: {'X-Meter-Dashboard': '1'}});
        if (!r.ok && r.status !== 403) throw Error();
        expired();
        el('end').hidden = true;
        message('Phone access ended.');
      } catch { el('end').disabled = false; message('Could not end access. Tap End phone access to retry.'); }
    };
  });
})();
