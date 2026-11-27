import assert from "node:assert/strict";
import { EventEmitter } from "node:events";
import test from "node:test";

import {
  buildInterfaceAnnouncements,
  buildMdnsResponse,
  extractQuestionNames,
  listAdvertisableIpv4,
  MDNS_SERVICE_TYPE,
  startMdnsAdvertiser,
} from "../src/mdns-advertiser.mjs";

function queryPacket(name) {
  const labels = name.split(".").flatMap((label) => {
    const bytes = Buffer.from(label);
    return [Buffer.from([bytes.length]), bytes];
  });
  const header = Buffer.alloc(12);
  header.writeUInt16BE(1, 4);
  const question = Buffer.alloc(4);
  question.writeUInt16BE(12, 0);
  question.writeUInt16BE(1, 2);
  return Buffer.concat([header, ...labels, Buffer.from([0]), question]);
}

test("publishes the discovery contract without the pairing token", () => {
  const packet = buildMdnsResponse({
    hostId: "host-test-1234",
    port: 8787,
    addresses: ["192.168.1.20"],
  });
  const packetText = packet.toString("latin1");

  assert.equal(packet.readUInt16BE(2), 0x8400);
  assert.equal(packet.readUInt16BE(6), 5);
  assert.match(packetText, /_codex-meter/);
  assert.match(packetText, /v=2/);
  assert.match(packetText, /id=host-test-1234/);
  assert.match(packetText, /path=\/api\/device/);
  assert.match(packetText, /auth=hmac-sha256/);
  assert.doesNotMatch(packetText, /pairingToken/);
});

test("derives valid DNS names from punctuation-only host IDs", () => {
  const packet = buildMdnsResponse({
    hostId: "________",
    port: 8787,
    addresses: ["192.168.1.20"],
  });
  assert.match(packet.toString("latin1"), /id=________/);
});

test("parses mDNS discovery questions", () => {
  assert.deepEqual(extractQuestionNames(queryPacket(MDNS_SERVICE_TYPE)), [
    MDNS_SERVICE_TYPE,
  ]);
  assert.deepEqual(extractQuestionNames(Buffer.from([0, 1, 2])), []);
});

test("filters loopback and duplicate interface addresses", () => {
  const interfaces = {
    Ethernet: [
      { family: "IPv4", internal: false, address: "192.168.1.20" },
      { family: "IPv6", internal: false, address: "fe80::1" },
    ],
    WiFi: [
      { family: 4, internal: false, address: "192.168.1.20" },
      { family: 4, internal: true, address: "127.0.0.1" },
    ],
    "vEthernet (WSL)": [
      { family: 4, internal: false, address: "172.20.1.1" },
    ],
    Tailscale: [
      { family: 4, internal: false, address: "100.64.0.1" },
    ],
    "Ethernet 2": [
      { family: 4, internal: false, address: "169.254.3.4" },
    ],
  };
  assert.deepEqual(listAdvertisableIpv4("0.0.0.0", interfaces), [
    "192.168.1.20",
  ]);
  assert.deepEqual(listAdvertisableIpv4("10.0.0.5", interfaces), ["10.0.0.5"]);
  assert.deepEqual(
    listAdvertisableIpv4("0.0.0.0", interfaces, "vEthernet (WSL)"),
    ["172.20.1.1"],
  );
  assert.deepEqual(
    listAdvertisableIpv4("0.0.0.0", interfaces, "missing"),
    [],
  );
});

test("advertises only the matching address on each interface", () => {
  const announcements = buildInterfaceAnnouncements({
    hostId: "host-test-1234",
    port: 8787,
    addresses: ["192.168.1.20", "10.0.0.20"],
  });

  assert.equal(announcements.length, 2);
  assert.equal(
    announcements[0].response.includes(Buffer.from([192, 168, 1, 20])),
    true,
  );
  assert.equal(
    announcements[0].response.includes(Buffer.from([10, 0, 0, 20])),
    false,
  );
  assert.equal(
    announcements[1].response.includes(Buffer.from([10, 0, 0, 20])),
    true,
  );
});

test("starts without an address and discovers later interface changes", async () => {
  class FakeSocket extends EventEmitter {
    memberships = [];
    droppedMemberships = [];
    sent = [];

    bind(_port, callback) {
      queueMicrotask(callback);
    }

    setMulticastTTL() {}

    addMembership(_group, address) {
      this.memberships.push(address);
    }

    dropMembership(_group, address) {
      this.droppedMemberships.push(address);
    }

    setMulticastInterface(address) {
      this.currentAddress = address;
    }

    send(packet, _port, _destination, callback) {
      this.sent.push({ address: this.currentAddress, packet });
      queueMicrotask(() => callback());
    }

    close(callback) {
      queueMicrotask(callback);
    }
  }

  let interfaces = {};
  const socket = new FakeSocket();
  const advertiser = await startMdnsAdvertiser({
    hostId: "host-test-1234",
    port: 8787,
    networkInterfaces: () => interfaces,
    socketFactory: () => socket,
    refreshIntervalMs: 60 * 60_000,
    announcementIntervalMs: 60 * 60_000,
  });

  try {
    assert.deepEqual(advertiser.addresses, []);

    interfaces = {
      Ethernet: [
        { family: "IPv4", internal: false, address: "192.168.1.20" },
      ],
    };
    assert.deepEqual(await advertiser.refresh(), ["192.168.1.20"]);
    assert.deepEqual(socket.memberships, ["192.168.1.20"]);
    assert.equal(
      socket.sent.some((entry) => entry.address === "192.168.1.20"),
      true,
    );

    interfaces = {};
    assert.deepEqual(await advertiser.refresh(), []);
    assert.deepEqual(socket.droppedMemberships, ["192.168.1.20"]);
  } finally {
    await advertiser.stop();
  }
});
