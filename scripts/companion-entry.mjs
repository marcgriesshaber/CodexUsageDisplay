// Keep the service definition and Claude's command unchanged across slot switches.
import { existsSync, readFileSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

let root = fileURLToPath(new URL('../', import.meta.url));
if (existsSync(path.join(root, '.managed'))) {
  const home = path.dirname(path.resolve(root));
  const current = path.join(home, 'current.json');
  const state = JSON.parse(readFileSync(existsSync(current) ? current : path.join(root, '.starting-install.json'), 'utf8'));
  const active = Date.now() < state.trial?.until * 1000 ? state.trial : state;
  if (!/^slot-[a-zA-Z0-9_~-]+$/.test(active.slot)) throw new Error('Invalid runtime slot');
  root = path.join(home, active.slot);
  process.env.METER_COMPANION_RELEASE = active.tag;
}
const hook = path.basename(process.argv[1]) === 'statusline.cjs';
process.argv[1] = path.join(root, hook ? 'scripts/claude-statusline.mjs' : 'src/daemon.mjs');
await import(pathToFileURL(process.argv[1]).href);