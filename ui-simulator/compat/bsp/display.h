#pragma once

#include "esp_err.h"

static inline esp_err_t bsp_display_brightness_set(int percent)
{
    (void)percent;
    return ESP_OK;
}
