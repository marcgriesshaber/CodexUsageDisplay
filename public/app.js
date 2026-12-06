const LEGACY_ACCOUNT_ID = "legacy";

function nonEmptyText(value, fallback) {
  return typeof value === "string" && value.trim() ? value.trim() : fallback;
}

export function accountsFromPayload(payload) {
  if (Array.isArray(payload?.accounts)) {
    const usedIds = new Set();
    return payload.accounts.map((account, index) => {
      let id = nonEmptyText(account?.id, `account-${index + 1}`);
      if (usedIds.has(id)) id = `${id}-${index + 1}`;
      usedIds.add(id);
      return {
        id,
        // The top-level label already applies an explicit profile alias when
        // configured. Fall back to the validated account/read email for
        // additive payloads produced by older host revisions.
        label: nonEmptyText(
          account?.label,
          nonEmptyText(account?.usage?.account?.email, id),
        ),
        status: nonEmptyText(account?.status, "error"),
        usage: account?.usage ?? null,
        lastError: nonEmptyText(account?.lastError, null),
      };
    });
  }

  const usage = payload?.usage ?? null;
  const id = nonEmptyText(usage?.account?.id, LEGACY_ACCOUNT_ID);
  return [{
    id,
    label: nonEmptyText(
      usage?.account?.label,
      nonEmptyText(
        usage?.account?.email,
        id === LEGACY_ACCOUNT_ID ? "当前账号" : id,
      ),
    ),
    status: nonEmptyText(payload?.service?.status, usage ? "ok" : "error"),
    usage,
    lastError: nonEmptyText(payload?.service?.lastError, null),
  }];
}

export function reconcileSelectedAccountId(accounts, selectedId) {
  if (accounts.some((account) => account.id === selectedId)) return selectedId;
  return accounts[0]?.id ?? null;
}

export function adjacentAccountId(accounts, selectedId, direction) {
  const current = reconcileSelectedAccountId(accounts, selectedId);
  if (!current || accounts.length <= 1) return current;
  const index = accounts.findIndex((account) => account.id === current);
  const offset = direction < 0 ? -1 : 1;
  return accounts[(index + offset + accounts.length) % accounts.length].id;
}

export function accountPosition(accounts, selectedId) {
  const index = accounts.findIndex((account) => account.id === selectedId);
  return index < 0 ? null : { index: index + 1, total: accounts.length };
}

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

function statusPresentation(status) {
  switch (status) {
    case "ok":
      return { text: "实时", className: "status ok" };
    case "refreshing":
      return { text: "更新中", className: "status pending" };
    case "stale":
      return { text: "缓存", className: "status stale" };
    case "starting":
      return { text: "等待中", className: "status pending" };
    default:
      return { text: "异常", className: "status error" };
  }
}

export function initializeDashboard() {
  const elements = {
    planTitle: document.getElementById("plan-title"),
    status: document.getElementById("status"),
    accountPrev: document.getElementById("account-prev"),
    accountNext: document.getElementById("account-next"),
    accountIdentity: document.getElementById("account-identity"),
    accountLabel: document.getElementById("account-label"),
    accountId: document.getElementById("account-id"),
    accountPosition: document.getElementById("account-position"),
    accountMessage: document.getElementById("account-message"),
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
  let accounts = [];
  let selectedAccountId = null;
  let pairingToken = null;

  function setMessage(text) {
    elements.accountMessage.textContent = text ?? "";
    elements.accountMessage.hidden = !text;
  }

  function clearUsage() {
    elements.planTitle.textContent = "Codex 额度";
    elements.remaining.textContent = "--";
    elements.used.textContent = "已使用 --%";
    elements.window.textContent = "额度窗口";
    elements.reset.textContent = "重置时间 --";
    elements.ring.style.setProperty("--used", "0deg");
    elements.bar.style.width = "0%";
    elements.captured.textContent = "尚未同步";
    elements.extraName.textContent = "附加额度";
    elements.extraRemaining.textContent = "--%";
    elements.extraReset.textContent = "等待数据";
  }

  function renderSelectedAccount() {
    selectedAccountId = reconcileSelectedAccountId(accounts, selectedAccountId);
    const selected = accounts.find((account) => account.id === selectedAccountId) ?? null;
    const position = accountPosition(accounts, selectedAccountId);
    const multiple = accounts.length > 1;

    elements.accountPrev.hidden = !multiple;
    elements.accountNext.hidden = !multiple;
    elements.accountPrev.disabled = !multiple;
    elements.accountNext.disabled = !multiple;
    elements.accountPosition.hidden = !multiple;
    elements.accountIdentity.style.gridColumn = multiple ? "2" : "1 / -1";
    elements.accountPosition.textContent = multiple && position
      ? `${position.index}/${position.total}`
      : "";
    elements.accountLabel.textContent = selected?.label ?? "未找到账号";
    elements.accountId.textContent = selected?.id ?? "--";

    const presentation = statusPresentation(selected?.status ?? "error");
    elements.status.textContent = presentation.text;
    elements.status.className = presentation.className;
    clearUsage();
    if (selected?.id === '@claude') elements.planTitle.textContent = 'Claude 额度';

    const usage = selected?.usage;
    if (!selected) {
      setMessage("没有可显示的账号，请先注册账号或检查主机服务。");
      return;
    }
    if (!usage) {
      setMessage(selected.lastError
        ? `账号读取失败：${selected.lastError}`
        : "该账号尚无可显示的额度数据。");
      return;
    }

    const primary = usage.preferred?.primary;
    const extra = Object.values(usage.buckets ?? {}).find(
      (bucket) => bucket.limitId !== usage.preferred?.limitId,
    );
    const plan = usage.account?.planType;
    elements.planTitle.textContent = plan
      ? `${String(plan).toUpperCase()} · Codex 额度`
      : selected.id === '@claude' ? 'Claude 额度' : "Codex 额度";
    elements.captured.textContent = ageText(usage.capturedAt);

    if (primary) {
      const remaining = Number(primary.remainingPercent);
      const used = Number(primary.usedPercent);
      const safeRemaining = Number.isFinite(remaining) ? Math.max(0, remaining) : null;
      const safeUsed = Number.isFinite(used) ? Math.min(100, Math.max(0, used)) : null;
      elements.remaining.textContent = safeRemaining == null ? "--" : Math.round(safeRemaining);
      elements.used.textContent = safeUsed == null
        ? "已使用 --%"
        : `已使用 ${Math.round(safeUsed)}%`;
      elements.window.textContent = primary.windowDurationMins
        ? `${primary.windowDurationMins / 1440} 天窗口`
        : "额度窗口";
      elements.reset.textContent = `重置于 ${timeText(primary.resetsAt)}`;
      elements.ring.style.setProperty("--used", `${(safeUsed ?? 0) * 3.6}deg`);
      elements.bar.style.width = `${safeUsed ?? 0}%`;
    }

    elements.extraName.textContent = extra?.limitName ?? extra?.limitId ?? "附加额度";
    elements.extraRemaining.textContent = extra?.primary
      ? `${Math.round(extra.primary.remainingPercent)}%`
      : "--%";
    elements.extraReset.textContent = extra?.primary?.resetsAt
      ? `重置于 ${timeText(extra.primary.resetsAt)}`
      : "暂无独立窗口";

    if (selected.status === "stale") {
      setMessage(selected.lastError
        ? `当前显示缓存数据：${selected.lastError}`
        : "当前显示该账号的缓存数据。");
    } else if (!primary) {
      setMessage("该账号没有可显示的主要额度窗口。");
    } else {
      setMessage(null);
    }
  }

  function render(payload) {
    latest = payload;
    accounts = accountsFromPayload(payload);
    selectedAccountId = reconcileSelectedAccountId(accounts, selectedAccountId);
    renderSelectedAccount();
  }

  async function refresh() {
    try {
      const response = await fetch("/api/usage", { cache: "no-store" });
      const payload = await response.json();
      if (!response.ok && !Array.isArray(payload.accounts) && !payload.usage) {
        throw new Error(`HTTP ${response.status}`);
      }
      render(payload);
    } catch {
      latest = null;
      const selected = accounts.find((account) => account.id === selectedAccountId);
      accounts = selected
        ? [{ ...selected, status: "error", usage: null, lastError: "主机服务离线" }]
        : [];
      renderSelectedAccount();
      elements.status.textContent = "离线";
      elements.status.className = "status error";
    }
  }

  function updateClock() {
    const selected = accounts.find((account) => account.id === selectedAccountId);
    elements.captured.textContent = ageText(selected?.usage?.capturedAt);
    const next = Date.parse(latest?.service?.nextPollAt);
    elements.nextPoll.textContent = "每分钟自动刷新";
    if (Number.isFinite(next)) {
      const seconds = Math.max(0, Math.ceil((next - Date.now()) / 1000));
      elements.nextPoll.textContent = `${seconds} 秒后刷新`;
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

  elements.accountPrev.addEventListener("click", () => {
    selectedAccountId = adjacentAccountId(accounts, selectedAccountId, -1);
    renderSelectedAccount();
  });
  elements.accountNext.addEventListener("click", () => {
    selectedAccountId = adjacentAccountId(accounts, selectedAccountId, 1);
    renderSelectedAccount();
  });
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

  void refresh();
  void refreshHostIdentity();
  setInterval(refresh, 5_000);
  setInterval(updateClock, 1_000);

  return { refresh, render };
}

if (typeof document !== "undefined") {
  initializeDashboard();
}
