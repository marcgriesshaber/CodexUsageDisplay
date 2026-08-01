import { randomBytes, randomUUID } from "node:crypto";
import { link, mkdir, readFile, rm, writeFile } from "node:fs/promises";
import os from "node:os";
import path from "node:path";

const HOST_ID_PATTERN = /^[a-zA-Z0-9_-]{8,64}$/;
const TOKEN_PATTERN = /^[a-zA-Z0-9_-]{32,64}$/;

export function defaultStateDirectory(env = process.env) {
  if (env.METER_STATE_DIR) return path.resolve(env.METER_STATE_DIR);
  if (env.LOCALAPPDATA) return path.join(env.LOCALAPPDATA, "CodexUsageMeter");
  if (env.XDG_STATE_HOME) {
    return path.join(env.XDG_STATE_HOME, "codex-usage-meter");
  }
  return path.join(os.homedir(), ".local", "state", "codex-usage-meter");
}

function validateIdentity(identity, source) {
  if (!identity || identity.v !== 1) {
    throw new Error(`Invalid host identity version in ${source}`);
  }
  if (
    typeof identity.hostId !== "string" ||
    !HOST_ID_PATTERN.test(identity.hostId)
  ) {
    throw new Error(`Invalid hostId in ${source}`);
  }
  if (
    typeof identity.pairingToken !== "string" ||
    !TOKEN_PATTERN.test(identity.pairingToken)
  ) {
    throw new Error(`Invalid pairing token in ${source}`);
  }
  return {
    v: 1,
    hostId: identity.hostId,
    pairingToken: identity.pairingToken,
    createdAt:
      typeof identity.createdAt === "string" ? identity.createdAt : null,
  };
}

async function readIdentity(filePath) {
  const text = await readFile(filePath, "utf8");
  let parsed;
  try {
    parsed = JSON.parse(text);
  } catch {
    throw new Error(`Host identity file is not valid JSON: ${filePath}`);
  }
  return validateIdentity(parsed, filePath);
}

export async function loadOrCreateHostIdentity(options = {}) {
  const stateDirectory =
    options.stateDirectory ?? defaultStateDirectory(options.env);
  const filePath = options.filePath ?? path.join(stateDirectory, "host.json");

  try {
    return await readIdentity(filePath);
  } catch (error) {
    if (error.code !== "ENOENT") throw error;
  }

  const identity = validateIdentity(
    {
      v: 1,
      hostId: (options.createHostId ?? randomUUID)(),
      pairingToken: (
        options.createPairingToken ??
        (() => randomBytes(32).toString("base64url"))
      )(),
      createdAt: new Date().toISOString(),
    },
    "generated identity",
  );

  await mkdir(path.dirname(filePath), { recursive: true });
  const temporaryPath = `${filePath}.${process.pid}.${randomBytes(6).toString("hex")}.tmp`;

  try {
    await writeFile(temporaryPath, `${JSON.stringify(identity, null, 2)}\n`, {
      encoding: "utf8",
      flag: "wx",
      mode: 0o600,
    });

    try {
      await link(temporaryPath, filePath);
      return identity;
    } catch (error) {
      if (error.code !== "EEXIST") throw error;
      return await readIdentity(filePath);
    }
  } finally {
    await rm(temporaryPath, { force: true });
  }
}
