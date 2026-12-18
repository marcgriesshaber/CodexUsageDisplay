import test from 'node:test';
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

// Existing real-crypto synthetic fixtures, limited to tests requiring no socket,
// service manager, owner directory, credentials, or account access.
test('isolated signed installer regression: signing epochs and supply-chain rejection', (t) => {
  const root = fileURLToPath(new URL('../', import.meta.url));
  const result = spawnSync(process.platform === 'win32' ? 'python' : 'python3', [
    'test/companion-update-test.py',
    'CompanionTest.test_release_signing_epochs_have_no_signature_fallback',
    'CompanionTest.test_supply_chain_failures_never_install',
  ], { cwd: root, encoding: 'utf8', timeout: 60_000,
    env: { ...process.env, PYTHONDONTWRITEBYTECODE: '1' } });
  if (result.error?.code === 'EPERM') {
    t.skip('Sandbox denies child-process execution; run the two Python fixture tests directly.');
    return;
  }
  assert.ifError(result.error);
  assert.equal(result.status, 0, `${result.stdout}\n${result.stderr}`);
  assert.match(result.stderr, /Ran 2 tests/);
});
