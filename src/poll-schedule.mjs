export const DEFAULT_POLL_INTERVAL_MS = 60_000;
export const MIN_POLL_INTERVAL_MS = 60_000;
export const MAX_POLL_INTERVAL_MS = 24 * 60 * 60_000;
export const SUCCESS_JITTER_MAX_MS = 5_000;
export const FAILURE_BACKOFF_CAP_MS = 15 * 60_000;

export function validatePollInterval(value) {
  if (
    !Number.isSafeInteger(value) ||
    value < MIN_POLL_INTERVAL_MS ||
    value > MAX_POLL_INTERVAL_MS
  ) {
    throw new Error(
      `Polling interval must be an integer from ${MIN_POLL_INTERVAL_MS} to ${MAX_POLL_INTERVAL_MS} ms`,
    );
  }
  return value;
}

export function successPollDelayMs(
  baseIntervalMs,
  random = Math.random,
) {
  validatePollInterval(baseIntervalMs);
  const sample = Number(random());
  if (!Number.isFinite(sample) || sample < 0 || sample > 1) {
    throw new Error("Polling jitter source must return a number from 0 to 1");
  }
  const jitter = Math.min(
    SUCCESS_JITTER_MAX_MS,
    Math.floor(sample * (SUCCESS_JITTER_MAX_MS + 1)),
  );
  return baseIntervalMs + jitter;
}

export function failurePollDelayMs(baseIntervalMs, consecutiveFailures) {
  validatePollInterval(baseIntervalMs);
  if (!Number.isSafeInteger(consecutiveFailures) || consecutiveFailures < 1) {
    throw new Error("Consecutive failures must be a positive integer");
  }
  const cap = Math.max(baseIntervalMs, FAILURE_BACKOFF_CAP_MS);
  if (baseIntervalMs >= cap) {
    return cap;
  }
  const exponent = Math.min(consecutiveFailures, 30);
  return Math.min(baseIntervalMs * 2 ** exponent, cap);
}

export function nextPollSchedule({
  baseIntervalMs,
  succeeded,
  consecutiveFailures,
  nowMs = Date.now(),
  random = Math.random,
}) {
  const delayMs = succeeded
    ? successPollDelayMs(baseIntervalMs, random)
    : failurePollDelayMs(baseIntervalMs, consecutiveFailures);
  return {
    delayMs,
    nextPollAt: new Date(nowMs + delayMs).toISOString(),
  };
}
