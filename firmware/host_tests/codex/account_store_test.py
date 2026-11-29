"""Run with `python3 firmware/host_tests/codex/account_store_test.py`."""
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

here = Path(__file__).resolve().parent
with TemporaryDirectory() as tmp:
    directory = Path(tmp)
    for name in ("esp_err.h", "esp_flash_encrypt.h", "esp_partition.h", "nvs.h",
                 "nvs_flash.h", "mbedtls/platform_util.h", "sdkconfig.h"):
        header = directory / name
        header.parent.mkdir(parents=True, exist_ok=True)
        header.touch()
    for standalone, encrypted, flash_keys, dumps in (
        (1, 1, 1, 0), (0, 1, 1, 0), (1, 0, 1, 0), (1, 1, 0, 0), (1, 1, 1, 1),
    ):
        executable = directory / "account_store_test"
        subprocess.run([
            os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror",
            "-fsanitize=undefined",
            f"-DCONFIG_METER_WIFI_STANDALONE={standalone}",
            f"-DCONFIG_NVS_ENCRYPTION={encrypted}",
            f"-DCONFIG_NVS_SEC_KEY_PROTECT_USING_FLASH_ENC={flash_keys}",
            f"-DCONFIG_ESP_COREDUMP_ENABLE={dumps}", f"-I{directory}",
            str(here / "account_store_test.c"), "-o", str(executable),
        ], check=True)
        subprocess.run([str(executable)], check=True)
print("Codex account NVS tests passed (5 protection configurations)")
