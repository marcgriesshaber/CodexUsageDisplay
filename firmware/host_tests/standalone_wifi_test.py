"""Run with `python3 firmware/host_tests/standalone_wifi_test.py` (host C compiler)."""

import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

here = Path(__file__).resolve().parent
headers = """esp_err.h esp_event.h esp_flash_encrypt.h esp_log.h esp_random.h esp_system.h esp_netif.h esp_partition.h esp_wifi.h
    freertos/FreeRTOS.h freertos/event_groups.h freertos/task.h mbedtls/platform_util.h
    nvs.h nvs_flash.h sdkconfig.h""".split()
with TemporaryDirectory() as tmp:
    directory = Path(tmp)
    for name in headers:
        header = directory / name
        header.parent.mkdir(parents=True, exist_ok=True)
        header.touch()
    for encryption, dumps in ((0, 0), (1, 0), (1, 1)):
        executable = directory / "standalone_wifi_test"
        subprocess.run([
            os.environ.get("CC", "cc"), "-std=gnu11", "-Wall", "-Wextra", "-Werror",
            f"-DCONFIG_NVS_ENCRYPTION={encryption}", f"-DCONFIG_ESP_COREDUMP_ENABLE={dumps}",
            "-DCONFIG_METER_WIFI_STANDALONE=1",
            f"-I{directory}",
            str(here / "standalone_wifi_test.c"), "-o", str(executable),
        ], check=True)
        subprocess.run([str(executable)], check=True)
