function normalizeWindow(window) {
  if (!window) return null;
  const { usedPercent, windowDurationMins, resetsAt } = window;
  // null is unknown, never 0% consumed (Number(null) would invent 100% left).
  if (!Number.isFinite(usedPercent) || usedPercent < 0 || usedPercent > 100) return null;

  return {
    usedPercent,
    remainingPercent: 100 - usedPercent,
    windowDurationMins: Number.isSafeInteger(windowDurationMins) && windowDurationMins > 0
      ? windowDurationMins
      : null,
    resetsAt: Number.isSafeInteger(resetsAt) && resetsAt > 0 ? resetsAt : null,
  };
}

function normalizeSnapshot(snapshot) {
  if (!snapshot) return null;
  return {
    limitId: snapshot.limitId ?? null,
    limitName: snapshot.limitName ?? null,
    planType: snapshot.planType ?? null,
    primary: normalizeWindow(snapshot.primary),
    secondary: normalizeWindow(snapshot.secondary),
    credits: snapshot.credits
      ? {
          hasCredits: Boolean(snapshot.credits.hasCredits),
          unlimited: Boolean(snapshot.credits.unlimited),
          balance: snapshot.credits.balance ?? null,
        }
      : null,
    rateLimitReachedType: snapshot.rateLimitReachedType ?? null,
  };
}

export const MAX_ACCOUNT_EMAIL_BYTES = 254;

export function normalizeAccountEmail(email) {
  if (typeof email !== "string") return null;
  if (/[\u0000-\u001f\u007f]/.test(email)) return null;
  const normalized = email.trim();
  const separator = normalized.indexOf("@");
  if (
    separator <= 0 ||
    separator !== normalized.lastIndexOf("@") ||
    separator === normalized.length - 1 ||
    !/^[\x21-\x7e]+$/.test(normalized) ||
    Buffer.byteLength(normalized, "utf8") > MAX_ACCOUNT_EMAIL_BYTES
  ) {
    return null;
  }
  return normalized;
}

export function normalizeAccount(accountResult) {
  const account = accountResult?.account ?? accountResult;
  if (!account) return null;
  const email = normalizeAccountEmail(account.email);
  return {
    type: account.type ?? null,
    planType: account.planType ?? null,
    emailPresent: Boolean(email ?? account.emailPresent),
    // account/read is the only source trusted for the automatic identity.
    // Copy the validated email explicitly and ignore every other upstream
    // field so credentials and an unexpected raw label cannot cross the API.
    email,
    label: email,
  };
}

export function normalizeUsageWithAccount(account, rateLimitResult) {
  const buckets = {};
  for (const [id, snapshot] of Object.entries(
    rateLimitResult?.rateLimitsByLimitId ?? {},
  )) {
    buckets[id] = normalizeSnapshot(snapshot);
  }

  const preferred = normalizeSnapshot(rateLimitResult?.rateLimits);
  if (preferred?.limitId && !buckets[preferred.limitId]) {
    buckets[preferred.limitId] = preferred;
  }

  return {
    schemaVersion: 1,
    capturedAt: new Date().toISOString(),
    account,
    preferred,
    buckets,
    resetCredits: rateLimitResult?.rateLimitResetCredits ?? null,
  };
}

export function normalizeUsage(accountResult, rateLimitResult) {
  return normalizeUsageWithAccount(normalizeAccount(accountResult), rateLimitResult);
}
