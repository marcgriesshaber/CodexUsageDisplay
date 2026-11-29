import assert from "node:assert/strict";
import test from "node:test";

import {
  MAX_ACCOUNT_EMAIL_BYTES,
  normalizeAccount,
  normalizeAccountEmail,
  normalizeUsage,
} from "../src/normalize-usage.mjs";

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
  assert.equal(result.account.email, "user@example.com");
  assert.equal(result.account.label, "user@example.com");
  assert.equal(result.preferred.primary.remainingPercent, 75);
  assert.equal(result.preferred.secondary.remainingPercent, 60);
  assert.equal(result.buckets.codex.credits.balance, "12.50");
});

test("unknown or malformed quota is not full, and a real zero is preserved", () => {
  const window = (usedPercent) => normalizeUsage(null, { rateLimits: {
    primary: { usedPercent, windowDurationMins: null, resetsAt: null },
  } }).preferred.primary;
  for (const bad of [null, undefined, '', '50', false, -1, 101]) assert.equal(window(bad), null);
  assert.deepEqual(window(0), { usedPercent: 0, remainingPercent: 100, windowDurationMins: null, resetsAt: null });
  assert.equal(window(100).remainingPercent, 0);
});

test("keeps the full account/read email but does not trust other identity fields", () => {
  const result = normalizeUsage(
    {
      account: {
        type: "chatgpt",
        planType: "pro",
        email: "safe@example.com",
        label: "unmasked@example.com",
        accessToken: "access-secret",
        refreshToken: "refresh-secret",
        apiKey: "api-secret",
        credentials: { password: "password-secret" },
      },
    },
    { rateLimits: null },
  );

  assert.equal(result.account.email, "safe@example.com");
  assert.equal(result.account.label, "safe@example.com");
  const encoded = JSON.stringify(result);
  for (const secret of [
    "unmasked@example.com",
    "access-secret",
    "refresh-secret",
    "api-secret",
    "password-secret",
  ]) {
    assert.equal(encoded.includes(secret), false);
  }
});

test("accepts a complete trimmed ASCII email without truncating it", () => {
  const email = "User.Name+meter@example.com";
  assert.equal(normalizeAccountEmail(`  ${email}  `), email);

  const maximumEmail = `${"a".repeat(64)}@${"b".repeat(63)}.${"c".repeat(63)}.${"d".repeat(61)}`;
  assert.equal(Buffer.byteLength(maximumEmail, "utf8"), MAX_ACCOUNT_EMAIL_BYTES);
  assert.equal(normalizeAccountEmail(maximumEmail), maximumEmail);
  assert.equal(normalizeAccountEmail(`${maximumEmail}x`), null);
});

test("rejects unsafe or overlong email identity values", () => {
  const overlong = `${"a".repeat(MAX_ACCOUNT_EMAIL_BYTES)}@example.com`;
  for (const email of [
    "missing-domain@",
    "two@@example.com",
    "space in@example.com",
    "用户@example.com",
    "line@example.com\n",
    overlong,
  ]) {
    const result = normalizeAccount({ account: { email } });
    assert.equal(result.email, null);
    assert.equal(result.label, null);
  }
});
