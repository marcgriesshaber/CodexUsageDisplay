import { spawn } from "node:child_process";
import { createInterface } from "node:readline";

const HELPER_STATUS_STATES = new Set([
  "starting",
  "scanning",
  "not_found",
  "connecting",
  "connected",
  "sending",
  "synced",
  "host_unavailable",
  "error",
  "unavailable",
  "stopped",
]);

function safeText(value, maximum = 240) {
  return typeof value === "string" ? value.slice(0, maximum) : null;
}

export function parseBleHelperStatus(line) {
  if (typeof line !== "string" || line.length === 0 || line.length > 4096) {
    return null;
  }
  let parsed;
  try {
    parsed = JSON.parse(line);
  } catch {
    return null;
  }
  if (
    !parsed ||
    parsed.type !== "status" ||
    !HELPER_STATUS_STATES.has(parsed.state)
  ) {
    return null;
  }

  const result = { state: parsed.state };
  const error = safeText(parsed.error);
  const device = safeText(parsed.device, 128);
  if (error) result.error = error;
  if (device) result.device = device;
  for (const key of ["sequence", "attempt", "chunks", "bytes", "capturedAt"]) {
    if (Number.isSafeInteger(parsed[key]) && parsed[key] >= 0) {
      result[key] = parsed[key];
    }
  }
  return result;
}

export class BleHelperSupervisor {
  constructor({
    pythonCommand,
    scriptPath,
    baseUrl,
    cwd,
    spawnImpl = spawn,
    now = () => new Date().toISOString(),
    setTimer = setTimeout,
    clearTimer = clearTimeout,
    restartDelaysMs = [1_000, 2_000, 5_000, 10_000, 30_000],
    onStatus = () => {},
  }) {
    if (!pythonCommand || !scriptPath || !baseUrl) {
      throw new Error("BLE helper requires Python, script, and loopback URL");
    }
    this.pythonCommand = pythonCommand;
    this.scriptPath = scriptPath;
    this.baseUrl = baseUrl;
    this.cwd = cwd;
    this.spawnImpl = spawnImpl;
    this.now = now;
    this.setTimer = setTimer;
    this.clearTimer = clearTimer;
    this.restartDelaysMs = restartDelaysMs;
    this.onStatus = onStatus;
    this.child = null;
    this.restartTimer = null;
    this.restartCount = 0;
    this.stopping = false;
    this.permanentlyUnavailable = false;
    this.status = {
      enabled: true,
      state: "idle",
      updatedAt: this.now(),
      restartCount: 0,
      lastError: null,
      device: null,
      lastAckAt: null,
      lastCapturedAt: null,
    };
  }

  getStatus() {
    return { ...this.status };
  }

  #update(patch) {
    if (
      patch.state &&
      patch.state !== "restarting" &&
      !Object.hasOwn(patch, "restartInMs")
    ) {
      patch = { ...patch, restartInMs: null };
    }
    this.status = {
      ...this.status,
      ...patch,
      updatedAt: this.now(),
      restartCount: this.restartCount,
    };
    this.onStatus(this.getStatus());
  }

  start() {
    if (this.stopping || this.child || this.restartTimer || this.permanentlyUnavailable) {
      return;
    }
    this.#spawn();
  }

  #spawn() {
    this.#update({ state: "starting", lastError: null });
    let child;
    try {
      child = this.spawnImpl(
        this.pythonCommand,
        [this.scriptPath, `--base-url=${this.baseUrl}`],
        {
          cwd: this.cwd,
          windowsHide: true,
          stdio: ["ignore", "pipe", "pipe"],
        },
      );
    } catch (error) {
      this.#handleSpawnError(error);
      return;
    }
    this.child = child;
    let closed = false;
    let reportedUnavailable = false;
    const stdout = child.stdout
      ? createInterface({ input: child.stdout })
      : null;
    const stderr = child.stderr
      ? createInterface({ input: child.stderr })
      : null;

    stdout?.on("line", (line) => {
      const message = parseBleHelperStatus(line);
      if (!message) return;
      if (message.state === "unavailable") reportedUnavailable = true;
      const patch = {
        state: message.state,
        lastError: message.error ?? null,
      };
      if (message.device) patch.device = message.device;
      if (message.state === "synced") {
        this.restartCount = 0;
        patch.lastAckAt = this.now();
        patch.lastCapturedAt = message.capturedAt ?? null;
      }
      this.#update(patch);
    });
    stderr?.on("line", (line) => {
      const error = safeText(line);
      if (error) this.#update({ lastError: error });
    });

    const finish = (code, signal, error = null) => {
      if (closed) return;
      closed = true;
      stdout?.close();
      stderr?.close();
      if (this.child === child) this.child = null;
      if (this.stopping) {
        this.#update({ state: "stopped" });
        return;
      }
      const missing = error?.code === "ENOENT";
      if (reportedUnavailable || missing) {
        this.permanentlyUnavailable = true;
        this.#update({
          state: "unavailable",
          lastError:
            this.status.lastError ??
            (missing
              ? "BLE Python runtime is unavailable; run the BLE preparation script"
              : `BLE helper exited with code ${code ?? "unknown"}`),
        });
        return;
      }
      const detail = error?.message ??
        (signal ? `BLE helper stopped by ${signal}` : `BLE helper exited with code ${code}`);
      this.#scheduleRestart(detail);
    };
    child.once("error", (error) => finish(null, null, error));
    child.once("exit", (code, signal) => finish(code, signal));
  }

  #handleSpawnError(error) {
    if (error?.code === "ENOENT") {
      this.permanentlyUnavailable = true;
      this.#update({
        state: "unavailable",
        lastError: "BLE Python runtime is unavailable; run the BLE preparation script",
      });
      return;
    }
    this.#scheduleRestart(error?.message ?? "BLE helper failed to start");
  }

  #scheduleRestart(lastError) {
    const index = Math.min(this.restartCount, this.restartDelaysMs.length - 1);
    const delay = this.restartDelaysMs[index];
    this.restartCount += 1;
    this.#update({ state: "restarting", lastError, restartInMs: delay });
    this.restartTimer = this.setTimer(() => {
      this.restartTimer = null;
      if (!this.stopping) this.#spawn();
    }, delay);
  }

  async stop() {
    this.stopping = true;
    if (this.restartTimer) {
      this.clearTimer(this.restartTimer);
      this.restartTimer = null;
    }
    const child = this.child;
    if (!child) {
      this.#update({ state: "stopped" });
      return;
    }
    await new Promise((resolve) => {
      let finished = false;
      let fallbackTimer = null;
      const done = () => {
        if (finished) return;
        finished = true;
        if (fallbackTimer) this.clearTimer(fallbackTimer);
        resolve();
      };
      child.once("exit", done);
      child.kill();
      fallbackTimer = this.setTimer(done, 2_000);
    });
  }
}
