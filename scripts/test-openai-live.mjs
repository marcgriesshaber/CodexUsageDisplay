// Owner-operated, temporary Codex CLI profile. No agent, inference or firmware flash.
import { mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { spawnSync } from 'node:child_process';
import { resolveCodexCommand } from '../src/resolve-codex.mjs';

const check = process.argv[2] === '--check';
if ((process.argv.length !== 2 && !(check && process.argv.length === 3)) || (!check && !process.stdin.isTTY)) {
  console.error('Run in your own interactive terminal: node scripts/test-openai-live.mjs [--check]'); process.exit(1);
}
const exe = await resolveCodexCommand();
const home = mkdtempSync(path.join(tmpdir(), 'codex-meter-login-'));
const env = { CODEX_HOME: home, CODEX_EXECUTABLE: exe };
for (const k of ['PATH','Path','SystemRoot','WINDIR','TEMP','TMP','TMPDIR','HOME','USERPROFILE','LOCALAPPDATA','APPDATA','LANG','TERM','PATHEXT']) if (process.env[k]) env[k] = process.env[k];
const cfg = ['-c', 'cli_auth_credentials_store="file"'];
const cli = (...args) => spawnSync(exe, [...cfg, ...args], {env, cwd: home, stdio:'inherit'}).status;
let attempted = false;
try {
  if (!check) {
    console.error('Local PC account test, NOT ESP32 login. Enter the code only on the official page shown by Codex. Do not share it.');
    attempted = true;
    if (cli('login','--device-auth') !== 0) throw Error('Login cancelled or unavailable.');
  }
  const probe = fileURLToPath(new URL('../src/probe-usage.mjs', import.meta.url));
  const r = spawnSync(process.execPath,[probe],{env,cwd:home,encoding:'utf8',timeout:60000});
  if (check) {
    if (r.status !== 2 || !r.stderr.includes('Sign in to Codex')) throw Error('Unexpected result checking the empty profile.');
    console.log('PASS: official runtime responded; empty profile cannot read quota. No live account tested.');
  } else {
    if (r.status !== 0) throw Error('No live quota available.');
    process.stdout.write(r.stdout);
  }
} catch(e) {console.error(e.message); process.exitCode=1;}
finally { try { if (attempted) cli('logout'); } finally { rmSync(home,{recursive:true,force:true}); } }
