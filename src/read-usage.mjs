import {
  normalizeAccount,
  normalizeUsageWithAccount,
} from "./normalize-usage.mjs";

export async function readUsage(client, { account = null, verifyOwner = false, observeOwner } = {}) {
  // Identity is read with refreshToken:false. The scheduler normally performs
  // this check whenever an account is due so a keyring-backed account switch is
  // reflected without forcing a token refresh; callers may still pass an
  // already-sanitized identity for narrowly-scoped probes/tests.
  const normalizedAccount = account ?? normalizeAccount(
    await client.request("account/read", { refreshToken: false }),
  );
  observeOwner?.(normalizedAccount);
  const rateLimits = await client.request("account/rateLimits/read");
  if (verifyOwner) {
    const after = normalizeAccount(await client.request('account/read', {refreshToken:false}));
    if (!after?.email || after.type !== 'chatgpt' || after.email !== normalizedAccount?.email || after.type !== normalizedAccount.type) throw new Error('Unverified Codex owner');
  }

  return normalizeUsageWithAccount(normalizedAccount, rateLimits);
}
