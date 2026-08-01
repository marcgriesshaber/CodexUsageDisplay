import assert from "node:assert/strict";
import { mkdtemp, readFile, rm, writeFile } from "node:fs/promises";
import os from "node:os";
import path from "node:path";
import test from "node:test";

import {
  defaultStateDirectory,
  loadOrCreateHostIdentity,
} from "../src/host-identity.mjs";

test("creates and reuses a persistent host identity", async (context) => {
  const directory = await mkdtemp(path.join(os.tmpdir(), "codex-meter-"));
  context.after(() => rm(directory, { recursive: true, force: true }));
  const filePath = path.join(directory, "state", "host.json");
  const hostId = "host-test-1234";
  const pairingToken = "abcdefghijklmnopqrstuvwxyz_ABCDE-12345";

  const created = await loadOrCreateHostIdentity({
    filePath,
    createHostId: () => hostId,
    createPairingToken: () => pairingToken,
  });
  const loaded = await loadOrCreateHostIdentity({
    filePath,
    createHostId: () => {
      throw new Error("must not rotate an existing host ID");
    },
    createPairingToken: () => {
      throw new Error("must not rotate an existing pairing token");
    },
  });

  assert.deepEqual(loaded, created);
  const persisted = JSON.parse(await readFile(filePath, "utf8"));
  assert.equal(persisted.hostId, hostId);
  assert.equal(persisted.pairingToken, pairingToken);
});

test("fails closed instead of rotating a corrupt identity", async (context) => {
  const directory = await mkdtemp(path.join(os.tmpdir(), "codex-meter-"));
  context.after(() => rm(directory, { recursive: true, force: true }));
  const filePath = path.join(directory, "host.json");
  await writeFile(filePath, "{}\n");

  await assert.rejects(
    loadOrCreateHostIdentity({ filePath }),
    /Invalid host identity version/,
  );
});

test("rejects identities that cannot fit in the firmware protocol", async (context) => {
  const directory = await mkdtemp(path.join(os.tmpdir(), "codex-meter-"));
  context.after(() => rm(directory, { recursive: true, force: true }));
  const filePath = path.join(directory, "host.json");
  await writeFile(
    filePath,
    `${JSON.stringify({
      v: 1,
      hostId: "host.with.dot",
      pairingToken: "a".repeat(65),
      createdAt: new Date().toISOString(),
    })}\n`,
  );

  await assert.rejects(
    loadOrCreateHostIdentity({ filePath }),
    /Invalid hostId|Invalid pairing token/,
  );
});

test("uses the injected state root", () => {
  const injectedRoot = path.join("fixture", "meter-state");
  assert.equal(
    defaultStateDirectory({ METER_STATE_DIR: injectedRoot }),
    path.resolve(injectedRoot),
  );
});
