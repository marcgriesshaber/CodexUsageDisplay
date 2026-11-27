import assert from "node:assert/strict";
import { createHash, createHmac } from "node:crypto";
import test from "node:test";

import { buildDeviceJsonResponse } from "../src/device-response.mjs";

const token = "abcdefghijklmnopqrstuvwxyz_ABCDE-12345";
const nonce = "00112233445566778899aabbccddeeff";

function expectedSignature(statusCode, body) {
  const bodyHash = createHash("sha256").update(body).digest("hex");
  return createHmac("sha256", token)
    .update(
      `codex-meter-v2\nresponse\n${nonce}\n${statusCode}\n${bodyHash}`,
    )
    .digest("hex");
}

for (const statusCode of [200, 401, 403, 503]) {
  test(`signs the exact remote ${statusCode} device response bytes`, () => {
    const response = buildDeviceJsonResponse({
      statusCode,
      value: { v: 2, status: statusCode },
      nonce,
      pairingToken: token,
      remote: true,
    });
    assert.equal(
      response.headers["X-Meter-Signature"],
      expectedSignature(statusCode, response.body),
    );
  });
}

test("does not sign local or malformed-nonce responses", () => {
  const local = buildDeviceJsonResponse({
    statusCode: 200,
    value: { status: "ok" },
    nonce,
    pairingToken: token,
    remote: false,
  });
  const malformed = buildDeviceJsonResponse({
    statusCode: 401,
    value: { error: "unauthorized" },
    nonce: "not-a-nonce",
    pairingToken: token,
    remote: true,
  });

  assert.equal(local.headers["X-Meter-Signature"], undefined);
  assert.equal(malformed.headers["X-Meter-Signature"], undefined);
});
