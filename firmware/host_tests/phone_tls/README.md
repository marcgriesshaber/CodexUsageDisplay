Native test of the actual `firmware/main/meter_phone_tls.c`, with the mbedTLS
sources bundled in ESP-IDF 5.5.5. No production code/configuration changes.
Only SDK/NVS, lock and entropy interfaces are stubbed; entropy uses Linux
`getrandom()`. Two independent in-memory NVS stores model separate boards.

From the repository root:

```bash
docker run --rm --network none -v "$PWD:/src:ro" -w /src \
  espressif/idf@sha256:a9231d0697ab8f7517cc072e93b7c83e04907bfbfba80b6440d7dbbf90665cf2 \
  bash firmware/host_tests/phone_tls/run.sh
```

Or, inside that image with `IDF_PATH` set:

```bash
bash firmware/host_tests/phone_tls/run.sh
```

Requires native C compiler, CMake, Python 3 and OpenSSL 3 CLI. The script checks
SDK version and builds its bundled mbedTLS with its native default configuration,
not the ESP32 sdkconfig. It does not substitute system mbedTLS or fake crypto.
Generated test keys are stored only in a mode-0700 temporary directory with
mode-0600 files, removed on exit; core dumps are disabled. No private bytes are
printed. Do not enable shell tracing or retain the temporary directory.

Checks issuance and read-only CA export (the USB export API), exact reuse without
NVS writes, CA/leaf/key turnover on IP change, distinct board identities,
idempotent factory reset and fresh issuance afterward. OpenSSL checks every
issued chain and CA self-signature, explicit IP SAN and serverAuth EKU,
server-purpose and matching-IP verification, wrong-IP/client-purpose rejection,
leaf/key public-key match, private-key consistency and wrong/old CA rejection.

Limitations: models persistence in memory; no USB transport, hardware RNG, power
loss, ESP32 TLS handshake or physical factory-reset flow is exercised. Native
mbedTLS configuration is not proof of the firmware crypto configuration.
