import { AppServerClient } from "./app-server-client.mjs";
import { readUsage } from "./read-usage.mjs";
import { resolveCodexCommand } from "./resolve-codex.mjs";

const client = new AppServerClient({ command: await resolveCodexCommand() });

try {
  await client.start();
  const normalized = await readUsage(client);

  if (normalized.account?.type !== "chatgpt") {
    process.stderr.write("Sign in to Codex with your ChatGPT account on this computer first.\n");
    process.exitCode = 2;
  } else if (!normalized.preferred?.primary && !normalized.preferred?.secondary) {
    process.stderr.write("No usable quota window was returned.\n");
    process.exitCode = 3;
  } else {
    // The owner needs percentages and reset times, not identity or the raw RPC payload.
    const { primary, secondary } = normalized.preferred;
    process.stdout.write(`${JSON.stringify({ capturedAt: normalized.capturedAt, primary, secondary }, null, 2)}\n`);
  }
} catch (error) {
  if (error.code === -32600 && /authentication required/i.test(error.message)) {
    process.stderr.write("Sign in to Codex with your ChatGPT account on this computer first.\n");
    process.exitCode = 2;
  } else {
    process.stderr.write("Quota read failed. Check the Codex runtime, sign-in and network connection.\n");
    process.exitCode = 1;
  }
} finally {
  await client.stop();
}
