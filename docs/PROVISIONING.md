# Protected Wi-Fi + signed OTA: USB provisioning inputs

**Validation only. Do not flash the plaintext files in this archive.** This
bundle is for a separately approved provisioning and recovery process for the
Waveshare ESP32-S3-Touch-AMOLED-2.16 (16 MiB flash). It is not the USB preview,
an in-place upgrade from the preview, or a push-button installer.

After extracting the ZIP, run `python install-display.py --port COM5` to check
the hashes, partition layout, and bootloader guard without connecting a device.
`--flash` is refused for this layout. `flash_args` and `flasher_args.json` record
build offsets for validation only; do not pass them directly to a flash tool.
Check the ZIP SHA-256 against the value obtained from a trusted release channel.

Before any device write, the owner must approve a board-specific provisioning
and recovery plan. That plan must account for the irreversible eFuse changes
needed for ESP32-S3 release-mode flash encryption, separately managed per-device
flash keys and offset-specific encryption, and whether the remaining ROM USB
download/recovery path can write the prepared encrypted images. Preserve required
device data and confirm a rehearsed recovery path before locking the device.
Do not erase a device or reuse the USB preview installer to migrate it.

The bootloader refuses to boot if flash encryption is not already enabled; it
does not enable encryption on first boot. Protected Wi-Fi additionally requires
the provisioned eFuses to report **release** mode and requires working encrypted
`nvs_keys` and the `meterwifi` NVS partition. Credential setup stays locked if
those conditions are not met. SDK flash encryption and the OTA manifest signing
key serve different purposes. No Secure Boot provisioning is included; signed
OTA alone does not authenticate an arbitrary image written over USB.

On already provisioned hardware, USB recovery still requires the owner's
approved recovery procedure and device-specific encrypted inputs; this ZIP
alone cannot recover it. Verify recovery, reconnect after power loss, and
perform a real signed OTA and rollback before approving a production release.