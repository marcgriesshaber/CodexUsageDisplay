#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

typedef struct {
    char version[24];
    size_t size;
    uint8_t sha256[32];
} meter_ota_offer_t;

/* Blocking; run off the UI task. ESP_ERR_NOT_FOUND means no newer stable version. */
esp_err_t meter_ota_check(const char *base_url, const char *public_key_pem,
                          const char *current_version, meter_ota_offer_t *offer);

/* Serialize OTA calls. Pass an unmodified checked offer and the same base URL.
 * Success selects the next boot partition, but does not reboot. */
esp_err_t meter_ota_stage(const char *base_url, const meter_ota_offer_t *offer);
