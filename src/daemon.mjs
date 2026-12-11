// An older installed entry can load this launcher without changing its native definition or hook.
import { mkdirSync, readFileSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

// The Windows SCM host runs Node as the signed-in (non-elevated) owner.
// Load only the paths explicitly resolved during installation, never setup's full environment.
let serviceLog;
if (process.platform === 'win32' && process.argv[2] === '--windows-service') {
  const config = JSON.parse(readFileSync(process.argv[3], 'utf8'));
  serviceLog = path.join(path.dirname(process.argv[3]), 'service.log');
  for (const key of Object.keys(process.env)) {
    if (/^(OPENAI_|CODEX_|METER_|CLAUDE_|ANTHROPIC_|NODE_OPTIONS$|NODE_PATH$)/i.test(key) && key !== 'METER_COMPANION_RELEASE') delete process.env[key];
  }
  for (const key of ['CODEX_EXECUTABLE', 'CLAUDE_EXECUTABLE', 'CODEX_HOME', 'METER_STATE_DIR', 'METER_ACCOUNTS_DIR']) {
    if (path.isAbsolute(config[key] ?? '')) process.env[key] = config[key];
  }
  process.env.METER_NATIVE_WINDOWS_SERVICE = '1';
  process.argv.splice(2, 2);
} else if (process.platform === 'darwin' && path.isAbsolute(process.env.METER_STATE_DIR ?? '')) {
  // launchd discards stdout/stderr of the LaunchAgent; keep supervisor and update output.
  mkdirSync(process.env.METER_STATE_DIR, { recursive: true, mode: 0o700 });
  serviceLog = path.join(process.env.METER_STATE_DIR, 'service.log');
}

const home = fileURLToPath(new URL('../../', import.meta.url));
let python;
if (process.env.METER_COMPANION_RELEASE && !process.send) {
  try {
    const state = JSON.parse(readFileSync(path.join(home, 'current.json'), 'utf8'));
    python = state.python ?? (state.trial?.tag === process.env.METER_COMPANION_RELEASE ? state.trial?.python : undefined);
  }
  catch (error) {
    if (error.code !== 'ENOENT') throw error;
    python = JSON.parse(readFileSync(new URL('../.starting-install.json', import.meta.url), 'utf8')).python;
  }
}
if (typeof python === 'string' && path.isAbsolute(python)) {
  const { supervise } = await import('../scripts/companion-supervisor.mjs');
  await supervise(home, python, serviceLog);
} else {
  await import('./daemon-worker.mjs');
}
