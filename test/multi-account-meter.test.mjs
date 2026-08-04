import assert from "node:assert/strict";
import test from "node:test";

import { MultiAccountMeter } from "../src/multi-account-meter.mjs";

function profile(id, fingerprint = "v1") {
  return {
    id,
    codexHome: `/profiles/${id}`,
    inheritEnvironment: false,
    displayLabel: null,
    planLabel: null,
    fingerprint,
  };
}

function snapshot(id, renderable = true) {
  return {
    schemaVersion: 1,
    capturedAt: "2026-08-04T00:00:00.000Z",
    account: {
      type: "chatgpt",
      planType: "pro",
      emailPresent: true,
      email: `${id}@example.com`,
      label: `${id}@example.com`,
    },
    preferred: renderable
      ? {
          limitId: "codex",
          limitName: null,
          primary: {
            usedPercent: 10,
            remainingPercent: 90,
            windowDurationMins: 10_080,
            resetsAt: 1_800_000_000,
          },
          secondary: null,
        }
      : null,
    buckets: {},
    resetCredits: null,
  };
}

test("warms profiles serially then polls one due account per global tick", async () => {
  let nowMs = 0;
  const calls = [];
  const clients = new Map();
  const meter = new MultiAccountMeter({
    discoverProfiles: async () => ({
      explicit: true,
      profiles: [profile("alpha"), profile("beta")],
      ignoredProfileIds: [],
      invalidProfileIds: [],
    }),
    createClient: (item) => {
      const client = {
        profileId: item.id,
        starts: 0,
        stops: 0,
        async start() { this.starts += 1; },
        async stop() { this.stops += 1; },
      };
      clients.set(item.id, client);
      return client;
    },
    readUsage: async (client, options) => {
      calls.push({ id: client.profileId, reusedIdentity: Boolean(options.account) });
      return snapshot(client.profileId);
    },
    pollIntervalMs: 60_000,
    now: () => nowMs,
  });

  let state = await meter.poll();
  assert.deepEqual(calls.map((call) => call.id), ["alpha", "beta"]);
  assert.equal(state.status, "ok");
  assert.equal(state.accounts.length, 2);
  assert.equal(state.snapshot.account.id, "alpha");
  assert.equal(state.accounts[0].label, "alpha@example.com");
  assert.equal(state.accounts[0].usage.account.email, "alpha@example.com");

  nowMs = 60_000;
  await meter.poll();
  assert.deepEqual(calls.map((call) => call.id), ["alpha", "beta", "alpha"]);
  assert.equal(calls.at(-1).reusedIdentity, false);

  nowMs = 120_000;
  await meter.poll();
  assert.deepEqual(calls.map((call) => call.id), [
    "alpha",
    "beta",
    "alpha",
    "beta",
  ]);
  await meter.stop();
  assert.equal(clients.get("alpha").stops, 1);
  assert.equal(clients.get("beta").stops, 1);
});

test("backs off a failed account independently while other accounts continue", async () => {
  let nowMs = 0;
  const attempts = new Map();
  const calls = [];
  const meter = new MultiAccountMeter({
    discoverProfiles: async () => ({
      explicit: true,
      profiles: [profile("alpha"), profile("beta")],
      ignoredProfileIds: [],
      invalidProfileIds: [],
    }),
    createClient: (item) => ({
      profileId: item.id,
      async start() {},
      async stop() {},
    }),
    readUsage: async (client) => {
      const attempt = (attempts.get(client.profileId) ?? 0) + 1;
      attempts.set(client.profileId, attempt);
      calls.push(client.profileId);
      if (client.profileId === "alpha" && attempt === 2) {
        throw new Error("401 token invalidated");
      }
      return snapshot(client.profileId);
    },
    pollIntervalMs: 60_000,
    now: () => nowMs,
  });

  await meter.poll();
  nowMs = 60_000;
  let state = await meter.poll();
  const alpha = state.accounts.find((account) => account.id === "alpha");
  assert.equal(alpha.status, "stale");
  assert.equal(alpha.nextPollAt, "1970-01-01T00:03:00.000Z");
  assert.equal(state.snapshot.account.id, "beta");

  nowMs = 120_000;
  state = await meter.poll();
  assert.equal(calls.at(-1), "beta");
  assert.equal(state.accounts.find((account) => account.id === "beta").status, "ok");
  assert.equal(attempts.get("alpha"), 2);
});

test("chooses the first renderable account for the v1 compatibility mirror", async () => {
  const meter = new MultiAccountMeter({
    discoverProfiles: async () => ({
      explicit: true,
      profiles: [profile("alpha"), profile("beta")],
      ignoredProfileIds: [],
      invalidProfileIds: [],
    }),
    createClient: (item) => ({
      profileId: item.id,
      async start() {},
      async stop() {},
    }),
    readUsage: async (client) => snapshot(
      client.profileId,
      client.profileId === "beta",
    ),
    pollIntervalMs: 60_000,
    now: () => 0,
  });

  const state = await meter.poll();

  assert.equal(state.accounts.length, 2);
  assert.equal(state.accounts[0].usage.preferred, null);
  assert.equal(state.snapshot.account.id, "beta");
});

test("keeps the full email while an explicit alias wins as the display label", async () => {
  const aliasedProfile = {
    ...profile("work"),
    displayLabel: "WORK",
  };
  const meter = new MultiAccountMeter({
    discoverProfiles: async () => ({
      explicit: true,
      profiles: [aliasedProfile],
      ignoredProfileIds: [],
      invalidProfileIds: [],
    }),
    createClient: () => ({
      async start() {},
      async stop() {},
    }),
    readUsage: async () => snapshot("work"),
    pollIntervalMs: 60_000,
    now: () => 0,
  });

  const state = await meter.poll();

  assert.equal(state.accounts[0].label, "WORK");
  assert.equal(state.accounts[0].usage.account.label, "WORK");
  assert.equal(state.accounts[0].usage.account.email, "work@example.com");
});
