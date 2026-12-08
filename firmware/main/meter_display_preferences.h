#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t brightness;
    bool night;
    bool auto_dim;
} meter_display_preferences_t;

static inline uint16_t meter_display_preferences_encode(meter_display_preferences_t prefs)
{
    // The disabled bit preserves the old default (enabled) for existing records.
    return prefs.brightness | (prefs.night ? 0x100 : 0) | (prefs.auto_dim ? 0 : 0x200);
}

static inline meter_display_preferences_t meter_display_preferences_decode(uint16_t value)
{
    return (meter_display_preferences_t){
        .brightness = value & 0xff,
        .night = (value & 0x100) != 0,
        .auto_dim = (value & 0x200) == 0,
    };
}