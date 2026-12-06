import { recordQuota } from '../src/claude-usage.mjs';

// No transcript, paths, account metadata or raw diagnostics leave this process.
try {
  const chunks = [];
  let bytes = 0;
  for await (const chunk of process.stdin) {
    bytes += chunk.length;
    if (bytes > 1024 * 1024) throw new Error();
    chunks.push(chunk);
  }
  await recordQuota(JSON.parse(Buffer.concat(chunks).toString('utf8')));
} catch { process.exitCode = 1; }