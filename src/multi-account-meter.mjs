import { failurePollDelayMs, validatePollInterval } from "./poll-schedule.mjs";

function isoTime(value) {
  return value == null ? null : new Date(value).toISOString();
}



function decorateSnapshot(snapshot, profile) {
  if (!snapshot) return null;
  const identity = snapshot.account;
  const label = profile.displayLabel ?? profile.id;
  return {
    ...snapshot,
    account: identity
      ? {
          ...identity,
          email: null,
          id: profile.id,
          label,
          planLabel: profile.planLabel,
        }
      : {
          id: profile.id,
          type: null,
          planType: null,
          emailPresent: false,
          email: null,
          label,
          planLabel: profile.planLabel,
        },
  };
}

function hasRenderableUsage(snapshot) {
  const primary = snapshot?.preferred?.primary;
  return Boolean(
    primary &&
    (Number.isFinite(primary.usedPercent) ||
      Number.isFinite(primary.remainingPercent)),
  );
}

function createEntry(profile) {
  return {
    profile,
    client: null,
    identity: null,
    snapshot: null,
    status: "starting",
    lastError: null,
    lastPollAtMs: null,
    lastIdentityAtMs: null,
    nextEligibleAtMs: 0,
    consecutiveFailures: 0,
    needsInitialPoll: true,
  };
}

export class MultiAccountMeter {
  constructor({
    discoverProfiles,
    createClient,
    readUsage,
    pollIntervalMs,
    identityRefreshMs = null,
    now = Date.now,
    invalidate = () => {},
  }) {
    if (typeof discoverProfiles !== "function") {
      throw new Error("Multi-account meter requires profile discovery");
    }
    if (typeof createClient !== "function" || typeof readUsage !== "function") {
      throw new Error("Multi-account meter requires client and usage factories");
    }
    validatePollInterval(pollIntervalMs);
    const effectiveIdentityRefreshMs = identityRefreshMs ?? pollIntervalMs;
    if (
      !Number.isSafeInteger(effectiveIdentityRefreshMs) ||
      effectiveIdentityRefreshMs < pollIntervalMs
    ) {
      throw new Error("Identity refresh interval must be an integer at least as large as polling");
    }
    this.discoverProfiles = discoverProfiles;
    this.createClient = createClient;
    this.readUsage = readUsage;
    this.pollIntervalMs = pollIntervalMs;
    // account/read uses refreshToken:false and is therefore a local identity
    // check, not an OAuth refresh. Run it whenever this account is due so a
    // default CODEX_HOME/keyring account switch cannot retain the old label.
    this.identityRefreshMs = effectiveIdentityRefreshMs;
    this.now = now;
    this.invalidate = invalidate;
    this.entries = new Map();
    this.profileOrder = [];
    this.roundRobinIndex = 0;
    this.discovery = {
      explicit: false,
      ignoredProfileIds: [],
      invalidProfileIds: [],
    };
    this.polling = false;
  }

  async poll() {
    if (this.polling) return this.getState();
    this.polling = true;
    try {
      await this.#reconcile();
      const initialEntries = this.profileOrder
        .map((id) => this.entries.get(id))
        .filter((entry) => entry.needsInitialPoll);

      if (initialEntries.length > 0) {
        // Initial registration is bounded to four profiles and intentionally
        // serial. Steady-state ticks below issue work for at most one account.
        for (const entry of initialEntries) {
          await this.#pollEntry(entry);
        }
      } else {
        const selected = this.#nextDueEntry(this.now());
        if (selected) await this.#pollEntry(selected);
      }
    } finally {
      this.polling = false;
    }
    return this.getState();
  }

  getState() {
    const accounts = this.profileOrder.map((id) => {
      const entry = this.entries.get(id);
      const label =
        entry.snapshot?.account?.label ??
        entry.profile.displayLabel ??
        entry.profile.id;
      return {
        id: entry.profile.id,
        connected: entry.connected === true,
        label,
        status: entry.status,
        usage: entry.snapshot,
        lastError: entry.lastError,
        lastPollAt: isoTime(entry.lastPollAtMs),
        nextPollAt: isoTime(entry.nextEligibleAtMs),
        consecutiveFailures: entry.consecutiveFailures,
      };
    });
    // The v1 compatibility mirror must contain a usable primary window. Keep
    // no-data accounts in accounts[] for identity/status display, but never let
    // one hide a later healthy account from old firmware.
    const compatibleAccount =
      accounts.find(
        (account) => account.status === "ok" && hasRenderableUsage(account.usage),
      ) ??
      accounts.find((account) => hasRenderableUsage(account.usage));
    const snapshot = compatibleAccount?.usage ?? null;
    const failures = accounts.filter((account) => account.status !== "ok");
    let status = "starting";
    if (snapshot && failures.length === 0) status = "ok";
    else if (snapshot) status = "stale";
    else if (accounts.length > 0 && accounts.every((account) => account.status === "error")) {
      status = "error";
    }
    else if (
      accounts.length === 0 &&
      (this.discovery.invalidProfileIds.length > 0 ||
        this.discovery.ignoredProfileIds.length > 0)
    ) {
      status = "error";
    }
    if (this.polling && snapshot && status === "ok") status = "refreshing";

    return {
      status,
      snapshot,
      accounts,
      explicitProfiles: this.discovery.explicit,
      ignoredProfileIds: [...this.discovery.ignoredProfileIds],
      invalidProfileIds: [...this.discovery.invalidProfileIds],
    };
  }

  async stop() {
    const clients = [...this.entries.values()]
      .map((entry) => entry.client)
      .filter(Boolean);
    this.entries.clear();
    this.profileOrder = [];
    await Promise.allSettled(clients.map((client) => client.stop()));
  }

  async #reconcile() {
    const discovery = await this.discoverProfiles();
    this.discovery = discovery;
    const desiredIds = new Set(discovery.profiles.map((profile) => profile.id));

    for (const [id, entry] of this.entries) {
      if (desiredIds.has(id)) continue;
      if (entry.client) await entry.client.stop();
      this.entries.delete(id);
    }

    for (const profile of discovery.profiles) {
      const existing = this.entries.get(profile.id);
      if (!existing) {
        this.entries.set(profile.id, createEntry(profile));
        continue;
      }
      if (existing.profile.fingerprint !== profile.fingerprint) {
        if (existing.client) await existing.client.stop();
        existing.client = null;
        existing.profile = profile;
        existing.identity = null;
        existing.connected = false;
        existing.snapshot = null;
        existing.status = "starting";
        existing.lastError = null;
        existing.nextEligibleAtMs = 0;
        existing.consecutiveFailures = 0;
        existing.needsInitialPoll = true;
      } else {
        existing.profile = profile;
      }
    }

    this.profileOrder = discovery.profiles.map((profile) => profile.id);
    if (this.roundRobinIndex >= this.profileOrder.length) this.roundRobinIndex = 0;
  }

  #nextDueEntry(nowMs) {
    const count = this.profileOrder.length;
    if (count === 0) return null;
    for (let offset = 0; offset < count; offset += 1) {
      const index = (this.roundRobinIndex + offset) % count;
      const entry = this.entries.get(this.profileOrder[index]);
      if (entry.nextEligibleAtMs <= nowMs) {
        this.roundRobinIndex = (index + 1) % count;
        return entry;
      }
    }
    return null;
  }

  async #pollEntry(entry) {
    const startedAtMs = this.now();
    entry.needsInitialPoll = false;
    entry.status = entry.snapshot ? "refreshing" : "starting";
    entry.lastPollAtMs = startedAtMs;
    try {
      if (!entry.client) {
        entry.client = this.createClient(entry.profile);
        await entry.client.start();
      }
      const refreshIdentity =
        !entry.identity ||
        entry.lastIdentityAtMs == null ||
        startedAtMs - entry.lastIdentityAtMs >= this.identityRefreshMs;
      const snapshot = await this.readUsage(entry.client, {
        account: refreshIdentity ? null : entry.identity,
        observeOwner: owner => {
          entry.connected = Boolean(owner?.email && owner.type === 'chatgpt');
          if (entry.snapshot && (!owner?.email || owner.email !== entry.identity?.email || owner.type !== entry.identity?.type)) {
            entry.snapshot = null;
            entry.status = 'starting';
            this.invalidate();
          }
        },
      });
      entry.identity = snapshot.account;
      if (refreshIdentity) entry.lastIdentityAtMs = startedAtMs;
      entry.snapshot = decorateSnapshot(snapshot, entry.profile);
      entry.status = "ok";
      entry.lastError = null;
      entry.consecutiveFailures = 0;
      entry.nextEligibleAtMs = startedAtMs + this.pollIntervalMs;
    } catch (error) {
      entry.identity = entry.snapshot = null;
      entry.status = "error";
      entry.lastError = "Codex usage unavailable";
      entry.consecutiveFailures += 1;
      entry.nextEligibleAtMs =
        startedAtMs +
        failurePollDelayMs(this.pollIntervalMs, entry.consecutiveFailures);
      if (entry.client) await entry.client.stop().catch(() => {});
      entry.client = null;
    }
  }
}
