import assert from "node:assert/strict";
import { EventEmitter } from "node:events";
import { PassThrough } from "node:stream";
import test from "node:test";

import {
  BleHelperSupervisor,
  parseBleHelperStatus,
} from "../src/ble-helper-supervisor.mjs";

class FakeChild extends EventEmitter {
  constructor() {
    super();
    this.stdout = new PassThrough();
    this.stderr = new PassThrough();
    this.killed = false;
  }

  kill() {
    this.killed = true;
    queueMicrotask(() => this.emit("exit", 0, null));
  }
}

test("accepts only bounded helper status messages", () => {
  assert.deepEqual(
    parseBleHelperStatus(
      '{"type":"status","state":"synced","capturedAt":123,"sequence":7}',
    ),
    { state: "synced", capturedAt: 123, sequence: 7 },
  );
  assert.equal(parseBleHelperStatus("not json"), null);
  assert.equal(parseBleHelperStatus('{"type":"status","state":"invented"}'), null);
});

test("tracks successful BLE synchronization without exposing helper output", async () => {
  const child = new FakeChild();
  const calls = [];
  const supervisor = new BleHelperSupervisor({
    pythonCommand: "python.exe",
    scriptPath: "ble/bridge.py",
    baseUrl: "http://127.0.0.1:8787",
    cwd: ".",
    spawnImpl(command, args, options) {
      calls.push({ command, args, options });
      return child;
    },
    now: () => "2026-08-01T00:00:00.000Z",
  });

  supervisor.start();
  child.stdout.write(
    '{"type":"status","state":"synced","capturedAt":123,"sequence":7}\n',
  );
  await new Promise((resolve) => setImmediate(resolve));

  assert.equal(calls.length, 1);
  assert.deepEqual(calls[0].args, [
    "ble/bridge.py",
    "--base-url=http://127.0.0.1:8787",
  ]);
  assert.equal(calls[0].options.windowsHide, true);
  assert.equal(supervisor.getStatus().state, "synced");
  assert.equal(supervisor.getStatus().lastCapturedAt, 123);
  await supervisor.stop();
  assert.equal(child.killed, true);
});

test("a missing optional runtime becomes unavailable without a restart loop", () => {
  let spawns = 0;
  const supervisor = new BleHelperSupervisor({
    pythonCommand: "missing.exe",
    scriptPath: "ble/bridge.py",
    baseUrl: "http://127.0.0.1:8787",
    cwd: ".",
    spawnImpl() {
      spawns += 1;
      const error = new Error("missing");
      error.code = "ENOENT";
      throw error;
    },
  });

  supervisor.start();
  supervisor.start();
  assert.equal(spawns, 1);
  assert.equal(supervisor.getStatus().state, "unavailable");
  assert.match(supervisor.getStatus().lastError, /preparation script/);
});

test("unexpected exits use injectable bounded restart scheduling", () => {
  const children = [];
  const scheduled = [];
  const supervisor = new BleHelperSupervisor({
    pythonCommand: "python.exe",
    scriptPath: "ble/bridge.py",
    baseUrl: "http://127.0.0.1:8787",
    cwd: ".",
    spawnImpl() {
      const child = new FakeChild();
      children.push(child);
      return child;
    },
    restartDelaysMs: [10, 20],
    setTimer(callback, delay) {
      scheduled.push({ callback, delay });
      return scheduled.length;
    },
    clearTimer() {},
  });

  supervisor.start();
  children[0].emit("exit", 1, null);
  assert.equal(supervisor.getStatus().state, "restarting");
  assert.equal(supervisor.getStatus().restartInMs, 10);
  assert.equal(scheduled[0].delay, 10);
  scheduled[0].callback();
  assert.equal(children.length, 2);
  assert.equal(supervisor.getStatus().state, "starting");
  assert.equal(supervisor.getStatus().restartInMs, null);
});
