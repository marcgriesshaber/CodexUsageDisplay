(() => {
  const form = document.getElementById('pin-form');
  const pin = document.getElementById('pin');
  const claim = document.getElementById('claim');
  const feedback = document.getElementById('feedback');
  const remember = document.getElementById('remember');
  const continueSettings = document.getElementById('continue-settings');
  const request = url => fetch(url, {
    method: 'POST', credentials: 'same-origin', cache: 'no-store',
    headers: {'X-Meter-Dashboard': '1'}
  });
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
      const response = await fetch('/phone/claim', {
        method: 'POST', credentials: 'same-origin', cache: 'no-store',
        headers: {'X-Meter-Dashboard': '1', 'Content-Type': 'text/plain'}, body
      });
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
