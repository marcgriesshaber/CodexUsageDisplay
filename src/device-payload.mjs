import { devicePlanLabel } from "./plan-label.mjs";

function compactWindow(window, nowSeconds) {
  if (!window) return null;
  return {
    used: window.usedPercent,
    remaining: window.remainingPercent,
    windowMins: window.windowDurationMins,
    resetsAt: window.resetsAt,
    resetsIn:
      window.resetsAt == null
        ? null
        : Math.max(0, Math.round(window.resetsAt - nowSeconds)),
  };
}

function compactBucket(bucket, nowSeconds) {
  return {
    id: bucket.limitId,
    name: bucket.limitName,
    primary: compactWindow(bucket.primary, nowSeconds),
    secondary: compactWindow(bucket.secondary, nowSeconds),
  };
}

export function toDevicePayload(
  snapshot,
  service,
  nowMs = Date.now(),
  { planLabel = null } = {},
) {
  const nowSeconds = Math.floor(nowMs / 1000);
  const preferredId = snapshot?.preferred?.limitId ?? null;
  const plan = snapshot?.account?.planType ?? null;
  const status = service.status === "refreshing" && snapshot
    ? "ok"
    : service.status;
  const extras = Object.values(snapshot?.buckets ?? {})
    .filter((bucket) => bucket?.limitId !== preferredId)
    .map((bucket) => compactBucket(bucket, nowSeconds));

  return {
    v: 1,
    status,
    capturedAt: snapshot ? Math.floor(Date.parse(snapshot.capturedAt) / 1000) : null,
    nextPollAt: service.nextPollAt
      ? Math.floor(Date.parse(service.nextPollAt) / 1000)
      : null,
    nextPollIn: service.nextPollAt
      ? Math.max(0, Math.round((Date.parse(service.nextPollAt) - nowMs) / 1000))
      : null,
    plan,
    planLabel: devicePlanLabel(plan, planLabel),
    preferred: snapshot?.preferred
      ? compactBucket(snapshot.preferred, nowSeconds)
      : null,
    extras,
  };
}
