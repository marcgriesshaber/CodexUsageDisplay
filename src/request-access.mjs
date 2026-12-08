import { createHash, createHmac, timingSafeEqual } from "node:crypto";

const NONCE_PATTERN = /^[a-f0-9]{32}$/;
const SIGNATURE_PATTERN = /^[a-f0-9]{64}$/;
const HMAC_DOMAIN = "codex-meter-v2";
const STABLE_VERSION = /^(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)$/;

export function stableVersion(value) {
  return typeof value === 'string' && value.length < 32 && STABLE_VERSION.test(value);
}

// Additional proof leaves existing quota reads compatible with pre-sync firmware and hosts.
export function authenticatedDisplayRelease({ nonce, pairingToken, release, proof }) {
  if (!isValidDeviceNonce(nonce) || !stableVersion(release)) return null;
  const expected = hmacHex(pairingToken, `${HMAC_DOMAIN}\nrelease\n${nonce}\n${release}`);
  return safeHexEqual(proof, expected) ? release : null;
}

export function isValidDeviceNonce(nonce) {
  return typeof nonce === "string" && NONCE_PATTERN.test(nonce);
}

export function isLoopbackAddress(address) {
  if (typeof address !== "string") return false;
  const normalized = address.toLowerCase().split("%", 1)[0];
  if (normalized === "::1" || normalized === "0:0:0:0:0:0:0:1") return true;

  const ipv4 = normalized.startsWith("::ffff:")
    ? normalized.slice("::ffff:".length)
    : normalized;
  return /^127(?:\.\d{1,3}){3}$/.test(ipv4);
}

export function isAllowedLoopbackHost(host) {
  if (typeof host !== "string") return false;
  const match = /^(localhost|127\.0\.0\.1|\[::1\])(?::(\d{1,5}))?$/i.exec(
    host.trim(),
  );
  if (!match) return false;
  if (!match[2]) return true;
  const port = Number(match[2]);
  return port >= 1 && port <= 65535;
}

export function isAllowedLoopbackOrigin(origin) {
  if (origin == null) return true;
  if (typeof origin !== "string") return false;
  try {
    const parsed = new URL(origin);
    return (
      parsed.protocol === "http:" &&
      parsed.username === "" &&
      parsed.password === "" &&
      parsed.pathname === "/" &&
      parsed.search === "" &&
      parsed.hash === "" &&
      isAllowedLoopbackHost(parsed.host)
    );
  } catch {
    return false;
  }
}

export function localRequestAllowed({
  remoteAddress,
  host,
  origin,
}) {
  return (
    isLoopbackAddress(remoteAddress) &&
    isAllowedLoopbackHost(host) &&
    isAllowedLoopbackOrigin(origin)
  );
}

function hmacHex(key, message) {
  return createHmac("sha256", key).update(message).digest("hex");
}

function safeHexEqual(received, expected) {
  if (
    typeof received !== "string" ||
    !SIGNATURE_PATTERN.test(received) ||
    !SIGNATURE_PATTERN.test(expected)
  ) {
    return false;
  }
  return timingSafeEqual(Buffer.from(received, "hex"), Buffer.from(expected, "hex"));
}

export function buildDeviceRequestSignature({
  nonce,
  pairingToken,
  method = "GET",
  path = "/api/device",
}) {
  if (
    typeof pairingToken !== "string" ||
    !isValidDeviceNonce(nonce) ||
    method !== "GET" ||
    path !== "/api/device"
  ) {
    throw new Error("Invalid device request signature input");
  }
  return hmacHex(
    pairingToken,
    `${HMAC_DOMAIN}\nrequest\n${nonce}\n${method}\n${path}`,
  );
}

export function buildDeviceResponseSignature({
  nonce,
  statusCode,
  body,
  pairingToken,
}) {
  if (
    typeof pairingToken !== "string" ||
    !isValidDeviceNonce(nonce) ||
    !Number.isInteger(statusCode) ||
    !Buffer.isBuffer(body)
  ) {
    throw new Error("Invalid device response signature input");
  }
  const bodyHash = createHash("sha256").update(body).digest("hex");
  return hmacHex(
    pairingToken,
    `${HMAC_DOMAIN}\nresponse\n${nonce}\n${statusCode}\n${bodyHash}`,
  );
}

export function hasValidDeviceSignature({
  authorization,
  nonce,
  pairingToken,
  method = "GET",
  path = "/api/device",
}) {
  if (
    typeof authorization !== "string" ||
    typeof pairingToken !== "string" ||
    !isValidDeviceNonce(nonce)
  ) {
    return false;
  }

  const match = /^Meter-HMAC ([a-f0-9]{64})$/.exec(authorization);
  if (!match) return false;
  const expected = buildDeviceRequestSignature({
    nonce,
    pairingToken,
    method,
    path,
  });
  return safeHexEqual(match[1], expected);
}

export function createNonceRegistry({
  ttlMs = 5 * 60_000,
  maxEntries = 4096,
  now = () => Date.now(),
} = {}) {
  const entries = new Map();
  return {
    consume(nonce) {
      const currentTime = now();
      for (const [savedNonce, expiresAt] of entries) {
        if (expiresAt > currentTime) break;
        entries.delete(savedNonce);
      }
      if (entries.has(nonce)) return false;
      while (entries.size >= maxEntries) {
        entries.delete(entries.keys().next().value);
      }
      entries.set(nonce, currentTime + ttlMs);
      return true;
    },
  };
}

export function deviceRequestAllowed({
  remoteAddress,
  host,
  origin,
  authorization,
  nonce,
  pairingToken,
  consumeNonce,
}) {
  if (localRequestAllowed({ remoteAddress, host, origin })) return true;
  if (
    !hasValidDeviceSignature({
      authorization,
      nonce,
      pairingToken,
    })
  ) {
    return false;
  }
  return consumeNonce ? consumeNonce(nonce) : true;
}
