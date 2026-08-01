import assert from "node:assert/strict";
import test from "node:test";

import { normalizeUsage } from "../src/normalize-usage.mjs";

test("normalizes a Pro account with primary and secondary windows", () => {
  const result = normalizeUsage(
    {
      account: {
        type: "chatgpt",
        planType: "pro",
        email: "user@example.com",
      },
    },
    {
      rateLimits: {
        limitId: "codex",
        planType: "pro",
        primary: {
          usedPercent: 25,
          windowDurationMins: 300,
          resetsAt: 1_800_000_000,
        },
        secondary: {
          usedPercent: 40,
          windowDurationMins: 10_080,
          resetsAt: 1_800_086_400,
        },
        credits: {
          hasCredits: true,
          unlimited: false,
          balance: "12.50",
        },
      },
      rateLimitsByLimitId: null,
      rateLimitResetCredits: null,
    },
  );

  assert.equal(result.account.planType, "pro");
  assert.equal(result.account.emailPresent, true);
  assert.equal("email" in result.account, false);
  assert.equal(result.preferred.primary.remainingPercent, 75);
  assert.equal(result.preferred.secondary.remainingPercent, 60);
  assert.equal(result.buckets.codex.credits.balance, "12.50");
});
