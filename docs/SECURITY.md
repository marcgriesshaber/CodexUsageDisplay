# Standalone security: baseline and acceptance criteria

The imported baseline has no NVS encryption, Flash Encryption, or Secure Boot. Do not give the baseline or simulator production credentials. Keep keys, real HTTP payloads, tokens, and Wi-Fi passwords out of Git, CI, logs, screenshots, and agent prompts.

**P2:** Use only confirmed, authorized authentication and HTTPS with CA-chain and hostname verification after time synchronization. Do not send credentials to a different host on redirect or bypass a 403. Log status categories, not HTTP bodies. One worker refreshes related tokens and stores them as a consistent record in encrypted NVS. A device failure after the server rotates the old refresh token but before the local commit may require a new login. `invalid_grant` requires sign-in again, not a retry loop.

Require physical confirmation to open temporary setup. Accept real tokens only through a verified local USB channel or approved device authorization, never over LAN HTTP. Do not expose an export action in the UI or portal. Reinstallation and reset must warn clearly about configuration loss. Factory reset requires physical confirmation. Irreversible hardware key or Secure Boot changes require a hardware and recovery test plus explicit owner approval. See [ESP-IDF NVS encryption](https://docs.espressif.com/projects/esp-idf/en/v5.5.5/esp32s3/api-reference/storage/nvs_encryption.html).

**P4:** Accept only correctly signed, compatible images. Write the inactive OTA slot, test the boot self-check and rollback, and keep USB recovery available. Do not publish a release or change eFuses from CI. These rules describe the standalone target, not completed mechanisms.
