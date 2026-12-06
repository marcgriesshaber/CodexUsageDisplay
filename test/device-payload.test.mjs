import assert from "node:assert/strict";
import test from "node:test";

import {
  MAX_DEVICE_ACCOUNT_LABEL_BYTES,
  MAX_DEVICE_PAYLOAD_BYTES,
  toDevicePayload,
} from "../src/device-payload.mjs";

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

test("keeps a discovered account list deliverable before quota data exists", () => {
  const result = toDevicePayload(
    null,
    {
      status: "error",
      lastPollAt: "2026-07-29T00:00:00.000Z",
      nextPollAt: null,
    },
    Date.parse("2026-07-29T00:00:30.000Z"),
    {
      accounts: [{
        id: "work",
        label: "WORK",
        status: "error",
        usage: null,
      }],
    },
  );

  assert.equal(result.capturedAt, 1_785_283_200);
  assert.equal(result.preferred, null);
  assert.deepEqual(result.accounts.map(({ id, label }) => ({ id, label })), [
    { id: "work", label: "WORK" },
  ]);
});

test("adds compact multi-account data without changing the v1 compatibility mirror", () => {
  const usage = {
    capturedAt: "2026-07-29T00:00:00.000Z",
    account: {
      id: "personal",
      email: "user@example.com",
      label: "user@example.com",
      type: "chatgpt",
      planType: "pro",
      planLabel: "PRO 20X",
      accessToken: "usage-access-secret",
    },
    preferred: {
      limitId: "codex",
      primary: {
        usedPercent: 8,
        remainingPercent: 92,
        windowDurationMins: 300,
        resetsAt: 1_800_000_000,
      },
      secondary: null,
    },
    buckets: {},
  };
  const result = toDevicePayload(
    usage,
    { status: "ok", nextPollAt: null },
    Date.parse("2026-07-29T00:00:00.000Z"),
    {
      planLabel: "PRO",
      accounts: [{
        id: "personal",
        label: "user@example.com",
        status: "ok",
        usage,
        refreshToken: "record-refresh-secret",
      }],
    },
  );

  assert.equal(result.v, 1);
  assert.equal(result.planLabel, "PRO 20X");
  assert.equal(result.preferred.primary.remaining, 92);
  assert.deepEqual(result.accounts.map(({ id, label, planLabel }) => ({
    id,
    label,
    planLabel,
  })), [{
    id: "personal",
    label: "user@example.com",
    planLabel: "PRO 20X",
  }]);
  const encoded = JSON.stringify(result);
  assert.equal(encoded.includes("user@example.com"), true);
  assert.equal(encoded.includes("usage-access-secret"), false);
  assert.equal(encoded.includes("record-refresh-secret"), false);
});

test("uses the newest account or registry poll as the transport generation", () => {
  const first = {
    capturedAt: "2026-07-29T00:00:00.000Z",
    account: { planType: "pro" },
    preferred: {
      limitId: "codex",
      primary: {
        usedPercent: 10,
        remainingPercent: 90,
        windowDurationMins: 300,
        resetsAt: 1_800_000_000,
      },
      secondary: null,
    },
    buckets: {},
  };
  const second = {
    ...first,
    capturedAt: "2026-07-29T00:01:00.000Z",
  };
  const result = toDevicePayload(
    first,
    {
      status: "ok",
      lastPollAt: "2026-07-29T00:02:00.000Z",
      nextPollAt: null,
    },
    Date.parse("2026-07-29T00:02:01.000Z"),
    {
      accounts: [
        { id: "first", label: "FIRST", status: "ok", usage: first },
        { id: "second", label: "SECOND", status: "ok", usage: second },
      ],
    },
  );

  assert.equal(result.preferred.primary.remaining, 90);
  assert.equal(result.capturedAt, 1_785_283_320);
  assert.equal(result.accounts[1].capturedAt, 1_785_283_260);
});

test("bounds upstream buckets to the fields and first extra rendered by firmware", () => {
  const usage = {
    capturedAt: "2026-07-29T00:00:00.000Z",
    account: { planType: "pro" },
    preferred: null,
    buckets: {
      missing: null,
      ...Object.fromEntries(Array.from({ length: 50 }, (_, index) => [
      `bucket-${index}`,
      {
        limitId: `bucket-${index}`,
        limitName: "x".repeat(100),
        primary: null,
        secondary: null,
      },
      ])),
    },
  };
  const payload = toDevicePayload(
    usage,
    { status: "ok", nextPollAt: null },
    Date.parse("2026-07-29T00:00:00.000Z"),
    {
      accounts: [{ id: "one", label: "One", status: "ok", usage }],
    },
  );

  assert.equal(payload.extras.length, 1);
  assert.equal(payload.accounts[0].extras.length, 1);
  assert.equal(Buffer.byteLength(payload.extras[0].name, "utf8"), 39);
});

test("enforces the shared BLE JSON byte budget for out-of-contract input", () => {
  assert.throws(
    () => toDevicePayload(
      null,
      { status: "starting", nextPollAt: null },
      Date.parse("2026-07-29T00:00:00.000Z"),
      {
        accounts: Array.from({ length: 20 }, (_, index) => ({
          id: `account-${index}`,
          label: "x".repeat(MAX_DEVICE_ACCOUNT_LABEL_BYTES),
          status: "starting",
          usage: null,
        })),
      },
    ),
    new RegExp(`maximum is ${MAX_DEVICE_PAYLOAD_BYTES}`),
  );
});

test("preserves a full device email at the firmware limit and rejects unsafe labels", () => {
  const maximumEmail = `${"a".repeat(52)}@example.com`;
  assert.equal(Buffer.byteLength(maximumEmail, "utf8"), MAX_DEVICE_ACCOUNT_LABEL_BYTES);
  const payload = toDevicePayload(
    null,
    { status: "starting", nextPollAt: null },
    Date.parse("2026-07-29T00:00:00.000Z"),
    {
      accounts: [{
        id: "long-email",
        label: maximumEmail,
        status: "starting",
        usage: null,
      }],
    },
  );
  assert.equal(payload.accounts[0].label, maximumEmail);

  const invalidPayload = (label) => toDevicePayload(
    null,
    { status: "starting", nextPollAt: null },
    Date.parse("2026-07-29T00:00:00.000Z"),
    {
      accounts: [{
        id: "invalid-label",
        label,
        status: "starting",
        usage: null,
      }],
    },
  );
  assert.throws(
    () => invalidPayload(`${"a".repeat(53)}@example.com`),
    /65 bytes; maximum is 64/,
  );
  assert.throws(() => invalidPayload("用户@example.com"), /printable ASCII/);
  assert.throws(() => invalidPayload("line@example.com\n"), /printable ASCII/);
});

test("keeps four maximum-size registered accounts inside the BLE JSON budget", () => {
  const nowMs = Date.parse("2026-07-29T00:00:00.000Z");
  const makeUsage = (index) => {
    const preferred = {
      limitId: "codex",
      limitName: "P".repeat(100),
      primary: {
        usedPercent: 99,
        remainingPercent: 1,
        windowDurationMins: 10_080,
        resetsAt: 1_800_000_000 + index,
      },
      secondary: {
        usedPercent: 88,
        remainingPercent: 12,
        windowDurationMins: 300,
        resetsAt: 1_800_000_300 + index,
      },
    };
    const extra = {
      limitId: `extra-${index}`,
      limitName: "E".repeat(100),
      primary: {
        usedPercent: 77,
        remainingPercent: 23,
        windowDurationMins: 10_080,
        resetsAt: 1_800_000_600 + index,
      },
      secondary: {
        usedPercent: 66,
        remainingPercent: 34,
        windowDurationMins: 300,
        resetsAt: 1_800_000_900 + index,
      },
    };
    return {
      capturedAt: "2026-07-29T00:00:00.000Z",
      account: { planType: "pro", planLabel: "ABCDEFGHIJKLMNOPQRST" },
      preferred,
      buckets: { codex: preferred, [extra.limitId]: extra },
    };
  };
  const accounts = Array.from({ length: 4 }, (_, index) => ({
    id: String(index).padEnd(32, "i"),
    label: "L".repeat(MAX_DEVICE_ACCOUNT_LABEL_BYTES),
    status: "refreshing",
    usage: makeUsage(index),
  }));

  const payload = toDevicePayload(
    accounts[0].usage,
    { status: "ok", nextPollAt: null },
    nowMs,
    { accounts, claude: {status:'ok', capturedAt:1785283200, windows:{five_hour:{used_percentage:1,resets_at:1800000000},seven_day:{used_percentage:33,resets_at:1800001000}}} },
  );
  const encodedBytes = Buffer.byteLength(JSON.stringify(payload), "utf8") + 1;

  assert.equal(payload.accounts.length, 4);
  assert.equal(payload.claude[3][0], 67);
  assert.ok(encodedBytes <= MAX_DEVICE_PAYLOAD_BYTES);
  assert.equal(payload.accounts[0].preferred.secondary, undefined);
  assert.equal(payload.accounts[0].extras.length, 1);
});
