import { AppServerClient } from "./app-server-client.mjs";
import { readUsage } from "./read-usage.mjs";
import { resolveCodexCommand } from "./resolve-codex.mjs";

const client = new AppServerClient({ command: await resolveCodexCommand() });

try {
  await client.start();
  const normalized = await readUsage(client);

  process.stdout.write(`${JSON.stringify(normalized, null, 2)}\n`);

  if (normalized.account?.type !== "chatgpt") {
    process.exitCode = 2;
  } else if (!normalized.preferred?.primary && !normalized.preferred?.secondary) {
    process.exitCode = 3;
  }
} catch (error) {
  process.stderr.write(`Probe failed: ${error.message}\n`);
  if (client.stderr.length) {
    process.stderr.write(`${client.stderr.join("\n")}\n`);
  }
  process.exitCode = 1;
} finally {
  await client.stop();
}
