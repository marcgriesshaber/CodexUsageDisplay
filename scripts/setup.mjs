import { spawn, spawnSync } from "node:child_process";
import { existsSync, realpathSync } from "node:fs";
import http from "node:http";
import { createInterface } from "node:readline";
import { setTimeout as delay } from "node:timers/promises";
import { parseArgs } from "node:util";
import { fileURLToPath, pathToFileURL } from "node:url";
import os from "node:os";
import path from "node:path";
import { resolveCodexCommand } from "../src/resolve-codex.mjs";

const root = fileURLToPath(new URL("../", import.meta.url));
const script = (name) => path.join(root, "scripts", name);
const windows = process.platform === "win32";
const powershell = windows && path.join(process.env.SystemRoot || "C:\\Windows", "System32", "WindowsPowerShell", "v1.0", "powershell.exe");
const node = process.execPath;
const base = "http://127.0.0.1:8787";
const options = {
  help: { type: "boolean", short: "h" },
  "dry-run": { type: "boolean" },
  "skip-flash": { type: "boolean" },
  "skip-pairing": { type: "boolean" },
  "flash-only": { type: "boolean" },
  bundle: { type: "string" },
  sha256: { type: "string" },
  port: { type: "string" },
};

function ask(question) {
  const input = createInterface({ input: process.stdin, output: process.stdout });
  let timer;
  return new Promise((resolve, reject) => {
    timer = setTimeout(() => reject(new Error("Timed out waiting for terminal input.")), 15 * 60_000);
    input.once("close", () => reject(new Error("Terminal input closed before an answer was received.")));
    input.once("SIGINT", () => reject(new Error("Terminal input interrupted.")));
    input.question(question, resolve);
  }).finally(() => { clearTimeout(timer); input.close(); });
}

async function flashUsb(exe, args, { env, prompt }) {
  // Only Node reads the console; the flasher uses stdin/stdout solely for questions and answers.
  const child = spawn(exe, args, { cwd: root, env, windowsHide: true, stdio: ["pipe", "pipe", "inherit"] });
  let spawnError, result;
  child.once("error", (error) => { spawnError = error; });
  child.stdin.on("error", () => {}); // write callbacks handle failures; closing an exited child is harmless.
  const closed = new Promise((resolve) => child.once("close", (status) => resolve({ status })));
  const questions = createInterface({ input: child.stdout, crlfDelay: Infinity });
  try {
    for await (const question of questions) {
      const answer = (await prompt(question)).trim();
      if (/[\r\n]/.test(answer)) throw new Error("Expected a single-line USB answer.");
      await new Promise((resolve, reject) => child.stdin.write(`${answer}\n`, (error) => error ? reject(error) : resolve()));
    }
  } finally {
    child.stdin.end();
    result = await closed;
  }
  if (spawnError) throw spawnError;
  return result;
}

function run(command, args, { quiet = false, capture = false, env } = {}) {
  return spawnSync(command, args, { cwd: root, env, windowsHide: true, encoding: "utf8",
    stdio: capture ? ["ignore", "pipe", "pipe"] : quiet ? "ignore" : "inherit",
    ...((quiet || capture) && { timeout: 10_000, maxBuffer: 64 * 1024 }) });
}

function ownerEnvironment() {
  const env = { ...process.env, HOME: os.userInfo().homedir };
  if (windows) env.USERPROFILE = env.HOME;
  for (const key of Object.keys(env)) {
    if ((/^(OPENAI_|CODEX_|METER_)/i.test(key) && key.toUpperCase() !== "CODEX_EXECUTABLE")
        || /^NODE_OPTIONS$/i.test(key)) delete env[key];
  }
  return env;
}

function getLocal(route) {
  return new Promise((resolve) => {
    const request = http.get(`${base}${route}`, { agent: false, signal: AbortSignal.timeout(1_000) }, async (response) => {
      try {
        const chunks = [];
        let size = 0;
        for await (const chunk of response) {
          if ((size += chunk.length) > 256 * 1024) throw new Error();
          chunks.push(chunk);
        }
        resolve(JSON.parse(Buffer.concat(chunks).toString("utf8")));
      } catch { resolve(null); }
    });
    request.on("error", () => resolve(null));
  });
}

export function hasFreshOwnerUsage(result, now = Date.now()) {
  const { service, accounts } = result ?? {};
  if (service?.ownerAuthOnly !== true || service.transports?.wifi?.bind !== "0.0.0.0"
      || service.transports.wifi.state !== "listening" || !Array.isArray(accounts)
      || !Number.isSafeInteger(service.pollIntervalMs)) return false;
  return accounts.some((account) => {
    const primary = account?.usage?.preferred?.primary;
    const age = now - Date.parse(account?.usage?.capturedAt);
    return account?.status === "ok" && account?.usage?.account?.type === "chatgpt"
      && (Number.isFinite(primary?.usedPercent) || Number.isFinite(primary?.remainingPercent))
      && age >= 0 && age <= 2 * service.pollIntervalMs;
  });
}

export async function setup(argv, { execute = run, prompt = ask, log = console.log, local = getLocal,
  flash = flashUsb,
  resolveCodex = resolveCodexCommand, tty = process.stdin.isTTY && process.stdout.isTTY,
  pause = delay, platform = process.platform, uid = process.getuid?.() } = {}) {
  let opts;
  try { ({ values: opts } = parseArgs({ args: argv, options })); }
  catch { throw new Error("Invalid arguments. See --help. Never pass credentials on the command line."); }
  const dry = opts["dry-run"], only = opts["flash-only"];
  let skip = opts["skip-flash"];
  if (opts.help) {
    log("Usage: node scripts/setup.mjs [--dry-run] [--skip-flash | --flash-only] [--skip-pairing] [--bundle ZIP --sha256 TRUSTED_HASH] [--port USB_PORT]");
    log("Use --flash-only on the USB computer and --skip-flash on the companion host or to resume without rewriting the display.");
    log("Use --skip-pairing to defer pairing or pair from another Wi-Fi computer. Exit 2 means setup verification is incomplete.");
    return 0;
  }
  if ((skip && (only || opts.bundle !== undefined || opts.sha256 !== undefined || opts.port !== undefined))
      || (opts.sha256 !== undefined && !opts.bundle) || (opts.bundle !== undefined && !opts.bundle)) {
    throw new Error("Choose either --skip-flash, or a USB step with an optional --bundle ZIP and its --sha256.");
  }
  if (!["win32", "darwin", "linux"].includes(platform)) throw new Error("Supported platforms: Windows, macOS and Linux.");
  if (!dry && !tty) throw new Error("Run setup in an interactive terminal. Use --dry-run for non-interactive validation.");
  if (!dry && !only && platform !== "win32" && uid === 0) throw new Error("Run as the signed-in Codex owner, not root or sudo.");
  const confirm = async (question, word) => (await prompt(`${question} Type ${word} to continue: `)).trim() === word;
  const requireOk = (result, message) => {
    if (result.status !== 0) throw new Error(message);
  };
  const env = ownerEnvironment();
  const ps = (name, args = [], quiet = false) => execute(powershell || "powershell.exe", ["-NoProfile", "-ExecutionPolicy", "Bypass", "-File", script(name), ...args], { env, quiet });
  const service = (action, flags = [], quiet = false) => platform === "win32"
    ? ps("install-autostart.ps1", [...(action === "status" ? ["-Status"] : []), "-OwnerAuthOnly", "-NodePath", node, ...flags], quiet)
    : execute(node, [script("host-service.mjs"), action, ...flags], { env, quiet });
  if (dry) log("Dry run: no USB access, service changes, sign-in, or pairing.");

  if (!dry && !skip && !only && opts.port === undefined) {
    const choice = (await prompt("Press Enter to look for a Wi-Fi display without flashing, type USB to install firmware, or CANCEL: ")).trim();
    if (choice !== "USB" && choice !== "") return 1;
    skip = choice === "";
  }

  if (!skip) {
    log("1. USB baseline — Waveshare ESP32-S3-Touch-AMOLED-2.16 only.");
    let zip = opts.bundle;
    if (!zip && !dry) {
      log("Already flashed compatible companion firmware? Cancel and use --skip-flash to avoid rewriting it.");
      zip = (await prompt("Trusted baseline ZIP path (Enter to cancel): ")).trim();
      if (!zip) return 1;
    }
    if (!zip) log("No ZIP provided. Add --bundle ZIP --sha256 TRUSTED_HASH to validate without USB access.");
    if (zip) {
      const digest = opts.sha256 ?? (dry ? "" : (await prompt("SHA-256 from an independently trusted source: ")).trim());
      if (!/^[0-9a-f]{64}$/i.test(digest)) throw new Error("Provide the independently trusted ZIP SHA-256 (64 hex digits).");
      const pythonEnv = { ...env };
      for (const key of Object.keys(pythonEnv)) {
        if (/^(PYLAUNCHER_(ALLOW|ALWAYS)_INSTALL|PYTHON_MANAGER_AUTOMATIC_INSTALL)$/i.test(key)) delete pythonEnv[key];
      }
      pythonEnv.PYTHON_MANAGER_AUTOMATIC_INSTALL = "false";
      let exe;
      for (const [candidate, ...prefix] of platform === "win32" ? [["py", "-3"], ["python3"], ["python"]] : [["python3"], ["python"]]) {
        const probe = execute(candidate, [...prefix, "-I", "-B", "-X", "utf8", "-c",
          "import sys; sys.exit(1) if sys.version_info < (3, 10) else print(sys.executable)"], { capture: true, env: pythonEnv });
        if (probe.status === 0 && path.isAbsolute(probe.stdout?.trim() ?? "")) { exe = probe.stdout.trim(); break; }
      }
      if (!exe) throw new Error("Install Python 3.10+ and put it on PATH, then rerun setup.");
      const args = ["-I", "-B", script("install-display.py"), "--archive", path.resolve(zip), "--sha256", digest];
      requireOk(execute(exe, args, { env }), "ZIP validation failed. Nothing was flashed.");
      if (!dry) {
        log("Check the exact board model and revision, save the manufacturer's matching recovery image, and disconnect other boards. Flash overwrites the bootloader, partition table and application. Keep the chosen device connected until verification finishes.");
        if (!await confirm("Only proceed for an unprotected board with a replaceable baseline or factory image.", "FLASH")) return 1;
        requireOk(await flash(exe, [...args, "--flash", "--stdio-prompts", ...(opts.port === undefined ? [] : [`--port=${opts.port}`])], { env, prompt }), "USB flash did not complete. See the diagnostic above; do not assume the firmware is installed.");
        if (!await confirm("Confirm the physical display boots after flashing.", "BOOTED")) return 1;
      }
    }
    if (only) {
      if (!dry) log("On the companion host, run node scripts/setup.mjs --skip-flash. The flashing computer can be turned off.");
      return 0;
    }
  } else log("1. USB skipped; no display will be rewritten.");

  log("2. Companion service — run on the computer and OS user that will supply quota data.");
  if (dry) {
    const result = service("install", platform === "win32" ? ["-DryRun"] : ["--dry-run"]);
    if (result.status !== 0) log("Service prerequisite check did not pass; see the diagnostic above.");
    log("A real run asks before enabling LAN access, verifies the owner's quota through the installed daemon, then checks display pairing.");
    return 0;
  }
  log("The host can serve the display only on a trusted LAN. Use the same non-guest network; do not forward port 8787 to the internet. This does not change your firewall.");
  if (!await confirm("Allow the companion to listen on all IPv4 interfaces (TCP 8787) for local display access?", "LAN")) return 1;

  let codex;
  try { codex = await resolveCodex({ env }); } catch (error) {
    if (platform !== "win32" || env.CODEX_EXECUTABLE) throw error;
    if (!await confirm("Prepare the locally installed, OpenAI-signed Windows Codex runtime?", "PREPARE")) return 1;
    requireOk(ps("prepare-windows.ps1"), "Could not prepare the signed Windows Codex runtime. See the diagnostic above.");
    codex = await resolveCodex({ env });
  }
  if (platform === "win32" && !env.CODEX_EXECUTABLE) {
    requireOk(ps("prepare-windows.ps1", ["-CheckOnly"]), "The cached Windows Codex runtime could not be verified.");
  }
  if (!hasFreshOwnerUsage(await local("/api/usage"))) {
    const status = execute(codex, ["login", "status"], { capture: true, env });
    if (status.status !== 0 || !/\bLogged in using ChatGPT\b/i.test(`${status.stdout}\n${status.stderr}`)) {
      log("Sign in as the owner, not with an API key or an agent account. Setup never accepts tokens or copies auth files.");
      const choice = (await prompt("Type LOGIN for browser sign-in, DEVICE for headless sign-in, or press Enter to cancel: ")).trim();
      if (!["LOGIN", "DEVICE"].includes(choice)) return 1;
      requireOk(execute(codex, ["login", ...(choice === "DEVICE" ? ["--device-auth"] : [])], { env }),
        "Codex sign-in did not complete. Sign in as the service user and resume with --skip-flash.");
    }
  }
  const flags = platform === "win32" ? ["-IntervalMs", "300000", "-Bind", "0.0.0.0", "-StartNow"] : [];
  requireOk(service("install", flags), "Could not install/start the companion. See the diagnostic above; resume with --skip-flash.");
  requireOk(service("status"), "The user-service status check failed. Resume with --skip-flash once it is running.");
  log("Checking the actual installed daemon for fresh owner-account quota (no account data printed)...");
  let ready = false;
  for (let attempt = 0; attempt < 30 && !ready; attempt++) {
    ready = hasFreshOwnerUsage(await local("/api/usage"));
    if (!ready) await pause(1_000);
  }
  if (ready) log("Fresh owner-account quota verified through the companion service.");
  else log("Companion installed, but fresh owner-account quota is not verified. Check the service logs and sign-in under this OS user; resume with --skip-flash.");

  log("3. Display pairing — follow the private local pairing instructions. Do not share the pairing key.");
  if (opts["skip-pairing"]) {
    log("Pairing not verified. Resume with --skip-flash, or follow docs/PAIR-DISPLAY.md from a separate Wi-Fi computer.");
    return 2;
  }
  const pair = execute(node, [script("pair-display.mjs")], { env });
  if (pair.status === 2) log("Waiting for pairing; no verified display response yet. Resume with --skip-flash.");
  else if (pair.status !== 0) throw new Error("Pairing verification did not complete. Resume with --skip-flash.");
  if (pair.status !== 0 || !ready) return 2;
  log("Setup verified. Confirm fresh quota on the physical display, then move it to a USB power supply.");
  return 0;
}

if (process.argv[1] && existsSync(process.argv[1]) && import.meta.url === pathToFileURL(realpathSync(process.argv[1])).href) {
  try { process.exitCode = await setup(process.argv.slice(2)); }
  catch (error) {
    console.error(`Setup stopped: ${error.message}`);
    process.exitCode = 1;
  }
}
