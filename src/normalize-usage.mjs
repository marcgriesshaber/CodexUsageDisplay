function normalizeWindow(window) {
  if (!window) return null;
  const usedPercent = Number(window.usedPercent);
  const windowDurationMins = Number(window.windowDurationMins);
  const resetsAt = Number(window.resetsAt);

  return {
    usedPercent: Number.isFinite(usedPercent) ? usedPercent : null,
    remainingPercent: Number.isFinite(usedPercent)
      ? Math.max(0, 100 - usedPercent)
      : null,
    windowDurationMins: Number.isFinite(windowDurationMins)
      ? windowDurationMins
      : null,
    resetsAt: Number.isFinite(resetsAt) ? resetsAt : null,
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

export function normalizeUsage(accountResult, rateLimitResult) {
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
    account: accountResult?.account
      ? {
          type: accountResult.account.type ?? null,
          planType: accountResult.account.planType ?? null,
          emailPresent: Boolean(accountResult.account.email),
        }
      : null,
    preferred,
    buckets,
    resetCredits: rateLimitResult?.rateLimitResetCredits ?? null,
  };
}
