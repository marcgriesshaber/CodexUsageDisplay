import assert from "node:assert/strict";
import test from "node:test";

import { toDevicePayload } from "../src/device-payload.mjs";

test("builds a compact ESP32 payload without account identity", () => {
  const result = toDevicePayload(
    {
      capturedAt: "2026-07-29T00:00:00.000Z",
      account: { type: "chatgpt", planType: "pro", emailPresent: true },
      preferred: {
        limitId: "codex",
        limitName: null,
        primary: {
          usedPercent: 31,
          remainingPercent: 69,
          windowDurationMins: 10_080,
          resetsAt: 1_785_813_196,
        },
        secondary: null,
      },
      buckets: {},
    },
    {
      status: "ok",
      nextPollAt: "2026-07-29T00:01:00.000Z",
    },
    Date.parse("2026-07-29T00:00:00.000Z"),
  );

  assert.equal(result.v, 1);
  assert.equal(result.plan, "pro");
  assert.equal(result.planLabel, "PRO");
  assert.equal(result.preferred.primary.remaining, 69);
  assert.equal(result.preferred.primary.resetsIn, 529_996);
  assert.equal(result.nextPollIn, 60);
  assert.equal("account" in result, false);
});

test("adds only an explicit validated plan label and keeps canonical plan", () => {
  const result = toDevicePayload(
    {
      capturedAt: "2026-07-29T00:00:00.000Z",
      account: { type: "chatgpt", planType: "pro", emailPresent: true },
      preferred: null,
      buckets: {},
    },
    { status: "ok", nextPollAt: null },
    Date.parse("2026-07-29T00:00:00.000Z"),
    { planLabel: "Pro 20x" },
  );

  assert.equal(result.plan, "pro");
  assert.equal(result.planLabel, "PRO 20X");
});

test("keeps an existing snapshot live while its next poll is in flight", () => {
  const result = toDevicePayload(
    {
      capturedAt: "2026-07-29T00:00:00.000Z",
      account: { type: "chatgpt", planType: "pro" },
      preferred: null,
      buckets: {},
    },
    { status: "refreshing", nextPollAt: null },
    Date.parse("2026-07-29T00:00:30.000Z"),
  );

  assert.equal(result.status, "ok");
});
