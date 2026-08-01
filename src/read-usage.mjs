import { normalizeUsage } from "./normalize-usage.mjs";

export async function readUsage(client) {
  // Routine metering must not proactively refresh OAuth on every poll. The
  // app-server can use the currently stored account state for this read.
  const account = await client.request("account/read", { refreshToken: false });
  const rateLimits = await client.request("account/rateLimits/read");

  return normalizeUsage(account, rateLimits);
}
