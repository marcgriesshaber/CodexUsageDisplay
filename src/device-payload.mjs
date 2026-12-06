import { devicePlanLabel } from "./plan-label.mjs";

export const MAX_DEVICE_PAYLOAD_BYTES = 2016;
// usage_model.h reserves 65 bytes including the terminating NUL. Keep the
// host boundary in lockstep with that fixed firmware buffer and never truncate
// an account identity silently.
export const MAX_DEVICE_ACCOUNT_LABEL_BYTES = 64;

function deviceAccountLabel(value, accountId) {
  if (
    typeof value !== "string" ||
    value.length === 0 ||
    !/^[\x20-\x7e]+$/.test(value)
  ) {
    throw new TypeError(
      `Account label for ${accountId ?? "unknown"} must be printable ASCII`,
    );
  }
  const encodedBytes = Buffer.byteLength(value, "utf8");
  if (encodedBytes > MAX_DEVICE_ACCOUNT_LABEL_BYTES) {
    throw new RangeError(
      `Account label for ${accountId ?? "unknown"} is ${encodedBytes} bytes; maximum is ${MAX_DEVICE_ACCOUNT_LABEL_BYTES}`,
    );
  }
  return value;
}

function boundedUtf8(value, maximumBytes) {
  if (typeof value !== "string" || value.length === 0) return null;
  if (Buffer.byteLength(value, "utf8") <= maximumBytes) return value;
  let result = "";
  for (const character of value) {
    if (Buffer.byteLength(result + character, "utf8") > maximumBytes) break;
    result += character;
  }
  return result || null;
}

function compactWindow(window, nowSeconds) {
  if (!window) return null;
  return {
    used: window.usedPercent,
    remaining: window.remainingPercent,
    windowMins: window.windowDurationMins,
    resetsIn:
      window.resetsAt == null
        ? null
        : Math.max(0, Math.round(window.resetsAt - nowSeconds)),
  };
}

function compactBucket(bucket, nowSeconds, includeName = false) {
  if (!bucket) return null;
  const compact = {
    primary: compactWindow(bucket.primary, nowSeconds),
  };
  if (includeName) compact.name = boundedUtf8(bucket.limitName, 39);
  return compact;
}

// The compatibility mirror above must retain the original v1 shape for older
// firmware. Account entries are additive and can use the smaller shape that the
// multi-account firmware actually renders: the preferred primary window and
// the first additional primary window. Keeping secondary/reset-at data here
// would duplicate data that the device never reads and can push four otherwise
// ordinary accounts over the shared BLE stream limit.
function compactAccountWindow(window, nowSeconds) {
  if (!window) return null;
  return {
    remaining: window.remainingPercent,
    windowMins: window.windowDurationMins,
    resetsIn:
      window.resetsAt == null
        ? null
        : Math.max(0, Math.round(window.resetsAt - nowSeconds)),
  };
}

function compactAccountBucket(bucket, nowSeconds, includeName = false) {
  if (!bucket) return null;
  const compact = {
    primary: compactAccountWindow(bucket.primary, nowSeconds),
  };
  if (includeName) compact.name = boundedUtf8(bucket.limitName, 39);
  return compact;
}

function compactAccountUsage(snapshot, status, nowSeconds, planLabel) {
  const preferredId = snapshot?.preferred?.limitId ?? null;
  const plan = snapshot?.account?.planType ?? null;
  const firstExtra = Object.values(snapshot?.buckets ?? {})
    .find((bucket) => bucket && bucket.limitId !== preferredId);
  return {
    status: status === "refreshing" && snapshot ? "ok" : status,
    capturedAt: snapshot
      ? Math.floor(Date.parse(snapshot.capturedAt) / 1000)
      : null,
    planLabel: devicePlanLabel(plan, planLabel),
    preferred: snapshot?.preferred
      ? compactAccountBucket(snapshot.preferred, nowSeconds)
      : null,
    extras: firstExtra
      ? [compactAccountBucket(firstExtra, nowSeconds, true)]
      : [],
  };
}

function compactUsage(snapshot, status, nowSeconds, planLabel) {
  const preferredId = snapshot?.preferred?.limitId ?? null;
  const plan = snapshot?.account?.planType ?? null;
  const extras = Object.values(snapshot?.buckets ?? {})
    .filter((bucket) => bucket && bucket.limitId !== preferredId)
    .slice(0, 1)
    .map((bucket) => compactBucket(bucket, nowSeconds, true));
  return {
    status: status === "refreshing" && snapshot ? "ok" : status,
    capturedAt: snapshot
      ? Math.floor(Date.parse(snapshot.capturedAt) / 1000)
      : null,
    plan: boundedUtf8(plan, 31),
    planLabel: devicePlanLabel(plan, planLabel),
    preferred: snapshot?.preferred
      ? compactBucket(snapshot.preferred, nowSeconds)
      : null,
    extras,
  };
}

export function toDevicePayload(
  snapshot,
  service,
  nowMs = Date.now(),
  { planLabel = null, accounts = null, claude = null, byteLimit = MAX_DEVICE_PAYLOAD_BYTES } = {},
) {
  const nowSeconds = Math.floor(nowMs / 1000);
  const compatiblePlanLabel = snapshot?.account?.planLabel ?? planLabel;
  const compatible = compactUsage(
    snapshot,
    service.status,
    nowSeconds,
    compatiblePlanLabel,
  );
  const payload = {
    v: 1,
    ...compatible,
    nextPollAt: service.nextPollAt
      ? Math.floor(Date.parse(service.nextPollAt) / 1000)
      : null,
    nextPollIn: service.nextPollAt
      ? Math.max(0, Math.round((Date.parse(service.nextPollAt) - nowMs) / 1000))
      : null,
  };

  if (Array.isArray(accounts)) {
    payload.accounts = accounts.map((account) => {
      const usage = account.usage ?? null;
      const accountPlanLabel = usage?.account?.planLabel ?? planLabel;
      return {
        id: account.id,
        label: deviceAccountLabel(account.label, account.id),
        ...compactAccountUsage(
          usage,
          account.status,
          nowSeconds,
          accountPlanLabel,
        ),
      };
    });
    if (payload.accounts.length > 0) {
      const accountTimes = payload.accounts
        .map((account) => account.capturedAt)
        .filter((value) => Number.isSafeInteger(value));
      const lastPollSeconds = service.lastPollAt
        ? Math.floor(Date.parse(service.lastPollAt) / 1000)
        : null;
      if (Number.isSafeInteger(lastPollSeconds)) accountTimes.push(lastPollSeconds);
      if (Number.isSafeInteger(payload.capturedAt)) {
        accountTimes.push(payload.capturedAt);
      }
      if (accountTimes.length > 0) {
        // capturedAt is also the transport generation key. Include the host
        // registry/poll generation so account deletion and non-mirror updates
        // cannot make it move backwards across Wi-Fi/BLE failover.
        payload.capturedAt = Math.max(...accountTimes);
      }
    }
  }

  const encodedBytes = Buffer.byteLength(JSON.stringify(payload), "utf8") + 1;
  if (encodedBytes > byteLimit) {
    throw new RangeError(
      `Device payload is ${encodedBytes} bytes; maximum is ${byteLimit}`,
    );
  }
  if (claude && claude.status !== 'not-installed') {
    // Additive extension: v1 firmware still sees only its original Codex accounts.
    const window = key => {
      const w = claude.windows?.[key];
      return w && (w.resets_at == null || w.resets_at > nowSeconds)
        ? [Math.round(100 - w.used_percentage), w.resets_at == null ? null : w.resets_at - nowSeconds] : null;
    };
    payload.claude = [claude.status, claude.capturedAt ?? null, window('five_hour'), window('seven_day')];
    if (Buffer.byteLength(JSON.stringify(payload)) + 1 > byteLimit) {
      // Old BLE devices have only 2016 bytes; their parser inherits the mirror's plan.
      for (const account of payload.accounts ?? []) {
        if (account.planLabel === payload.planLabel) delete account.planLabel;
        for (const extra of account.extras) if (extra.primary) delete extra.primary.windowMins;
      }
      if (Buffer.byteLength(JSON.stringify(payload)) + 1 > byteLimit) delete payload.claude;
    }
  }
  if (accounts?.length === 0 && service.lastPollAt && claude) {
    payload.capturedAt = Math.max(claude.capturedAt ?? 0, Math.floor(Date.parse(service.lastPollAt) / 1000));
    if (claude.status === 'not-installed') payload.noProviders = true;
  }
  return payload;
}
