#pragma once

#include <stdbool.h>
#include "esp_err.h"

// Standalone owns STA and is mutually exclusive with the host transport/portal.
// Call once at boot, then serialize all calls on one network task (not LVGL).
// Requires initialized keys in an encrypted nvs_keys partition, Release-mode
// flash encryption, CONFIG_NVS_ENCRYPTION, and disabled core dumps. This module
// alone initializes the meterwifi data/nvs partition (no flash-encrypted flag).
// No protected store means no Wi-Fi startup or credential intake.
esp_err_t meter_wifi_standalone_start(void);

// Call every five seconds to retry a lost connection. True means the stored
// network is associated and has an IPv4 lease, not that the Internet is reachable.
bool meter_wifi_standalone_poll(void);

// Call only after explicit on-device confirmation, with locally entered strings.
// Only WPA2-or-better passphrases (8–63 printable ASCII) are accepted. May block
// for about 25 seconds. Keeps the old network if the candidate cannot get IPv4.
// Caller owns and must wipe both inputs and all UI copies after the call.
esp_err_t meter_wifi_standalone_configure(const char *ssid, const char *passphrase);

// Call only after physical confirmation; stops STA and removes only the
// standalone record. A store error means the record may remain after reboot.
esp_err_t meter_wifi_standalone_forget(void);

// Factory-reset path, before any radio or credential worker starts.
esp_err_t meter_wifi_standalone_clear_saved(void);
