# USB firmware installation and recovery

**Only for the Waveshare ESP32-S3-Touch-AMOLED-2.16 with the companion.** Use the [guided installer on GitHub](https://github.com/marcgriesshaber/CodexUsageDisplay/blob/main/docs/GETTING-STARTED.md) for a new display. Before flashing, identify your exact board revision and save the matching manufacturer recovery image. The 1.1.0 USB package creates two OTA slots and keeps Wi-Fi and pairing settings in NVS. Check for later firmware updates under **Settings → System → Software update**. For recovery, flash the same or a newer `USB-ota.zip` over USB. This resets the boot slot to the factory app in the ZIP. See the [Waveshare board documentation](https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-2.16).

## Windows: flash over USB

### Use a trusted USB package without building

Extract the ZIP and open PowerShell in the extracted directory. Python 3.10+ is required:

```powershell
py .\install-display.py
```

This checks the layout and checksums, does not require esptool, and does not access the device. SHA-256 detects corruption but does not authenticate an untrusted package. Use only a package you built or obtained from the project through a trusted channel. A protected provisioning package is validation-only and refuses `--flash`.

The older `v0.1.0-beta.2` installer requires `--port COM5` even for validation. Port selection and progress were added in a later preview.

Flashing overwrites the bootloader, partition table, and app. Do not use this procedure on a board with Secure Boot or Flash Encryption. Verify the recovery path and confirm the write with the board owner before connecting the display by USB-C data cable and running:

```powershell
py .\install-display.py --flash
```

This requires Python's `venv` and `ensurepip` and network access to PyPI. The installer asks for permission before downloading the pinned esptool version (`4.12.0`) into a temporary Python environment. It removes that environment afterward; no global installation or manual activation is needed. Older packages prompt for the literal confirmation `INSTALL`.

Identify the display's COM port in Windows Device Manager. If in doubt, unplug and reconnect the display, compare the list, and refresh the menu. The list does not identify the board model; explicitly choose the correct port even if only one appears. Cancel before writing with **Esc** in the arrow-key menu or **Ctrl+C**. If no port appears, check the data cable and download mode below. In an interactive terminal you can also use `py .\install-display.py --flash --port COM5` (replace `COM5`). Only `--flash` permits writing. The bar shows esptool's progress **per image**. Wait for successful verification, not just 100%, before disconnecting. Then check that the display boots.

### Build from source

Install Git, VS Code, and the official Espressif ESP-IDF extension with **ESP-IDF 5.5.5**. In the ESP-IDF terminal of a clean checkout:

```powershell
idf.py -C firmware set-target esp32s3
idf.py -C firmware build
```

Connect a USB-C data cable and identify the port in Device Manager; `COM5` is a placeholder. If no port appears, follow the upstream instructions: hold **BOOT**, connect the data cable, release **BOOT**, and check again. Confirm the board holds only a replaceable baseline before overwriting its bootloader, partition layout, and app.

```powershell
idf.py -C firmware -p COM5 flash monitor
```

Use `Ctrl+]` to exit the monitor. Check boot, the 480×480 image, touch, and stable USB power before updating the test report. Do not use `erase-flash` or change eFuses. A missing companion is expected during this baseline test.

## Restore the Waveshare project baseline

Use the same commit and pinned ESP-IDF environment, then enter download mode with **BOOT** as above. Alternatively, extract your saved baseline package and verify its hashes. From its directory in the ESP-IDF terminal, use the generated `flash_args`:

```powershell
python -m esptool --chip esp32s3 --port COM5 write_flash "@flash_args"
```

This package is not a copy of the manufacturer image. Back up and restore that image separately as described by Waveshare if you need to return to the factory state. Do not use this procedure with Secure Boot or Flash Encryption enabled. The original baseline report did not verify physical flashing or a return to the manufacturer image.

| Offset in `flasher_args.json` | Output |
| --- | --- |
| `0x0` | `bootloader/bootloader.bin` |
| `0x8000` | `partition_table/partition-table.bin` |
| `0x10000` | `codex_usage_meter.bin` |

## Build without a connected device

```bash
docker run --rm -v "$PWD:/src" -w /src/firmware \
  espressif/idf@sha256:a9231d0697ab8f7517cc072e93b7c83e04907bfbfba80b6440d7dbbf90665cf2 \
  bash -ec 'idf.py set-target esp32s3; idf.py build; idf.py size'
git diff --exit-code -- firmware/dependencies.lock
```
