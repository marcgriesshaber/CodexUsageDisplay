#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t brightness;
    bool night;
    bool auto_dim;
    uint8_t pages; // 0=rb (legacy), 1=br, 2=r, 3=b
    bool light;
} meter_display_preferences_t;

static inline uint16_t meter_display_preferences_encode(meter_display_preferences_t prefs)
{
    // The disabled bit preserves the old default (enabled) for existing records.
    return prefs.brightness | (prefs.night ? 0x100 : 0) | (prefs.auto_dim ? 0 : 0x200) |
           ((prefs.pages & 3) << 10) | (prefs.light ? 0x1000 : 0);
}

static inline meter_display_preferences_t meter_display_preferences_decode(uint16_t value)
{
    return (meter_display_preferences_t){
        .brightness = value & 0xff,
        .night = (value & 0x100) != 0,
        .auto_dim = (value & 0x200) == 0,
        .pages = (value >> 10) & 3,
        .light = (value & 0x1000) != 0,
    };
}
// Settings is always the last page (2); overview=0, details=1.
static inline const char *meter_display_layout(uint8_t pages)
{
    static const char *const layouts[] = {"rb", "br", "r", "b"};
    return layouts[pages & 3];
}

static inline uint8_t meter_display_page(uint8_t pages, unsigned index)
{
    const char *layout = meter_display_layout(pages);
    unsigned count = pages < 2 ? 2 : 1;
    return index >= count ? 2 : layout[index] == 'r' ? 0 : 1;
}
