import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import test from "node:test";

import {
  accountPosition,
  accountsFromPayload,
  adjacentAccountId,
  initializeDashboard,
  reconcileSelectedAccountId,
} from "../public/app.js";

function usage(id, usedPercent) {
  return {
    capturedAt: "2026-08-04T00:00:00.000Z",
    account: {
      id,
      email: `${id}@example.com`,
      label: `${id}@example.com`,
      planType: "pro",
    },
    preferred: {
      limitId: "codex",
      primary: {
        usedPercent,
        remainingPercent: 100 - usedPercent,
        windowDurationMins: 300,
        resetsAt: 1_800_000_000,
      },
    },
    buckets: {},
  };
}

test("normalizes additive and legacy account payloads", () => {
  const modern = accountsFromPayload({
    accounts: [
      { id: "personal", label: "personal@example.com", status: "ok", usage: usage("personal", 10) },
      { id: "work", label: "WORK", status: "stale", usage: usage("work", 20) },
    ],
  });
  assert.deepEqual(modern.map(({ id, label, status }) => ({ id, label, status })), [
    { id: "personal", label: "personal@example.com", status: "ok" },
    { id: "work", label: "WORK", status: "stale" },
  ]);

  const legacyUsage = usage("default", 30);
  const legacy = accountsFromPayload({
    service: { status: "ok" },
    usage: legacyUsage,
  });
  assert.equal(legacy.length, 1);
  assert.equal(legacy[0].id, "default");
  assert.equal(legacy[0].label, "default@example.com");
  assert.equal(legacy[0].usage, legacyUsage);

  const additiveEmailFallback = accountsFromPayload({
    accounts: [{
      id: "fallback",
      status: "ok",
      usage: usage("full-address", 40),
    }],
  });
  assert.equal(additiveEmailFallback[0].label, "full-address@example.com");
});

test("keeps selection by stable id, cycles, and falls back after deletion", () => {
  const accounts = [{ id: "a" }, { id: "b" }, { id: "c" }];
  assert.equal(reconcileSelectedAccountId(accounts, "b"), "b");
  assert.equal(adjacentAccountId(accounts, "b", 1), "c");
  assert.equal(adjacentAccountId(accounts, "a", -1), "c");
  assert.deepEqual(accountPosition(accounts, "b"), { index: 2, total: 3 });
  assert.equal(reconcileSelectedAccountId([{ id: "a" }], "b"), "a");
  assert.equal(adjacentAccountId([{ id: "a" }], "a", 1), "a");
});

test("dashboard switches selected usage, preserves it on refresh, and clears failed data", (t) => {
  class FakeElement {
    constructor() {
      this.textContent = "";
      this.hidden = false;
      this.disabled = false;
      this.className = "";
      this.listeners = new Map();
      this.style = {
        width: "",
        values: new Map(),
        setProperty: (name, value) => this.style.values.set(name, value),
      };
    }

    addEventListener(name, listener) {
      this.listeners.set(name, listener);
    }

    click() {
      this.listeners.get("click")?.();
    }
  }

  const ids = [
    "plan-title", "status", "account-prev", "account-next", "account-identity", "account-label",
    "account-id", "account-position", "account-message", "remaining", "window",
    "used", "reset", "captured", "bar", "ring", "extra-name",
    "extra-remaining", "extra-reset", "next-poll", "host-id", "pairing-token",
    "copy-token",
  ];
  const elements = new Map(ids.map((id) => [id, new FakeElement()]));
  const previousDocument = globalThis.document;
  const previousFetch = globalThis.fetch;
  const previousSetInterval = globalThis.setInterval;
  globalThis.document = { getElementById: (id) => elements.get(id) };
  globalThis.fetch = () => new Promise(() => {});
  globalThis.setInterval = () => 0;
  t.after(() => {
    globalThis.document = previousDocument;
    globalThis.fetch = previousFetch;
    globalThis.setInterval = previousSetInterval;
  });

  const dashboard = initializeDashboard();
  dashboard.render({
    service: { status: "ok", nextPollAt: null },
    accounts: [
      { id: "a", label: "a@example.com", status: "ok", usage: usage("a", 10) },
      { id: "b", label: "B", status: "ok", usage: usage("b", 80) },
    ],
  });
  assert.equal(elements.get("account-id").textContent, "a");
  assert.equal(elements.get("account-label").textContent, "a@example.com");
  assert.equal(elements.get("remaining").textContent, 90);
  assert.equal(elements.get("account-position").textContent, "1/2");

  elements.get("account-next").click();
  assert.equal(elements.get("account-id").textContent, "b");
  assert.equal(elements.get("remaining").textContent, 20);

  dashboard.render({
    service: { status: "ok", nextPollAt: null },
    accounts: [
      { id: "a", label: "A", status: "ok", usage: usage("a", 15) },
      { id: "b", label: "B", status: "error", usage: null, lastError: "token invalidated" },
    ],
  });
  assert.equal(elements.get("account-id").textContent, "b");
  assert.equal(elements.get("remaining").textContent, "--");
  assert.equal(elements.get("used").textContent, "--% used");
  assert.equal(elements.get("extra-remaining").textContent, "--%");
  assert.match(elements.get("account-message").textContent, /Could not read account usage/);
  dashboard.render({accounts: [{id: '@claude', label: 'Claude Code', status: 'error'}]});
  assert.equal(elements.get('plan-title').textContent, 'Claude usage');
  assert.equal(elements.get('status').textContent, 'Unavailable');
  assert.equal(elements.get('account-message').textContent, 'No usage data is available for this account yet.');

  dashboard.render({
    service: { status: "ok", nextPollAt: null },
    accounts: [{ id: "a", label: "A", status: "ok", usage: usage("a", 15) }],
  });
  assert.equal(elements.get("account-id").textContent, "a");
  assert.equal(elements.get("remaining").textContent, 85);
  assert.equal(elements.get("account-next").hidden, true);
  assert.equal(elements.get("account-prev").disabled, true);
  assert.equal(elements.get("account-identity").style.gridColumn, "1 / -1");
});

test("dashboard markup exposes accessible account controls", async () => {
  const [html, css] = await Promise.all([
    readFile(new URL("../public/index.html", import.meta.url), "utf8"),
    readFile(new URL("../public/styles.css", import.meta.url), "utf8"),
  ]);
  assert.match(html, /<html lang="en">/);
  assert.match(html, />Host ID</);
  assert.match(html, />Pairing token</);
  assert.match(html, />Copy token</);
  assert.match(html, /id="account-prev"[^>]+aria-label="Previous account"/);
  assert.match(html, /id="account-next"[^>]+aria-label="Next account"/);
  assert.match(html, /id="account-label"/);
  assert.match(html, /id="account-identity"/);
  assert.match(html, /id="account-id"/);
  assert.match(html, /id="account-position"/);
  assert.match(html, /id="account-message"[^>]+role="status"/);
  assert.match(css, /\.account-identity strong \{[\s\S]*?overflow-wrap: anywhere;[\s\S]*?\}/);
});
