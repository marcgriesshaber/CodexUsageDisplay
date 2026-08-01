import assert from "node:assert/strict";
import test from "node:test";

import { readUsage } from "../src/read-usage.mjs";

test("routine usage reads never proactively refresh the OAuth token", async () => {
  const calls = [];
  const client = {
    async request(method, params) {
      calls.push({ method, params });
      if (method === "account/read") {
        return { account: { type: "chatgpt", planType: "pro" } };
      }
      return {
        rateLimits: {
          limitId: "codex",
          planType: "pro",
          primary: {
            usedPercent: 1,
            windowDurationMins: 10_080,
            resetsAt: 1_800_000_000,
          },
        },
      };
    },
  };

  const result = await readUsage(client);

  assert.equal(result.account.planType, "pro");
  assert.deepEqual(calls, [
    { method: "account/read", params: { refreshToken: false } },
    { method: "account/rateLimits/read", params: undefined },
  ]);
});
