#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

typedef struct {
    char version[24];
    size_t size;
    uint8_t sha256[32];
    /* Internal production-feed selection; retain when caching a checked offer. */
    uint8_t production_feed;
} meter_ota_offer_t;

/* Blocking; run off the UI task. ESP_ERR_NOT_FOUND means no newer stable version.
 * Exact production release feeds retry their migration peer on transport/404 only. */
esp_err_t meter_ota_check(const char *base_url, const char *public_key_pem,
                          const char *current_version, meter_ota_offer_t *offer);

/* Serialize OTA calls. Pass an unmodified checked offer and the same configured base URL.
 * Production offers retain their successful check feed for staging; no stage fallback.
 * Success selects the next boot partition, but does not reboot. */
esp_err_t meter_ota_stage(const char *base_url, const meter_ota_offer_t *offer);
