import { existsSync, renameSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

export function activateInstall() {
  const root = fileURLToPath(new URL('../', import.meta.url));
  const pending = path.join(root, '.pending-install.json');
  if (!existsSync(pending)) return; // Source setup or an already managed service.
  // The native manager may retain this path even when registration reports an error.
  renameSync(pending, path.join(root, '.starting-install.json'));
}