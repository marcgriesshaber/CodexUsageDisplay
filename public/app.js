const elements = {
  planTitle: document.getElementById("plan-title"),
  status: document.getElementById("status"),
  remaining: document.getElementById("remaining"),
  window: document.getElementById("window"),
  used: document.getElementById("used"),
  reset: document.getElementById("reset"),
  captured: document.getElementById("captured"),
  bar: document.getElementById("bar"),
  ring: document.getElementById("ring"),
  extraName: document.getElementById("extra-name"),
  extraRemaining: document.getElementById("extra-remaining"),
  extraReset: document.getElementById("extra-reset"),
  nextPoll: document.getElementById("next-poll"),
  hostId: document.getElementById("host-id"),
  pairingToken: document.getElementById("pairing-token"),
  copyToken: document.getElementById("copy-token"),
};

let latest = null;
let pairingToken = null;

function timeText(epochSeconds) {
  if (!epochSeconds) return "--";
  return new Intl.DateTimeFormat("zh-CN", {
    month: "numeric",
    day: "numeric",
    hour: "2-digit",
    minute: "2-digit",
  }).format(new Date(epochSeconds * 1000));
}

function ageText(isoText) {
  if (!isoText) return "尚未同步";
  const seconds = Math.max(0, Math.floor((Date.now() - Date.parse(isoText)) / 1000));
  if (seconds < 5) return "刚刚同步";
  if (seconds < 60) return `${seconds} 秒前同步`;
  return `${Math.floor(seconds / 60)} 分钟前同步`;
}

function render(payload) {
  latest = payload;
  const { service, usage } = payload;
  const primary = usage?.preferred?.primary;
  const extra = Object.values(usage?.buckets ?? {}).find(
    (bucket) => bucket.limitId !== usage?.preferred?.limitId,
  );
  const plan = usage?.account?.planType;

  elements.planTitle.textContent = plan
    ? `${String(plan).toUpperCase()} · Codex 额度`
    : "Codex 额度";
  elements.status.textContent =
    service.status === "ok" ? "实时" : service.status === "stale" ? "缓存" : "异常";
  elements.status.className = `status ${service.status === "ok" ? "ok" : "error"}`;

  const remaining = primary?.remainingPercent ?? 0;
  const used = primary?.usedPercent ?? 0;
  elements.remaining.textContent = Math.round(remaining);
  elements.used.textContent = `已使用 ${Math.round(used)}%`;
  elements.window.textContent = primary?.windowDurationMins
    ? `${primary.windowDurationMins / 1440} 天窗口`
    : "额度窗口";
  elements.reset.textContent = `重置于 ${timeText(primary?.resetsAt)}`;
  elements.ring.style.setProperty("--used", `${Math.min(100, used) * 3.6}deg`);
  elements.bar.style.width = `${Math.min(100, used)}%`;

  elements.captured.textContent = ageText(usage?.capturedAt);
  elements.extraName.textContent = extra?.limitName ?? extra?.limitId ?? "附加额度";
  elements.extraRemaining.textContent = extra?.primary
    ? `${Math.round(extra.primary.remainingPercent)}%`
    : "--%";
  elements.extraReset.textContent = extra?.primary?.resetsAt
    ? `重置于 ${timeText(extra.primary.resetsAt)}`
    : "暂无独立窗口";
}

async function refresh() {
  try {
    const response = await fetch("/api/usage", { cache: "no-store" });
    const payload = await response.json();
    render(payload);
  } catch {
    elements.status.textContent = "离线";
    elements.status.className = "status error";
  }
}

function updateClock() {
  if (latest) {
    elements.captured.textContent = ageText(latest.usage?.capturedAt);
    const next = Date.parse(latest.service?.nextPollAt);
    if (Number.isFinite(next)) {
      const seconds = Math.max(0, Math.ceil((next - Date.now()) / 1000));
      elements.nextPoll.textContent = `${seconds} 秒后刷新`;
    }
  }
}

async function refreshHostIdentity() {
  try {
    const response = await fetch("/api/host", { cache: "no-store" });
    if (!response.ok) throw new Error(`HTTP ${response.status}`);
    const identity = await response.json();
    pairingToken = identity.pairingToken;
    elements.hostId.textContent = identity.hostId;
    elements.pairingToken.textContent = identity.pairingToken;
    elements.copyToken.disabled = false;
  } catch {
    elements.hostId.textContent = "不可用";
    elements.pairingToken.textContent = "不可用";
    elements.copyToken.disabled = true;
  }
}

elements.copyToken.addEventListener("click", async () => {
  if (!pairingToken) return;
  try {
    await navigator.clipboard.writeText(pairingToken);
    elements.copyToken.textContent = "已复制";
    setTimeout(() => {
      elements.copyToken.textContent = "复制令牌";
    }, 1_500);
  } catch {
    elements.copyToken.textContent = "复制失败";
  }
});

await refresh();
await refreshHostIdentity();
setInterval(refresh, 5_000);
setInterval(updateClock, 1_000);
