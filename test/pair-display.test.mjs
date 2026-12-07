import assert from "node:assert/strict";
import { execFile } from "node:child_process";
import { randomBytes } from "node:crypto";
import { once } from "node:events";
import http from "node:http";
import test from "node:test";
import { fileURLToPath } from "node:url";
import { promisify } from "node:util";
import { newEvidence, saveToDisplay, selectWifiDisplay } from "../scripts/pair-display.mjs";

const executeFile = promisify(execFile);
const script = fileURLToPath(new URL("../scripts/pair-display.mjs", import.meta.url));
// Test-only values, created in memory rather than shipping credential-like literals.
const setupKey = randomBytes(6).toString("hex").toUpperCase().replace(/[01]/g, "A");
const password = "test private +& pass";
const token = randomBytes(24).toString("hex");
const form = new URLSearchParams({ setupKey, password, token });

async function server(t, handler) {
  const instance = http.createServer(handler);
  instance.listen(0, "127.0.0.1");
  await once(instance, "listening");
  t.after(() => new Promise((resolve) => instance.close(resolve)));
  return instance.address().port;
}

for (const scenario of ["saved", "wrong key", "wrong network", "redirect", "closed socket", "wrong response"]) {
  test(`provisioning: ${scenario}`, async (t) => {
    const requests = [];
    const port = await server(t, async (req, res) => {
      requests.push({ method: req.method, url: req.url, socket: req.socket });
      if (req.method === "GET") {
        if (scenario === "redirect") res.writeHead(302, { Location: "/other" });
        if (scenario === "closed socket") res.setHeader("Connection", "close");
        const key = scenario === "wrong key" ? "ZZZZZZZZZZ23" : setupKey;
        res.write('<input type="hidden" name="setupKey" value="');
        res.end(`${key}">`);
      } else {
        let body = "";
        for await (const chunk of req) body += chunk;
        requests.at(-1).body = new URLSearchParams(body);
        requests.at(-1).contentType = req.headers["content-type"];
        res.writeHead(scenario === "wrong response" ? 200 : 202);
        res.end("<h1>Configuration saved</h1>");
      }
    });
    const save = () => saveToDisplay({ setupKey, form }, { hostname: "127.0.0.1", port,
      onSetupSubnet: () => scenario !== "wrong network" });
    if (["wrong key", "wrong network", "redirect"].includes(scenario)) {
      await assert.rejects(save, /Nothing was submitted/);
    } else {
      assert.equal(await save(), scenario === "saved");
    }
    if (["saved", "wrong response"].includes(scenario)) {
      assert.deepEqual(requests.map((req) => [req.method, req.url]), [["GET", "/"], ["POST", "/api/config"]]);
      assert.equal(requests[0].socket, requests[1].socket);
      assert.equal(requests[1].contentType, "application/x-www-form-urlencoded");
      assert.deepEqual(requests[1].body, form);
    } else {
      assert.equal(requests.some((req) => req.method === "POST"), false);
    }
  });
}

test("verification requires fresh, transport-specific daemon evidence and matches requested peer", () => {
  const now = new Date().toISOString();
  const before = Date.parse(now) - 10;
  const data = { v: 1,
    wifi: { enabled: true, state: "listening" },
    ble: { enabled: true, state: "connected", lastAckAt: now, device: "AA:BB" } };
  assert.equal(newEvidence(data, { transport: "wifi" }, before), false);
  assert.equal(newEvidence(data, { transport: "ble" }, before), false);
  data.wifi.lastAuthenticatedAt = now;
  data.wifi.lastAuthenticatedRemoteAddress = "::ffff:192.168.1.2";
  data.ble.state = "synced";
  assert.equal(newEvidence(data, { transport: "wifi", device: "192.168.1.3" }, before), false);
  assert.equal(newEvidence(data, { transport: "wifi", device: "192.168.1.2" }, before), true);
  data.wifi.lastAuthenticatedRemoteAddress = "127.0.0.1";
  assert.equal(newEvidence(data, { transport: "wifi" }, before), false);
  assert.equal(newEvidence(data, { transport: "ble", device: "aa:bb" }, before), true);
  for (const transport of ["wifi", "ble"]) {
    assert.equal(newEvidence(data, { transport }, Date.parse(now)), false);
  }
});

test("guided discovery refreshes, filters and requires explicit selection or secure pairing", async () => {
  const now = new Date().toISOString();
  const state = { v: 1, wifi: { enabled: true, authenticatedPeers: [
    { address: "::ffff:192.168.1.8", at: now }, { address: "192.168.1.9", at: now },
    { address: "192.168.1.8", at: now }, { address: "127.0.0.1", at: now },
    { address: "192.168.1.10", at: "2000-01-01T00:00:00Z" }, { address: "not an IP", at: now },
    { address: "192.168.1.11", at: "2999-01-01T00:00:00Z" },
  ] } };
  const answers = ["refresh", "192.168.1.9"], output = [], choices = [];
  let probes = 0;
  const options = await selectWifiDisplay(async () => ++probes === 1 ? {} : state,
    async (_, options) => { choices.push(options.map(([value]) => value)); return answers.shift(); },
    (line) => output.push(line));
  assert.deepEqual(options, { command: "verify", device: "192.168.1.9" });
  assert.deepEqual(choices, [[null, "refresh", "pair"], [null, "192.168.1.8", "192.168.1.9", "refresh", "pair"]]);
  assert.match(output.join("\n"), /No recently authenticated display found/);
  assert.deepEqual(await selectWifiDisplay(async () => ({}), async () => "pair", () => {}), { command: "pair" });
  await assert.rejects(selectWifiDisplay(async () => state, async () => null, () => {}), /cancelled/);
  assert.equal(newEvidence(state, { transport: "wifi", device: options.device }, Date.parse(now)), false);
  assert.equal(newEvidence(state, { transport: "wifi", device: options.device }, Date.parse(now) - 1), true);
});

test("headless verify does not read the token and cannot succeed from a reachable daemon or stale sync", async (t) => {
  const requested = [];
  const port = await server(t, (req, res) => {
    requested.push(req.url);
    res.end(JSON.stringify({ v: 1, ble: { enabled: true, state: "synced", device: "aa:bb",
      lastAckAt: new Date(Date.now() - 20_000).toISOString(), lastError: token } }));
  });
  await assert.rejects(executeFile(process.execPath, [script, "verify", "--transport", "ble", "--single-display", "--port", `${port}`, "--timeout", "1"]),
    (error) => error.code === 2 && JSON.parse(error.stdout).status === "unverified" && !error.stderr.includes(token));
  assert.ok(requested.length > 1);
  assert.deepEqual([...new Set(requested)], ["/api/transports"]);
});

test("Wi-Fi verification waits for a new authenticated request from the specified display", async (t) => {
  let requests = 0;
  const port = await server(t, (_req, res) => {
    const n = ++requests;
    const now = new Date().toISOString();
    res.end(JSON.stringify({ v: 1, wifi: { enabled: true, bind: "0.0.0.0",
      lastAuthenticatedAt: now, lastAuthenticatedRemoteAddress: "192.168.1.9",
      authenticatedPeers: [{ address: "192.168.1.9", at: now },
        { address: "192.168.1.8", at: n >= 3 ? now : "2000-01-01T00:00:00Z" }] } }));
  });
  const { stdout } = await executeFile(process.execPath, [script, "verify", "--transport", "wifi", "--device",
    "192.168.1.8", "--port", `${port}`, "--timeout", "4"]);
  assert.deepEqual(JSON.parse(stdout), { status: "verified", transport: "wifi" });
  assert.ok(requests >= 3);
});

test("error reporting never echoes an unrecognized argument", async () => {
  await assert.rejects(executeFile(process.execPath, [script, "pair", "--password", password]),
    (error) => error.code === 1 && JSON.parse(error.stdout).status === "error" && !error.stderr.includes(password));
});
