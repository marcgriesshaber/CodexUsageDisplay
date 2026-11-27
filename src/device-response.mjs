import {
  buildDeviceResponseSignature,
  isValidDeviceNonce,
} from "./request-access.mjs";

export function buildDeviceJsonResponse({
  statusCode,
  value,
  nonce,
  pairingToken,
  remote,
  headers = {},
}) {
  const body = Buffer.from(`${JSON.stringify(value)}\n`);
  const responseHeaders = { ...headers };
  if (remote && isValidDeviceNonce(nonce)) {
    responseHeaders["X-Meter-Signature"] = buildDeviceResponseSignature({
      nonce,
      statusCode,
      body,
      pairingToken,
    });
  }
  return { body, headers: responseHeaders };
}
