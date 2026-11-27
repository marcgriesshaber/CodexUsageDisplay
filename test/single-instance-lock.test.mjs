import assert from "node:assert/strict";
import { mkdtemp, rm } from "node:fs/promises";
import os from "node:os";
import path from "node:path";
import test from "node:test";

import { acquireSingleInstanceLock } from "../src/single-instance-lock.mjs";

async function withTempDirectory(callback) {
  const directory = await mkdtemp(path.join(os.tmpdir(), "codex-meter-lock-"));
  try {
    await callback(directory);
  } finally {
    await rm(directory, { recursive: true, force: true });
  }
}

test("the OS atomically blocks a second instance and releases on close", { skip: process.platform !== "win32" && "requires Windows named pipes" }, async () => {
  await withTempDirectory(async (stateDirectory) => {
    const first = await acquireSingleInstanceLock({ stateDirectory });
    await assert.rejects(
      acquireSingleInstanceLock({ stateDirectory }),
      (error) => error.code === "EALREADYRUNNING",
    );
    await first.release();
    const second = await acquireSingleInstanceLock({ stateDirectory });
    assert.equal(second.pipeName, first.pipeName);
    await second.release();
  });
});

test("rejects unsupported platforms instead of using stale PID files", async () => {
  await assert.rejects(
    acquireSingleInstanceLock({ stateDirectory: ".", platform: "linux" }),
    /requires Windows/,
  );
});
