#pragma once

#include <stdbool.h>

/* Called by the LVGL task; never waits for network or flash. */
void meter_ota_request(bool install);
/* Called only by the Wi-Fi worker after obtaining IPv4. Checks, never installs. */
void meter_ota_on_network_ready(void);
/* The returned status is a static string. */
const char *meter_ota_status(bool *can_install);
/* Only after display, NVS and local network services have initialized. */
void meter_ota_confirm_boot(bool healthy);
