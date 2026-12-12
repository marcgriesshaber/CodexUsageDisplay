(() => {
  const form = document.getElementById('pin-form');
  const pin = document.getElementById('pin');
  const claim = document.getElementById('claim');
  const feedback = document.getElementById('feedback');
  const remember = document.getElementById('remember');
  const continueSettings = document.getElementById('continue-settings');
  async function request(url, body) {
    const controller = new AbortController();
    const timer = setTimeout(() => controller.abort(), 10000);
    try {
      const headers = {'X-Meter-Dashboard': '1'};
      if (body !== undefined) headers['Content-Type'] = 'text/plain';
      return await fetch(url, {
        method: 'POST', credentials: 'same-origin', cache: 'no-store',
        referrerPolicy: 'same-origin', signal: controller.signal, headers, body
      });
    } finally {
      clearTimeout(timer);
    }
  }
  // Wait for resume before accepting a PIN, so the two requests cannot race.
  let submitting = true;
  claim.disabled = true;
  (async () => {
    try {
      const response = await request('/phone/resume');
      if (response.status === 200) {
        location.replace('/phone/settings');
        return;
      }
    } catch {
      // A fresh PIN login is still available when resume cannot complete.
    }
    submitting = false;
    claim.disabled = false;
  })();
  form.addEventListener('submit', async event => {
    event.preventDefault();
    if (submitting || !/^[0-9]{4}$/.test(pin.value)) return;
    submitting = true;
    claim.disabled = true;
    const shouldRemember = remember.checked;
    const body = pin.value;
    pin.value = '';
    try {
      const response = await request('/phone/claim', body);
      if (response.status === 200) {
        if (shouldRemember) {
          let saved = false;
          try {
            saved = (await request('/phone/remember')).status === 200;
          } catch {
            // The PIN session remains usable if remembering fails.
          }
          if (!saved) {
            feedback.textContent = 'Connected, but this device could not be remembered. You can continue to settings for this session.';
            form.hidden = true;
            continueSettings.hidden = false;
            return;
          }
        }
        location.replace('/phone/settings');
        return;
      }
      feedback.textContent = 'Could not connect. Retry the PIN or reopen Phone settings on the display.';
    } catch {
      feedback.textContent = 'Cannot reach the display. Retry or reopen Phone settings on the display.';
    }
    submitting = false;
    claim.disabled = false;
    pin.focus();
  });
})();
