import { mkdir, readFile, readdir, realpath, stat } from "node:fs/promises";
import os from "node:os";
import path from "node:path";

import { normalizePlanLabelOverride } from "./plan-label.mjs";

export const MAX_ACCOUNT_PROFILES = 4;
// The firmware stores the stable ID in a 33-byte buffer (32 ASCII characters
// plus NUL), so reject longer directory names at the host boundary.
const PROFILE_ID_PATTERN = /^[A-Za-z0-9][A-Za-z0-9._-]{0,31}$/;
const DISPLAY_LABEL_MAX_LENGTH = 32;
const DISPLAY_LABEL_PATTERN = /^[\x20-\x7e]+$/;

function safeDisplayLabel(value, source) {
  if (value == null || value === "") return null;
  if (typeof value !== "string") {
    throw new Error(`displayLabel in ${source} must be a string`);
  }
  const label = value.trim();
  if (
    label.length === 0 ||
    label.length > DISPLAY_LABEL_MAX_LENGTH ||
    !DISPLAY_LABEL_PATTERN.test(label) ||
    label.includes("@") ||
    /[\u0000-\u001f\u007f]/.test(label)
  ) {
    throw new Error(
      `displayLabel in ${source} must contain 1-${DISPLAY_LABEL_MAX_LENGTH} printable ASCII non-email characters`,
    );
  }
  return label;
}

async function fileFingerprint(filePath) {
  try {
    const info = await stat(filePath, { bigint: true });
    return `${path.basename(filePath)}:${info.size}:${info.mtimeNs}`;
  } catch (error) {
    if (error.code === "ENOENT") return `${path.basename(filePath)}:missing`;
    throw error;
  }
}

async function runtimeFingerprint(codexHome) {
  // Deliberately inspect metadata only. Credentials are never opened, parsed,
  // copied, or logged by the meter.
  const parts = await Promise.all([
    fileFingerprint(path.join(codexHome, "auth.json")),
    fileFingerprint(path.join(codexHome, "config.toml")),
  ]);
  return parts.join("|");
}

async function readProfileMetadata(profileDirectory) {
  const filePath = path.join(profileDirectory, "profile.json");
  let text;
  try {
    text = await readFile(filePath, "utf8");
  } catch (error) {
    if (error.code === "ENOENT") {
      return { displayLabel: null, planLabel: null, fingerprint: "profile.json:missing" };
    }
    throw error;
  }

  let value;
  try {
    value = JSON.parse(text);
  } catch {
    throw new Error(`Invalid JSON in ${filePath}`);
  }
  if (!value || value.v !== 1) {
    throw new Error(`Invalid profile metadata version in ${filePath}`);
  }
  return {
    displayLabel: safeDisplayLabel(value.displayLabel, filePath),
    planLabel: normalizePlanLabelOverride(value.planLabel ?? null),
    fingerprint: await fileFingerprint(filePath),
  };
}

function isInside(parent, child) {
  const relative = path.relative(parent, child);
  return relative !== "" && !relative.startsWith("..") && !path.isAbsolute(relative);
}

export function defaultAccountsDirectory({ stateDirectory, env = process.env }) {
  return env.METER_ACCOUNTS_DIR
    ? path.resolve(env.METER_ACCOUNTS_DIR)
    : path.join(stateDirectory, "accounts");
}

export function defaultCodexHome(env = process.env) {
  return env.CODEX_HOME
    ? path.resolve(env.CODEX_HOME)
    : path.join(os.homedir(), ".codex");
}

export async function discoverAccountProfiles({
  accountsDirectory,
  fallbackCodexHome = defaultCodexHome(),
  maxAccounts = MAX_ACCOUNT_PROFILES,
}) {
  await mkdir(accountsDirectory, { recursive: true });
  const canonicalRoot = await realpath(accountsDirectory);
  const entries = await readdir(canonicalRoot, { withFileTypes: true });
  const profileEntries = entries.filter(
    (entry) => entry.isDirectory() || entry.isSymbolicLink(),
  );
  const invalidEntryIds = profileEntries
    .filter((entry) =>
      !PROFILE_ID_PATTERN.test(entry.name) &&
      !entry.name.startsWith(".pending-"))
    .map((entry) => entry.name)
    .sort((left, right) => left.localeCompare(right, "en"));
  const candidates = profileEntries
    .filter((entry) => PROFILE_ID_PATTERN.test(entry.name))
    .sort((left, right) => left.name.localeCompare(right.name, "en"));

  const profiles = [];
  const invalidProfiles = [...invalidEntryIds];
  for (const entry of candidates) {
    const profileDirectory = path.join(canonicalRoot, entry.name);
    let canonicalProfile;
    try {
      canonicalProfile = await realpath(profileDirectory);
    } catch {
      invalidProfiles.push(entry.name);
      continue;
    }
    if (!isInside(canonicalRoot, canonicalProfile)) {
      invalidProfiles.push(entry.name);
      continue;
    }
    const codexHome = path.join(canonicalProfile, "codex-home");
    let canonicalCodexHome;
    try {
      canonicalCodexHome = await realpath(codexHome);
    } catch (error) {
      if (error.code === "ENOENT") {
        invalidProfiles.push(entry.name);
        continue;
      }
      throw error;
    }
    if (!isInside(canonicalProfile, canonicalCodexHome)) {
      invalidProfiles.push(entry.name);
      continue;
    }
    try {
      const metadata = await readProfileMetadata(canonicalProfile);
      profiles.push({
        id: entry.name,
        codexHome: canonicalCodexHome,
        inheritEnvironment: false,
        displayLabel: metadata.displayLabel,
        planLabel: metadata.planLabel,
        fingerprint: `${metadata.fingerprint}|${await runtimeFingerprint(canonicalCodexHome)}`,
      });
    } catch {
      invalidProfiles.push(entry.name);
    }
  }

  if (
    profiles.length === 0 &&
    candidates.length === 0 &&
    invalidProfiles.length === 0
  ) {
    const codexHome = path.resolve(fallbackCodexHome);
    return {
      explicit: false,
      profiles: [{
        id: "default",
        codexHome,
        inheritEnvironment: true,
        displayLabel: null,
        planLabel: null,
        fingerprint: await runtimeFingerprint(codexHome),
      }],
      ignoredProfileIds: [],
      invalidProfileIds: invalidProfiles,
    };
  }

  return {
    explicit: true,
    profiles: profiles.slice(0, maxAccounts),
    ignoredProfileIds: profiles.slice(maxAccounts).map((profile) => profile.id),
    invalidProfileIds: invalidProfiles,
  };
}
