import { createHash } from "node:crypto";
import dgram from "node:dgram";
import { isIPv4 } from "node:net";
import os from "node:os";

export const MDNS_SERVICE_TYPE = "_codex-meter._tcp.local";

const MDNS_ADDRESS = "224.0.0.251";
const MDNS_PORT = 5353;
const DNS_TYPE_A = 1;
const DNS_TYPE_PTR = 12;
const DNS_TYPE_TXT = 16;
const DNS_TYPE_SRV = 33;
const DNS_CLASS_IN = 1;
const CACHE_FLUSH = 0x8000;
const VIRTUAL_INTERFACE_PATTERN =
  /vpn|virtual|vethernet|hyper-v|wsl|docker|vmware|virtualbox|tailscale|zerotier|wireguard|loopback|local area connection\*|bluetooth network/i;

function shortHostId(hostId) {
  return createHash("sha256").update(hostId).digest("hex").slice(0, 16);
}

function encodeName(name) {
  const labels = name.replace(/\.$/, "").split(".");
  const parts = [];
  for (const label of labels) {
    const bytes = Buffer.from(label, "utf8");
    if (bytes.length === 0 || bytes.length > 63) {
      throw new Error(`Invalid DNS label: ${label}`);
    }
    parts.push(Buffer.from([bytes.length]), bytes);
  }
  parts.push(Buffer.from([0]));
  return Buffer.concat(parts);
}

function encodeRecord(name, type, ttl, data, flush = false) {
  const header = Buffer.alloc(10);
  header.writeUInt16BE(type, 0);
  header.writeUInt16BE(DNS_CLASS_IN | (flush ? CACHE_FLUSH : 0), 2);
  header.writeUInt32BE(ttl, 4);
  header.writeUInt16BE(data.length, 8);
  return Buffer.concat([encodeName(name), header, data]);
}

function encodeTxt(values) {
  return Buffer.concat(
    values.map((value) => {
      const bytes = Buffer.from(value, "utf8");
      if (bytes.length > 255) throw new Error("mDNS TXT item is too long");
      return Buffer.concat([Buffer.from([bytes.length]), bytes]);
    }),
  );
}

function encodeIpv4(address) {
  const octets = address.split(".").map(Number);
  if (
    octets.length !== 4 ||
    octets.some((value) => !Number.isInteger(value) || value < 0 || value > 255)
  ) {
    throw new Error(`Invalid IPv4 address: ${address}`);
  }
  return Buffer.from(octets);
}

export function buildMdnsResponse({
  hostId,
  port,
  addresses,
  ttl = 120,
}) {
  const shortId = shortHostId(hostId);
  const instanceName = `CodexMeter ${shortId}.${MDNS_SERVICE_TYPE}`;
  const hostName = `codex-meter-${shortId.toLowerCase()}.local`;
  const srv = Buffer.alloc(6);
  srv.writeUInt16BE(0, 0);
  srv.writeUInt16BE(0, 2);
  srv.writeUInt16BE(port, 4);

  const records = [
    encodeRecord(
      "_services._dns-sd._udp.local",
      DNS_TYPE_PTR,
      ttl,
      encodeName(MDNS_SERVICE_TYPE),
    ),
    encodeRecord(
      MDNS_SERVICE_TYPE,
      DNS_TYPE_PTR,
      ttl,
      encodeName(instanceName),
    ),
    encodeRecord(
      instanceName,
      DNS_TYPE_SRV,
      ttl,
      Buffer.concat([srv, encodeName(hostName)]),
      true,
    ),
    encodeRecord(
      instanceName,
      DNS_TYPE_TXT,
      ttl,
      encodeTxt([
        "v=2",
        `id=${hostId}`,
        "path=/api/device",
        "auth=hmac-sha256",
      ]),
      true,
    ),
    ...addresses.map((address) =>
      encodeRecord(hostName, DNS_TYPE_A, ttl, encodeIpv4(address), true),
    ),
  ];

  const header = Buffer.alloc(12);
  header.writeUInt16BE(0x8400, 2);
  header.writeUInt16BE(records.length, 6);
  return Buffer.concat([header, ...records]);
}

export function buildInterfaceAnnouncements({ hostId, port, addresses }) {
  return addresses.map((address) => ({
    address,
    response: buildMdnsResponse({ hostId, port, addresses: [address] }),
    goodbye: buildMdnsResponse({
      hostId,
      port,
      addresses: [address],
      ttl: 0,
    }),
  }));
}

function serviceNames(hostId) {
  const shortId = shortHostId(hostId);
  return {
    instanceName: `CodexMeter ${shortId}.${MDNS_SERVICE_TYPE}`,
    hostName: `codex-meter-${shortId.toLowerCase()}.local`,
  };
}

function decodeName(packet, initialOffset, depth = 0) {
  if (depth > 16) throw new Error("DNS compression pointer loop");
  const labels = [];
  let offset = initialOffset;
  let nextOffset = null;

  while (offset < packet.length) {
    const length = packet[offset];
    if ((length & 0xc0) === 0xc0) {
      if (offset + 1 >= packet.length) throw new Error("Truncated DNS pointer");
      const pointer = ((length & 0x3f) << 8) | packet[offset + 1];
      const pointed = decodeName(packet, pointer, depth + 1);
      labels.push(pointed.name);
      nextOffset ??= offset + 2;
      break;
    }
    if (length === 0) {
      nextOffset ??= offset + 1;
      break;
    }
    if (length > 63 || offset + 1 + length > packet.length) {
      throw new Error("Invalid DNS name");
    }
    labels.push(packet.subarray(offset + 1, offset + 1 + length).toString());
    offset += length + 1;
  }

  if (nextOffset == null) throw new Error("Truncated DNS name");
  return { name: labels.filter(Boolean).join("."), nextOffset };
}

export function extractQuestionNames(packet) {
  if (!Buffer.isBuffer(packet) || packet.length < 12) return [];
  const questionCount = packet.readUInt16BE(4);
  const names = [];
  let offset = 12;

  try {
    for (let index = 0; index < questionCount; index += 1) {
      const decoded = decodeName(packet, offset);
      if (decoded.nextOffset + 4 > packet.length) return [];
      names.push(decoded.name.toLowerCase());
      offset = decoded.nextOffset + 4;
    }
  } catch {
    return [];
  }
  return names;
}

export function listAdvertisableIpv4(
  bindAddress,
  interfaces = os.networkInterfaces(),
  interfaceName,
) {
  if (
    bindAddress &&
    bindAddress !== "0.0.0.0" &&
    isIPv4(bindAddress) &&
    !bindAddress.startsWith("127.") &&
    !bindAddress.startsWith("169.254.")
  ) {
    return [bindAddress];
  }

  const addresses = [];
  const selectedInterface = interfaceName?.trim().toLowerCase();
  for (const [name, entries] of Object.entries(interfaces)) {
    if (selectedInterface && name.toLowerCase() !== selectedInterface) continue;
    if (!selectedInterface && VIRTUAL_INTERFACE_PATTERN.test(name)) continue;

    for (const entry of entries ?? []) {
      if (
        (entry.family === "IPv4" || entry.family === 4) &&
        !entry.internal &&
        isIPv4(entry.address) &&
        !entry.address.startsWith("169.254.") &&
        !addresses.includes(entry.address)
      ) {
        addresses.push(entry.address);
      }
    }
  }
  return addresses;
}

export async function startMdnsAdvertiser({
  hostId,
  port,
  bindAddress = "0.0.0.0",
  interfaceName,
  onWarning = () => {},
  networkInterfaces = () => os.networkInterfaces(),
  socketFactory = (options) => dgram.createSocket(options),
  refreshIntervalMs = 10_000,
  announcementIntervalMs = 60_000,
}) {
  const socket = socketFactory({ type: "udp4", reuseAddr: true });
  const timers = new Set();
  const memberships = new Set();
  let activeAddresses = [];
  let announcements = [];
  let sendQueue = Promise.resolve();
  let refreshQueue = Promise.resolve();
  let closed = false;

  socket.on("message", (packet) => {
    const names = serviceNames(hostId);
    const relevantNames = new Set([
      MDNS_SERVICE_TYPE,
      "_services._dns-sd._udp.local",
      names.instanceName.toLowerCase(),
      names.hostName.toLowerCase(),
    ]);
    const shouldReply = extractQuestionNames(packet).some((name) =>
      relevantNames.has(name),
    );
    if (shouldReply) void queueAnnouncement(announcements, "response");
  });
  socket.on("error", onWarning);

  await new Promise((resolve, reject) => {
    const initialError = (error) => {
      socket.close();
      reject(error);
    };
    socket.once("error", initialError);
    socket.bind(MDNS_PORT, () => {
      socket.off("error", initialError);
      resolve();
    });
  });

  socket.setMulticastTTL(255);

  async function sendAnnouncements(entries, kind) {
    for (const entry of entries) {
      try {
        socket.setMulticastInterface(entry.address);
        await new Promise((resolve) => {
          socket.send(entry[kind], MDNS_PORT, MDNS_ADDRESS, (error) => {
            if (error) onWarning(error);
            resolve();
          });
        });
      } catch (error) {
        onWarning(error);
      }
    }
  }

  function queueAnnouncement(entries, kind) {
    const snapshot = [...entries];
    const operation = sendQueue.then(() =>
      sendAnnouncements(snapshot, kind),
    );
    sendQueue = operation.catch((error) => onWarning(error));
    return operation;
  }

  async function refreshAddresses() {
    if (closed) return [...activeAddresses];

    const nextAddresses = listAdvertisableIpv4(
      bindAddress,
      networkInterfaces(),
      interfaceName,
    );
    const nextSet = new Set(nextAddresses);
    const oldAnnouncements = new Map(
      announcements.map((entry) => [entry.address, entry]),
    );
    const removed = activeAddresses.filter((address) => !nextSet.has(address));

    if (removed.length > 0) {
      await queueAnnouncement(
        removed.map((address) => oldAnnouncements.get(address)).filter(Boolean),
        "goodbye",
      );
      for (const address of removed) {
        if (memberships.has(address)) {
          try {
            socket.dropMembership(MDNS_ADDRESS, address);
          } catch (error) {
            onWarning(error);
          }
          memberships.delete(address);
        }
      }
    }

    let joined = false;
    for (const address of nextAddresses) {
      if (memberships.has(address)) continue;
      try {
        socket.addMembership(MDNS_ADDRESS, address);
        memberships.add(address);
        joined = true;
      } catch (error) {
        onWarning(error);
      }
    }

    const addressesChanged =
      activeAddresses.length !== nextAddresses.length ||
      activeAddresses.some((address, index) => address !== nextAddresses[index]);
    activeAddresses = nextAddresses;
    announcements = buildInterfaceAnnouncements({
      hostId,
      port,
      addresses: activeAddresses,
    });
    if (addressesChanged || joined) {
      await queueAnnouncement(announcements, "response");
    }
    return [...activeAddresses];
  }

  function queueRefresh() {
    const operation = refreshQueue.then(refreshAddresses);
    refreshQueue = operation.catch((error) => onWarning(error));
    return operation;
  }

  await queueRefresh();
  const repeatTimer = setTimeout(() => {
    timers.delete(repeatTimer);
    void queueAnnouncement(announcements, "response");
  }, 1_000);
  timers.add(repeatTimer);
  const announceTimer = setInterval(
    () => void queueAnnouncement(announcements, "response"),
    announcementIntervalMs,
  );
  timers.add(announceTimer);
  const refreshTimer = setInterval(
    () => void queueRefresh(),
    refreshIntervalMs,
  );
  timers.add(refreshTimer);

  return {
    get addresses() {
      return [...activeAddresses];
    },
    refresh: queueRefresh,
    async stop() {
      if (closed) return;
      for (const timer of timers) {
        clearTimeout(timer);
        clearInterval(timer);
      }
      timers.clear();
      await refreshQueue;
      await queueAnnouncement(announcements, "goodbye");
      closed = true;
      for (const address of memberships) {
        try {
          socket.dropMembership(MDNS_ADDRESS, address);
        } catch (error) {
          onWarning(error);
        }
      }
      memberships.clear();
      await new Promise((resolve) => socket.close(resolve));
    },
  };
}
