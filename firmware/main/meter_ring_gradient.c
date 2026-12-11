#include "meter_ring_gradient.h"

#include <math.h>

uint16_t meter_ring_rgb565(uint32_t rgb888)
{
    return (uint16_t)((((rgb888 >> 16) & 0xF8) << 8) | (((rgb888 >> 8) & 0xFC) << 3) | ((rgb888 & 0xFF) >> 3));
}

static uint32_t mix(uint32_t from, uint32_t to, float t)
{
    uint32_t result = 0;
    for (int shift = 0; shift <= 16; shift += 8) {
        const float a = (float)((from >> shift) & 0xFF);
        const float b = (float)((to >> shift) & 0xFF);
        result |= (uint32_t)lroundf(a + (b - a) * t) << shift;
    }
    return result;
}

static uint32_t colour_at(const uint32_t stops[3], float t)
{
    return t < 0.5f ? mix(stops[0], stops[1], t * 2.0f) : mix(stops[1], stops[2], (t - 0.5f) * 2.0f);
}

/* 4x4 ordered (Bayer) dither: spreads RGB565 rounding so long gradients show no bands. */
static const uint8_t BAYER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

static uint16_t dithered(uint32_t rgb, uint32_t x, uint32_t y)
{
    const uint32_t d = BAYER[y & 3][x & 3];
    uint32_t r = (((rgb >> 16) & 0xFF) + d / 2) >> 3; /* step 8: offset 0..7 */
    uint32_t g = (((rgb >> 8) & 0xFF) + d / 4) >> 2;  /* step 4: offset 0..3 */
    uint32_t b = ((rgb & 0xFF) + d / 2) >> 3;
    if (r > 31) r = 31;
    if (g > 63) g = 63;
    if (b > 31) b = 31;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

#define LUT_STEPS 720 /* half-degree colour table, built once per fill */

void meter_ring_gradient_fill(uint16_t *rgb565, uint32_t side_px, uint32_t stride_px,
                              const uint32_t stops[3], int32_t sweep_deg,
                              uint32_t band_inner_px, uint32_t band_outer_px)
{
    if (!rgb565 || !stops || side_px == 0 || stride_px < side_px) return;
    if (sweep_deg > 360) sweep_deg = 360;

    const uint32_t start = stops[0];
    const uint32_t tip = stops[2];
    const float sweep = (float)sweep_deg;
    const float gap_middle = sweep + (360.0f - sweep) / 2.0f;
    uint32_t lut[LUT_STEPS];
    for (int i = 0; i < LUT_STEPS; i++) {
        const float degrees = ((float)i + 0.5f) * (360.0f / LUT_STEPS);
        if (sweep_deg <= 0) lut[i] = start;
        else if (degrees <= sweep) lut[i] = colour_at(stops, degrees / sweep);
        else lut[i] = degrees < gap_middle ? tip : start;
    }

    const float centre = ((float)side_px - 1.0f) / 2.0f;
    const float inner2 = (float)band_inner_px * (float)band_inner_px;
    const float outer2 = (float)band_outer_px * (float)band_outer_px;
    for (uint32_t y = 0; y < side_px; y++) {
        uint16_t *row = rgb565 + y * stride_px;
        const float dy = centre - (float)y;
        for (uint32_t x = 0; x < side_px; x++) {
            const float dx = (float)x - centre;
            const float distance2 = dx * dx + dy * dy;
            if (distance2 < inner2 || distance2 > outer2) continue;
            /* Clockwise from 12 o'clock, screen y grows downwards. */
            float degrees = atan2f(dx, dy) * (180.0f / 3.14159265f);
            if (degrees < 0.0f) degrees += 360.0f;
            int index = (int)(degrees * (LUT_STEPS / 360.0f));
            row[x] = dithered(lut[index >= LUT_STEPS ? LUT_STEPS - 1 : index], x, y);
        }
    }
}
