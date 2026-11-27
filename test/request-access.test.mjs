import assert from "node:assert/strict";
import { createHash, createHmac } from "node:crypto";
import test from "node:test";

import {
  buildDeviceRequestSignature,
  buildDeviceResponseSignature,
  createNonceRegistry,
  deviceRequestAllowed,
  hasValidDeviceSignature,
  isAllowedLoopbackHost,
  isAllowedLoopbackOrigin,
  isLoopbackAddress,
  localRequestAllowed,
} from "../src/request-access.mjs";

const token = "abcdefghijklmnopqrstuvwxyz_ABCDE-12345";
const nonce = "00112233445566778899aabbccddeeff";

test("recognizes IPv4, IPv6, and mapped loopback clients", () => {
  assert.equal(isLoopbackAddress("127.0.0.1"), true);
  assert.equal(isLoopbackAddress("127.12.34.56"), true);
  assert.equal(isLoopbackAddress("::1"), true);
  assert.equal(isLoopbackAddress("::ffff:127.0.0.1"), true);
  assert.equal(isLoopbackAddress("192.168.1.20"), false);
  assert.equal(isLoopbackAddress(undefined), false);
});

test("authenticates remote requests without transmitting the pairing token", () => {
  const signature = buildDeviceRequestSignature({
    nonce,
    pairingToken: token,
  });
  const authorization = `Meter-HMAC ${signature}`;
  assert.equal(
    signature,
    createHmac("sha256", token)
      .update(`codex-meter-v2\nrequest\n${nonce}\nGET\n/api/device`)
      .digest("hex"),
  );
  assert.equal(
    hasValidDeviceSignature({ authorization, nonce, pairingToken: token }),
    true,
  );
  assert.equal(authorization.includes(token), false);
  assert.equal(
    hasValidDeviceSignature({
      authorization: authorization.toUpperCase(),
      nonce,
      pairingToken: token,
    }),
    false,
  );
  assert.equal(
    deviceRequestAllowed({
      remoteAddress: "192.168.1.30",
      authorization,
      nonce,
      pairingToken: token,
    }),
    true,
  );
  assert.equal(
    deviceRequestAllowed({
      remoteAddress: "192.168.1.30",
      authorization: undefined,
      nonce,
      pairingToken: token,
    }),
    false,
  );
});

test("rejects replayed device nonces", () => {
  const registry = createNonceRegistry();
  const authorization = `Meter-HMAC ${buildDeviceRequestSignature({
    nonce,
    pairingToken: token,
  })}`;
  const request = {
    remoteAddress: "192.168.1.30",
    authorization,
    nonce,
    pairingToken: token,
    consumeNonce: (value) => registry.consume(value),
  };
  assert.equal(deviceRequestAllowed(request), true);
  assert.equal(deviceRequestAllowed(request), false);
});

test("signs the exact device response body and status", () => {
  const body = Buffer.from('{"v":1,"status":"ok"}\n');
  const signature = buildDeviceResponseSignature({
    nonce,
    statusCode: 200,
    body,
    pairingToken: token,
  });
  const bodyHash = createHash("sha256").update(body).digest("hex");
  assert.equal(
    signature,
    createHmac("sha256", token)
      .update(`codex-meter-v2\nresponse\n${nonce}\n200\n${bodyHash}`)
      .digest("hex"),
  );
  assert.match(signature, /^[a-f0-9]{64}$/);
  assert.notEqual(
    signature,
    buildDeviceResponseSignature({
      nonce,
      statusCode: 503,
      body,
      pairingToken: token,
    }),
  );
});

test("rejects DNS rebinding hosts and cross-origin local requests", () => {
  assert.equal(isAllowedLoopbackHost("localhost:8787"), true);
  assert.equal(isAllowedLoopbackHost("127.0.0.1"), true);
  assert.equal(isAllowedLoopbackHost("[::1]:8787"), true);
  assert.equal(isAllowedLoopbackHost("127.0.0.1.example.com"), false);
  assert.equal(isAllowedLoopbackHost("192.168.1.20:8787"), false);
  assert.equal(
    isAllowedLoopbackOrigin("http://localhost:8787"),
    true,
  );
  assert.equal(
    isAllowedLoopbackOrigin("https://attacker.example"),
    false,
  );
  assert.equal(
    localRequestAllowed({
      remoteAddress: "127.0.0.1",
      host: "attacker.example",
      origin: undefined,
    }),
    false,
  );
  assert.equal(
    localRequestAllowed({
      remoteAddress: "::1",
      host: "[::1]:8787",
      origin: "http://[::1]:8787",
    }),
    true,
  );
});

test("allows loopback device access without a token", () => {
  assert.equal(
    deviceRequestAllowed({
      remoteAddress: "::1",
      host: "localhost:8787",
      authorization: undefined,
      pairingToken: token,
    }),
    true,
  );
  assert.equal(
    deviceRequestAllowed({
      remoteAddress: "127.0.0.1",
      host: "attacker.example",
      authorization: undefined,
      pairingToken: token,
    }),
    false,
  );
});
