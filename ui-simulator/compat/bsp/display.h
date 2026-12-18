#pragma once

#include "esp_err.h"

extern int simulator_brightness;
static inline esp_err_t bsp_display_brightness_set(int percent)
{
    simulator_brightness = percent;
    return ESP_OK;
}
