import assert from "node:assert/strict";
import { mkdtemp, mkdir, rm, symlink, writeFile } from "node:fs/promises";
import os from "node:os";
import path from "node:path";
import test from "node:test";

import {
  discoverAccountProfiles,
  MAX_ACCOUNT_PROFILES,
} from "../src/account-registry.mjs";

test("discovers at most four isolated profiles without reading credential contents", async (t) => {
  const root = await mkdtemp(path.join(os.tmpdir(), "meter-accounts-"));
  t.after(() => rm(root, { recursive: true, force: true }));
  for (const id of ["zeta", "alpha", "gamma", "beta", "extra"]) {
    const profile = path.join(root, id);
    const codexHome = path.join(profile, "codex-home");
    await mkdir(codexHome, { recursive: true });
    await writeFile(path.join(codexHome, "auth.json"), "not-json-on-purpose");
    await writeFile(
      path.join(profile, "profile.json"),
      `${JSON.stringify({
        v: 1,
        displayLabel: id === "alpha" ? "Main" : null,
        planLabel: id === "alpha" ? "Pro 20x" : null,
      })}\n`,
    );
  }

  const result = await discoverAccountProfiles({
    accountsDirectory: root,
    fallbackCodexHome: path.join(root, "fallback"),
  });

  assert.equal(result.explicit, true);
  assert.equal(result.profiles.length, MAX_ACCOUNT_PROFILES);
  assert.deepEqual(result.profiles.map((profile) => profile.id), [
    "alpha",
    "beta",
    "extra",
    "gamma",
  ]);
  assert.deepEqual(result.ignoredProfileIds, ["zeta"]);
  assert.equal(result.profiles[0].displayLabel, "Main");
  assert.equal(result.profiles[0].planLabel, "PRO 20X");
});

test("falls back to the existing default CODEX_HOME when no profile is registered", async (t) => {
  const root = await mkdtemp(path.join(os.tmpdir(), "meter-fallback-"));
  t.after(() => rm(root, { recursive: true, force: true }));
  const fallback = path.join(root, "default-codex-home");
  const result = await discoverAccountProfiles({
    accountsDirectory: path.join(root, "accounts"),
    fallbackCodexHome: fallback,
  });

  assert.equal(result.explicit, false);
  assert.equal(result.profiles.length, 1);
  assert.equal(result.profiles[0].id, "default");
  assert.equal(result.profiles[0].codexHome, path.resolve(fallback));
  assert.equal(result.profiles[0].inheritEnvironment, true);
});

test("does not fall back to global credentials when an explicit profile is invalid", async (t) => {
  const root = await mkdtemp(path.join(os.tmpdir(), "meter-invalid-profile-"));
  t.after(() => rm(root, { recursive: true, force: true }));
  const profile = path.join(root, "accounts", "work");
  await mkdir(path.join(profile, "codex-home"), { recursive: true });
  await writeFile(
    path.join(profile, "profile.json"),
    '{"v":1,"displayLabel":"person@example.com"}\n',
  );

  const result = await discoverAccountProfiles({
    accountsDirectory: path.join(root, "accounts"),
    fallbackCodexHome: path.join(root, "fallback"),
  });

  assert.equal(result.explicit, true);
  assert.deepEqual(result.profiles, []);
  assert.deepEqual(result.invalidProfileIds, ["work"]);
});

test("ignores profile IDs that cannot fit in the firmware account selector", async (t) => {
  const root = await mkdtemp(path.join(os.tmpdir(), "meter-long-profile-"));
  t.after(() => rm(root, { recursive: true, force: true }));
  const tooLong = "a".repeat(33);
  await mkdir(path.join(root, tooLong, "codex-home"), { recursive: true });

  const result = await discoverAccountProfiles({
    accountsDirectory: root,
    fallbackCodexHome: path.join(root, "fallback"),
  });

  assert.equal(result.explicit, true);
  assert.deepEqual(result.profiles, []);
  assert.deepEqual(result.invalidProfileIds, [tooLong]);
});

test("rejects a display label that the firmware font cannot render", async (t) => {
  const root = await mkdtemp(path.join(os.tmpdir(), "meter-wide-label-"));
  t.after(() => rm(root, { recursive: true, force: true }));
  const profile = path.join(root, "work");
  await mkdir(path.join(profile, "codex-home"), { recursive: true });
  await writeFile(
    path.join(profile, "profile.json"),
    `${JSON.stringify({ v: 1, displayLabel: "账".repeat(22) })}\n`,
  );

  const result = await discoverAccountProfiles({
    accountsDirectory: root,
    fallbackCodexHome: path.join(root, "fallback"),
  });

  assert.equal(result.explicit, true);
  assert.deepEqual(result.profiles, []);
  assert.deepEqual(result.invalidProfileIds, ["work"]);
});

test("fails closed for a profile link that escapes the account registry", async (t) => {
  const root = await mkdtemp(path.join(os.tmpdir(), "meter-link-root-"));
  const outside = await mkdtemp(path.join(os.tmpdir(), "meter-link-outside-"));
  t.after(() => Promise.all([
    rm(root, { recursive: true, force: true }),
    rm(outside, { recursive: true, force: true }),
  ]));
  await mkdir(path.join(outside, "codex-home"), { recursive: true });
  try {
    await symlink(
      outside,
      path.join(root, "escape"),
      process.platform === "win32" ? "junction" : "dir",
    );
  } catch (error) {
    if (["EPERM", "EACCES", "ENOTSUP"].includes(error.code)) {
      t.skip(`directory links are unavailable: ${error.code}`);
      return;
    }
    throw error;
  }

  const result = await discoverAccountProfiles({
    accountsDirectory: root,
    fallbackCodexHome: path.join(root, "fallback"),
  });

  assert.equal(result.explicit, true);
  assert.deepEqual(result.profiles, []);
  assert.deepEqual(result.invalidProfileIds, ["escape"]);
});
