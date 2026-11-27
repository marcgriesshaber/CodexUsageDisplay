#pragma once

#include <stdbool.h>
#include "esp_err.h"

esp_err_t meter_wifi_setup_start(void);
bool meter_wifi_setup_submit(const char *ssid, const char *passphrase);
const char *meter_wifi_setup_status(bool *can_edit);
