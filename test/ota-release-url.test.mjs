import { test } from 'node:test';
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import { mkdtempSync, writeFileSync, rmSync } from 'node:fs';
import { join, delimiter } from 'node:path';
import { tmpdir } from 'node:os';

test('OTA release URL accepts only the resolved public target; never follows aliases or accepts paths', {skip: process.platform === 'win32'}, t => {
  const d = mkdtempSync(join(tmpdir(), 'ota-url-'));
  t.after(() => rmSync(d, {recursive:true, force:true}));
  writeFileSync(join(d, 'gh'), '#!/bin/sh\nprintf "%s" "$RESOLVED"\n', { mode: 0o700 });
  const run = (target, result) => spawnSync('bash', ['scripts/ota-release-url.sh', target], {encoding:'utf8', env:{...process.env, PATH:d+delimiter+process.env.PATH, RESOLVED:result}});
  const ok = run('Owner/Assets', 'Owner/Assets');
  assert.equal(ok.status, 0);
  const primary = 'marcgriesshaber/Glancivo', legacy = 'marcgriesshaber/CodexUsageDisplay';
  assert.equal(run(primary, primary).stdout.trim(), `https://github.com/${primary}/releases/latest/download`);
  assert.notEqual(run(legacy, legacy).status, 0);
  assert.equal(ok.stdout.trim(), 'https://github.com/Owner/Assets/releases/latest/download');
  for (const [target, result] of [['Owner/Private',''], ['Old/Name','New/Name'], ['Owner/..','Owner/..'], ['Owner/repo/path','Owner/repo/path']]) {
    const r = run(target, result); assert.notEqual(r.status, 0); assert.equal(r.stdout, '');
  }
});
