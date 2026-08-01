import assert from "node:assert/strict";
import path from "node:path";
import test from "node:test";

import { resolveCodexCommand } from "../src/resolve-codex.mjs";

function accessFrom(available) {
  return async (candidate) => {
    if (!available.has(candidate)) {
      const error = new Error("missing");
      error.code = "ENOENT";
      throw error;
    }
  };
}

test("prefers an explicit development runtime", async () => {
  const explicit = path.resolve("test-runtime", "codex.exe");
  const resolved = await resolveCodexCommand({
    env: { CODEX_EXECUTABLE: explicit },
    packageRoot: path.resolve("package"),
    platform: "win32",
    access: accessFrom(new Set([explicit])),
  });
  assert.equal(resolved, explicit);
});

test("uses only the prepared local runtime by default", async () => {
  const root = path.resolve("package");
  const prepared = path.join(root, ".runtime", "codex.exe");
  const resolved = await resolveCodexCommand({
    env: {},
    packageRoot: root,
    platform: "win32",
    access: accessFrom(new Set([prepared])),
  });
  assert.equal(resolved, prepared);
});

test("fails closed when an explicit runtime is unavailable", async () => {
  const root = path.resolve("package");
  const explicit = path.resolve("missing-runtime", "codex.exe");
  const prepared = path.join(root, ".runtime", "codex.exe");

  await assert.rejects(
    resolveCodexCommand({
      env: { CODEX_EXECUTABLE: explicit },
      packageRoot: root,
      platform: "win32",
      access: accessFrom(new Set([prepared])),
    }),
    /CODEX_EXECUTABLE is unavailable/,
  );
});

test("does not silently execute a PATH or bin candidate", async () => {
  await assert.rejects(
    resolveCodexCommand({
      env: {},
      packageRoot: path.resolve("package"),
      platform: "win32",
      access: accessFrom(new Set()),
    }),
    /prepare-windows\.ps1/,
  );
});
