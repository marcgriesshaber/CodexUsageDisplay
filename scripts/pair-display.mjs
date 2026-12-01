#!/usr/bin/env node
import { execFile } from "node:child_process";
import { timingSafeEqual } from "node:crypto";
import http from "node:http";
import { isIP } from "node:net";
import path from "node:path";
import { createInterface } from "node:readline/promises";
import { Writable } from "node:stream";
import { setTimeout as delay } from "node:timers/promises";
import { pathToFileURL } from "node:url";
import { parseArgs, promisify } from "node:util";
import { isLoopbackAddress } from "../src/request-access.mjs";

const executeFile = promisify(execFile);
const setupIP = "192.168.4.1";
const setupKeyPattern = /^[ABCDEFGHJKLMNPQRSTUVWXYZ23456789]{10,12}$/;
const limit = 32 * 1024;
const usage = `Usage: node scripts/pair-display.mjs  (guided local Wi-Fi pairing or verification)
       node scripts/pair-display.mjs pair|verify --transport wifi|ble
  (--single-display | --device ADDRESS) [--port 8787] [--ssh-target USER@HOST] [--timeout 120]
  pair only: [--host LAN_HOST_OR_IP] [--stdin]`;

class PairError extends Error {}

function parseOptions(argv) {
  if (argv.length === 0) return { guided: true, transport: "wifi", port: 8787, host: "", timeout: 120_000 };
  let parsed;
  try {
    parsed = parseArgs({ args: argv, allowPositionals: true, options: {
      help: { type: "boolean" }, stdin: { type: "boolean" }, "single-display": { type: "boolean" },
      ...Object.fromEntries(["transport", "port", "ssh-target", "device", "timeout", "host"]
        .map((key) => [key, { type: "string" }])),
    } });
  } catch { throw new PairError("Invalid arguments. See --help. Never pass secrets as arguments."); }
  const { values, positionals: [command, ...rest] } = parsed;
  if (values.help) return null;
  const { transport, port = "8787", timeout = "120", host = "", device, "ssh-target": ssh } = values;
  const integer = (value, max) => /^\d+$/.test(value) && +value > 0 && +value <= max;
  const hostname = (value) => value.length <= 63 && value.split(".").every((label) =>
    /^[a-z\d](?:[a-z\d-]*[a-z\d])?$/i.test(label));
  if (rest.length || !["pair", "verify"].includes(command) || !["wifi", "ble"].includes(transport)
      || !integer(port, 65535) || !integer(timeout, 1800)
      || Boolean(device) === Boolean(values["single-display"])
      || (ssh !== undefined && !/^(?:[a-z\d_][a-z\d_.-]*@)?[a-z\d][a-z\d.-]*$/i.test(ssh))
      || (device !== undefined && !/^[a-z\d][a-z\d.:%_-]{0,127}$/i.test(device))
      || (host !== "" && !hostname(host))
      || (values.host !== undefined && (command !== "pair" || transport !== "wifi"))
      || (values.stdin && command !== "pair")) {
    throw new PairError("Invalid arguments. See --help. Never pass secrets as arguments.");
  }
  return { command, transport, port: +port, timeout: +timeout * 1000, host, device, ssh, stdin: values.stdin };
}

function directRequest(hostname, port, pathname, { body, agent = false, checkSocket } = {}) {
  return new Promise((resolve, reject) => {
    const request = http.request({
      hostname, port, path: pathname, agent, signal: AbortSignal.timeout(4000),
      method: body === undefined ? "GET" : "POST",
      headers: body === undefined ? {} : {
        "Content-Type": "application/x-www-form-urlencoded",
        "Content-Length": Buffer.byteLength(body),
      },
    }, async (response) => {
      try {
        const chunks = [];
        let size = 0;
        for await (const chunk of response) {
          if ((size += chunk.length) > limit) throw new Error();
          chunks.push(chunk);
        }
        resolve({ status: response.statusCode, body: Buffer.concat(chunks).toString("utf8"), date: response.headers.date });
      } catch { reject(new Error()); }
    });
    request.on("error", reject);
    request.on("socket", (socket) => {
      const send = () => {
        if (!checkSocket || checkSocket(socket, request)) request.end(body);
        else request.destroy(new Error());
      };
      if (socket.connecting) socket.once("connect", send);
      else send();
    });
  });
}

const hostPaths = { identity: "/api/host", status: "/api/transports" };
async function readHost(options, kind) {
  try {
    const pathname = hostPaths[kind];
    let reply;
    if (options.ssh) {
      // The only remote command is a fixed, direct loopback GET; its output stays in memory.
      const { stdout } = await executeFile("ssh", ["-T", "-oBatchMode=yes", "-oStrictHostKeyChecking=yes",
        "-oClearAllForwardings=yes", "-oForwardAgent=no", "-oForwardX11=no", "-oConnectTimeout=3",
        options.ssh, "curl", "--disable", "--noproxy", "127.0.0.1", "--silent", "--fail",
        "--max-time", "3", "--include", `http://127.0.0.1:${options.port}${pathname}`],
      { timeout: 5000, maxBuffer: limit, windowsHide: true });
      const split = stdout.indexOf("\r\n\r\n");
      if (split < 0) throw new Error();
      const headers = stdout.slice(0, split);
      reply = { status: +(/^HTTP\/1\.[01] (\d{3})\b/.exec(headers)?.[1]),
        date: /^Date: (.+)\r?$/im.exec(headers)?.[1], body: stdout.slice(split + 4) };
    } else {
      reply = await directRequest("127.0.0.1", options.port, pathname, {
        checkSocket: (socket) => socket.remoteAddress === "127.0.0.1",
      });
    }
    if (reply.status !== 200) throw new Error();
    return { data: JSON.parse(reply.body), date: Date.parse(reply.date) };
  } catch {
    throw new PairError(options.ssh
      ? "Cannot read the daemon over SSH. Check network access, trusted host key, SSH login and remote curl."
      : "Cannot read the local daemon. Start it and check its port.");
  }
}

function checkIdentity(identity) {
  const { v, auth, devicePath, hostId, pairingToken } = identity ?? {};
  if (v !== 2 || auth !== "hmac-sha256" || devicePath !== "/api/device"
      || typeof hostId !== "string" || !/^[\w-]{8,64}$/.test(hostId)
      || typeof pairingToken !== "string" || !/^[\w-]{32,64}$/.test(pairingToken)) {
    throw new PairError("Unexpected daemon identity; use a compatible host service.");
  }
  return { hostId, pairingToken };
}

const normalize = (address) => address.toLowerCase().replace(/^::ffff:/, "");
function wifiPeers(data) {
  if (data?.v !== 1 || data.wifi?.enabled !== true) return [];
  const { authenticatedPeers, lastAuthenticatedRemoteAddress, lastAuthenticatedAt } = data.wifi;
  const peers = Array.isArray(authenticatedPeers) ? authenticatedPeers.slice(0, 16)
    : [{ address: lastAuthenticatedRemoteAddress, at: lastAuthenticatedAt }];
  return peers.filter((peer) => typeof peer?.address === "string" && isIP(peer.address)
    && !isLoopbackAddress(peer.address) && typeof peer.at === "string");
}

export function newEvidence(data, { transport, device }, since) {
  if (transport === "wifi") return wifiPeers(data).some(({ address, at }) =>
    (!device || normalize(address) === normalize(device)) && Date.parse(at) > since);
  if (data?.v !== 1 || data.ble?.enabled !== true) return false;
  const { device: peer, lastAckAt: at, state } = data.ble;
  return typeof peer === "string" && peer.length > 0 && peer !== "unknown"
    && (!device || normalize(peer) === normalize(device))
    && typeof at === "string" && Date.parse(at) > since && state === "synced";
}

export async function selectWifiDisplay(readStatus, prompt, report = (line) => process.stderr.write(`${line}\n`)) {
  while (true) {
    report("Looking for displays that recently authenticated to this companion (no LAN scan)...");
    const data = await readStatus();
    const now = Date.now();
    // shortcut: the protocol identifies peers by source IP, not a serial number; add device IDs if firmware supports them.
    const addresses = [...new Set(wifiPeers(data)
      .filter(({ at }) => Date.parse(at) <= now && Date.parse(at) > now - 120_000)
      .map(({ address }) => normalize(address)))];
    if (addresses.length) {
      addresses.forEach((address, i) => report(`  ${i + 1}. Display at ${address}`));
      report("Match the IP to your display (for example in your router); an address is not a hardware ID.");
    } else report("No recently authenticated display found. Wake or power on the meter, then refresh; a new display must be paired first.");
    const answer = (await prompt("Select a display number to verify, r to refresh, pair for secured setup, or Enter to cancel: ")).trim().toLowerCase();
    if (answer === "r") continue;
    if (answer === "pair") return { command: "pair" };
    if (!answer) throw new PairError("Pairing cancelled.");
    const selected = addresses.find((_, i) => answer === String(i + 1));
    if (selected) return { command: "verify", device: selected };
    report("Choose a displayed number, refresh, or use secured setup.");
  }
}

function prepareForm(options, identity, input) {
  const { setupKey, ssid, password } = input ?? {};
  if (typeof setupKey !== "string" || !setupKeyPattern.test(setupKey)) {
    throw new PairError("Enter the setup Wi-Fi key displayed on the meter.");
  }
  const form = new URLSearchParams({ setupKey, token: identity.pairingToken });
  if (options.transport === "wifi") {
    if (typeof ssid !== "string" || !ssid || ssid.includes("\0") || Buffer.byteLength(ssid) > 32) {
      throw new PairError("Wi-Fi network name must contain 1–32 bytes.");
    }
    if (typeof password !== "string" || (password !== "" && !/^(?:[ -~]{8,63}|[a-f\d]{64})$/i.test(password))) {
      throw new PairError("Invalid Wi-Fi password (8–63 printable ASCII characters or 64 hex digits; blank only for open Wi-Fi).");
    }
    for (const [name, value] of Object.entries({ ssid, password, hostId: identity.hostId,
      manualHost: options.host, port: options.port })) form.set(name, value);
  }
  return { setupKey, form };
}

export async function saveToDisplay(prepared, { beforeSubmit = () => {}, hostname = setupIP, port = 80,
  onSetupSubnet = (socket) => socket.remoteAddress === setupIP && /^192\.168\.4\.\d+$/.test(socket.localAddress)
    && ![setupIP, "192.168.4.0", "192.168.4.255"].includes(socket.localAddress) } = {}) {
  const agent = new http.Agent({ keepAlive: true, maxSockets: 1 });
  let setupSocket;
  try {
    const page = await directRequest(hostname, port, "/", { agent,
      checkSocket: (socket) => onSetupSubnet(socket) && !!(setupSocket = socket) });
    const key = /<input type="hidden" name="setupKey" value="([A-Z2-9]{10,12})">/.exec(page.body)?.[1];
    if (page.status !== 200 || !key || key.length !== prepared.setupKey.length
        || !timingSafeEqual(Buffer.from(key), Buffer.from(prepared.setupKey))) throw new Error();
  } catch {
    agent.destroy();
    throw new PairError("Setup portal not confirmed. Join the exact secured network shown on the meter and check its key. Nothing was submitted.");
  }
  try {
    // Do not send credentials over a new connection after confirming this peer.
    const reply = await directRequest(hostname, port, "/api/config", { agent, body: prepared.form.toString(),
      checkSocket: (socket) => {
        if (socket !== setupSocket || !onSetupSubnet(socket)) return false;
        beforeSubmit();
        return true;
      } });
    return reply.status === 202 && reply.body.includes("<h1>Configuration saved</h1>");
  } catch {
    return false;
  } finally {
    agent.destroy();
  }
}

async function readInput(options) {
  if (options.stdin) {
    if (process.stdin.isTTY) throw new PairError("--stdin requires a private pipe, not a terminal.");
    let text = "";
    process.stdin.setEncoding("utf8");
    try {
      for await (const chunk of process.stdin) {
        text += chunk;
        if (Buffer.byteLength(text) > 1024) throw new Error();
        const end = text.indexOf("\n");
        if (end !== -1) return JSON.parse(text.slice(0, end));
      }
      return JSON.parse(text);
    } catch { throw new PairError("Expected one private JSON input line with setupKey and, for Wi-Fi, ssid and password."); }
  }
  const muted = new Writable({ write(_chunk, _encoding, callback) { callback(); } });
  const rl = createInterface({ input: process.stdin, output: muted, terminal: true, historySize: 0 });
  const abort = new AbortController();
  rl.on("SIGINT", () => abort.abort());
  rl.on("close", () => abort.abort());
  const ask = async (prompt) => {
    process.stderr.write(prompt);
    try { return await rl.question("", { signal: abort.signal }); }
    finally { process.stderr.write("\n"); }
  };
  try {
    const setupKey = await ask("Once joined to the secured setup network, enter the key shown on the display (hidden): ");
    if (options.transport === "ble") return { setupKey };
    return { setupKey, ssid: await ask("Home 2.4 GHz Wi-Fi name (hidden): "),
      password: await ask("Home Wi-Fi password (hidden; blank only for open Wi-Fi): ") };
  } catch { throw new PairError("Pairing input cancelled."); }
  finally { rl.close(); }
}

async function run(options) {
  if (options.guided) {
    if (!process.stdin.isTTY) throw new PairError("Guided pairing needs an owner terminal. See --help for headless verification.");
    const rl = createInterface({ input: process.stdin, output: process.stderr });
    try {
      Object.assign(options, await selectWifiDisplay(async () => (await readHost(options, "status")).data,
        (question) => rl.question(question)));
    } finally { rl.close(); }
  }
  const pair = options.command === "pair";
  if (pair && !options.stdin && !process.stdin.isTTY) {
    throw new PairError("Pairing needs an owner terminal or an explicit private --stdin pipe.");
  }
  const started = performance.now();
  const { data, date } = await readHost(options, "status");
  if (data?.v !== 1 || data[options.transport]?.enabled !== true || !Number.isFinite(date)) {
    throw new PairError("The requested transport is not enabled on a compatible host daemon.");
  }
  if (options.transport === "wifi" && ["127.0.0.1", "::1", "localhost"].includes(data.wifi.bind)) {
    throw new PairError("The daemon listens only on loopback. Enable Wi-Fi LAN access before pairing.");
  }
  let saved = false;
  const boundary = () => options.ssh ? date + 999 + (performance.now() - started) : Date.now();
  let since = boundary();
  if (pair) {
    const identity = checkIdentity((await readHost(options, "identity")).data);
    if (!options.device) process.stderr.write("Keep any other displays paired to this host powered off until verification ends.\n");
    process.stderr.write("On first boot use the setup details on the meter. To reopen host setup, hold the touchscreen for five seconds.\n"
      + "On this computer, join the exact secured Codex-Meter Wi-Fi shown on that display with its displayed key. Never use an open network or VPN route.\n");
    const input = await readInput(options);
    const prepared = prepareForm(options, identity, input);
    saved = await saveToDisplay(prepared, { beforeSubmit: () => { since = boundary(); } });
    if (!saved) {
      throw new PairError("The display did not confirm the save. Check its screen before retrying; it may have restarted.");
    }
    process.stderr.write("Display saved settings and is restarting. Rejoin your normal network now to verify.\n");
  } else if (!options.device) {
    process.stderr.write("Keep other displays paired to this host powered off; waiting for fresh traffic.\n");
  } else if (options.guided) {
    process.stderr.write(`Waiting for a new authenticated request from ${options.device}...\n`);
  }
  if (options.transport === "wifi" && !Object.hasOwn(data.wifi, "lastAuthenticatedAt")) {
    process.stderr.write("This daemon does not report authenticated Wi-Fi display requests. Update the companion or check the display manually.\n");
    return { status: saved ? "saved_unverified" : "unverified", transport: options.transport };
  }
  const deadline = performance.now() + options.timeout;
  while (performance.now() < deadline) {
    try {
      const { data: current, date: clock } = await readHost(options, "status");
      if (Number.isFinite(clock) && newEvidence(current, options, since)) {
        return { status: "verified", transport: options.transport };
      }
    } catch (error) {
      if (!(error instanceof PairError)) throw error;
    }
    await delay(Math.max(0, Math.min(1000, deadline - performance.now())));
  }
  process.stderr.write("No fresh matching daemon evidence. Check the display, host network and transport, then run verify.\n");
  return { status: saved ? "saved_unverified" : "unverified", transport: options.transport };
}

if (process.argv[1] && pathToFileURL(path.resolve(process.argv[1])).href === import.meta.url) {
  try {
    const options = parseOptions(process.argv.slice(2));
    if (!options) console.log(usage);
    else {
      const result = await run(options);
      console.log(JSON.stringify(result));
      process.exitCode = result.status === "verified" ? 0 : 2;
    }
  } catch (error) {
    console.error(error instanceof PairError ? error.message : "Pairing helper failed. No secrets were printed.");
    console.log('{"status":"error"}');
    process.exitCode = 1;
  }
}
