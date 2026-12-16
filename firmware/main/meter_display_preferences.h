#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

// Old layouts keep their original numbers. Extended orders pack five 3-bit IDs.
static inline const char *meter_classic_layout(unsigned n)
{
    static const char *const layouts[] = {"rb", "br", "r", "b"};
    return layouts[n & 3];
}

static inline bool meter_layout_parse(const char *text, uint16_t *value)
{
    const char *keys = "rbpvi";
    unsigned packed = 0;
    if (!strpbrk(text, "rb")) return false;
    for (unsigned i = 0; text[i]; i++) {
        const char *key = strchr(keys, text[i]);
        if (!key || i >= 5 || strchr(text + i + 1, text[i])) return false;
        packed |= (unsigned)(key - keys + 1) << (3 * i);
    }
    for (unsigned n = 0; n < 4; ++n) {
        if (!strcmp(text, meter_classic_layout(n))) { *value = n; return true; }
    }
    *value = packed | 0x8000;
    return true;
}

static inline const char *meter_layout_text(uint16_t value, char out[6])
{
    if (value < 4) return meter_classic_layout(value);
    for (unsigned i = 0; i < 5; ++i) out[i] = "\0rbpvi??"[(value >> (3*i)) & 7];
    out[5] = 0;
    uint16_t check;
    return meter_layout_parse(out, &check) && check == value ? out : "rb";
}

typedef struct {
    uint8_t brightness;
    bool night;
    bool auto_dim;
    uint16_t pages;
    bool light;
} meter_display_preferences_t;

static inline uint32_t meter_display_preferences_encode(meter_display_preferences_t prefs)
{
    // The disabled bit preserves the old default (enabled) for existing records.
    return prefs.brightness | (prefs.night ? 0x100 : 0) | (prefs.auto_dim ? 0 : 0x200) |
           (prefs.pages < 4 ? (uint32_t)prefs.pages << 10 : (uint32_t)prefs.pages << 16) |
           (prefs.light ? 0x1000 : 0);
}

static inline meter_display_preferences_t meter_display_preferences_decode(uint32_t value)
{
    uint16_t pages = (value >> 10) & 3;
    char text[6];
    if (value >> 16) meter_layout_parse(meter_layout_text(value >> 16, text), &pages);
    return (meter_display_preferences_t){
        .brightness = value & 0xff,
        .night = (value & 0x100) != 0,
        .auto_dim = (value & 0x200) == 0,
        .pages = pages,
        .light = (value & 0x1000) != 0,
    };
}
// Settings is always the last page (2); overview=0, details=1.
static inline uint8_t meter_display_page(uint16_t pages, unsigned index)
{
    char text[6];
    const char *layout = meter_layout_text(pages, text), *keys = "rbspvi";
    return index >= strlen(layout) ? 2 : (uint8_t)(strchr(keys, layout[index]) - keys);
}
