#pragma once

#include <stdbool.h>

/* Called by the LVGL task; never waits for network or flash. */
void meter_ota_request(bool install);
/* Called only by the Wi-Fi worker after obtaining IPv4. Checks, never installs. */
void meter_ota_on_network_ready(void);
/* Worker tasks only. Keep companion HTTP buffers out of OTA TLS handshakes. */
void meter_ota_lock_network(void);
void meter_ota_unlock_network(void);
/* The returned status is a static string. */
const char *meter_ota_status(bool *can_install);
/* Arm a deadline before any initialization can block the first boot of an OTA slot. */
void meter_ota_begin_boot(void);
/* Only after display, NVS and local network services have initialized. */
void meter_ota_confirm_boot(bool healthy);
/* A pending OTA slot must not trigger a companion upgrade before confirmation. */
bool meter_ota_release_reportable(void);
