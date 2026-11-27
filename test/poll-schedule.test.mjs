import assert from "node:assert/strict";
import test from "node:test";

import {
  DEFAULT_POLL_INTERVAL_MS,
  FAILURE_BACKOFF_CAP_MS,
  MAX_POLL_INTERVAL_MS,
  failurePollDelayMs,
  nextPollSchedule,
  successPollDelayMs,
  validatePollInterval,
} from "../src/poll-schedule.mjs";

test("uses the requested one-minute default", () => {
  assert.equal(DEFAULT_POLL_INTERVAL_MS, 60_000);
});

test("successful polls use only a bounded positive jitter", () => {
  assert.equal(successPollDelayMs(60_000, () => 0), 60_000);
  assert.equal(successPollDelayMs(60_000, () => 1), 65_000);
  assert.equal(successPollDelayMs(90_000, () => 0.5), 92_500);
});

test("consecutive failures back off 2x, 4x, 8x and cap at 15 minutes", () => {
  assert.equal(failurePollDelayMs(60_000, 1), 120_000);
  assert.equal(failurePollDelayMs(60_000, 2), 240_000);
  assert.equal(failurePollDelayMs(60_000, 3), 480_000);
  assert.equal(failurePollDelayMs(60_000, 4), FAILURE_BACKOFF_CAP_MS);
  assert.equal(failurePollDelayMs(60_000, 99), FAILURE_BACKOFF_CAP_MS);
});

test("nextPollAt reflects the exact chosen delay", () => {
  assert.deepEqual(
    nextPollSchedule({
      baseIntervalMs: 60_000,
      succeeded: false,
      consecutiveFailures: 2,
      nowMs: Date.parse("2026-08-01T00:00:00.000Z"),
    }),
    {
      delayMs: 240_000,
      nextPollAt: "2026-08-01T00:04:00.000Z",
    },
  );
});

test("accepts only safe integer intervals from one minute through one day", () => {
  assert.equal(validatePollInterval(60_000), 60_000);
  assert.equal(validatePollInterval(MAX_POLL_INTERVAL_MS), MAX_POLL_INTERVAL_MS);
  for (const invalid of [
    59_999,
    60_000.5,
    MAX_POLL_INTERVAL_MS + 1,
    Number.POSITIVE_INFINITY,
    Number.NaN,
  ]) {
    assert.throws(() => validatePollInterval(invalid), /integer from 60000/);
  }
});

test("rejects invalid failure counters and jitter sources", () => {
  assert.throws(() => failurePollDelayMs(60_000, 0), /positive integer/);
  assert.throws(() => successPollDelayMs(60_000, () => 1.1), /0 to 1/);
});
