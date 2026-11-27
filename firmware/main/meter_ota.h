#pragma once

#include <stdbool.h>

/* Called by the LVGL task; never waits for network or flash. */
void meter_ota_request(bool install);
/* The returned status is a static string. */
const char *meter_ota_status(bool *can_install);
/* Only after display, NVS and local network services have initialized. */
void meter_ota_confirm_boot(bool healthy);
