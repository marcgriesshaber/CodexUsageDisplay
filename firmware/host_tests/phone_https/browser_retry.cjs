// Execute production JS with synthetic DOM; no browser storage or external traffic.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const path = require('node:path');
const script = fs.readFileSync(path.join(__dirname, '../../../public/phone.js'), 'utf8');
async function scenario({resume = 403, remember = false, rememberResult = 200} = {}) {
  const elements = Object.fromEntries(['pin-form', 'pin', 'claim', 'feedback', 'remember', 'continue-settings'].map(id => [id, {
    value: '', disabled: false, checked: false, hidden: id === 'continue-settings', focus() {},
    addEventListener(name, fn) { assert.equal(name, 'submit'); this.submit = fn; }
  }]));
  const calls = [];
  let destination;
  vm.runInNewContext(script, {
    AbortController, setTimeout, clearTimeout,
    document: {getElementById: id => elements[id]},
    location: {replace: value => { destination = value; }},
    fetch: async (url, options) => {
      assert.equal(options.method, 'POST');
      assert.equal(options.referrerPolicy, 'same-origin');
      assert.ok(options.signal instanceof AbortSignal);
      assert.equal(options.credentials, 'same-origin');
      assert.equal(options.cache, 'no-store');
      assert.equal(options.headers['X-Meter-Dashboard'], '1');
      calls.push([url, options.body]);
      if (url === '/phone/resume') return {status: resume};
      if (url === '/phone/remember') {
        assert.equal(options.body, undefined);
        if (rememberResult === 'network') throw new Error('synthetic offline');
        return {status: rememberResult};
      }
      assert.equal(url, '/phone/claim');
      assert.equal(options.headers['Content-Type'], 'text/plain');
      return {status: options.body === '0042' ? 200 : 403};
    }
  });
  await new Promise(resolve => setImmediate(resolve));
  assert.equal(elements.remember.checked, false);
  if (resume === 200) {
    assert.equal(destination, '/phone/settings');
    assert.deepEqual(calls, [['/phone/resume', undefined]]);
    return;
  }
  elements.remember.checked = remember;
  for (let i = 0; i < 4; i++) {
    elements.pin.value = '0043';
    await elements['pin-form'].submit({preventDefault() {}});
    assert.equal(elements.claim.disabled, false);
    assert.equal(elements.pin.value, '');
    assert.equal(destination, undefined);
  }
  // Model the owner physically reopening the grant before a successful retry.
  elements.pin.value = '0042';
  await elements['pin-form'].submit({preventDefault() {}});
  assert.deepEqual(calls.filter(([url]) => url === '/phone/claim').map(([, body]) => body), ['0043', '0043', '0043', '0043', '0042']);
  assert.equal(calls.filter(([url]) => url === '/phone/remember').length, remember ? 1 : 0);
  if (remember && rememberResult !== 200) {
    assert.equal(destination, undefined);
    assert.equal(elements['continue-settings'].hidden, false);
    assert.equal(elements['pin-form'].hidden, true);
    assert.match(elements.feedback.textContent, /could not be remembered/);
  } else assert.equal(destination, '/phone/settings');
}
(async () => {
  await scenario();
  await scenario({remember: true});
  await scenario({resume: 200});
  await scenario({remember: true, rememberResult: 403});
  await scenario({remember: true, rememberResult: 'network'});
  console.log('PASS: default-off, opt-in, resume, remember failures, wrong PIN retry and leading zeroes.');
})().catch(error => { console.error(error); process.exitCode = 1; });
