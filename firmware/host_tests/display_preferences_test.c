#include "meter_display_preferences.h"

#include <stdio.h>

int main(void)
{
    // Both old records retain the original behavior after a firmware upgrade.
    for (unsigned night = 0; night < 2; ++night) {
        const uint16_t legacy = 65 | (night ? 0x100 : 0);
        meter_display_preferences_t prefs = meter_display_preferences_decode(legacy);
        if (prefs.brightness != 65 || prefs.night != (bool)night || !prefs.auto_dim ||
            meter_display_preferences_encode(prefs) != legacy) return 1;

        prefs.auto_dim = false;
        const uint16_t saved = meter_display_preferences_encode(prefs);
        prefs = meter_display_preferences_decode(saved);
        if (prefs.brightness != 65 || prefs.night != (bool)night || prefs.auto_dim ||
            (saved & 0x1ff) != legacy) return 2;

        prefs.auto_dim = true;
        if (meter_display_preferences_encode(prefs) != legacy) return 3;
    }
    puts("Legacy display preferences, saved Auto-dim Off and re-enable verified.");
    return 0;
}