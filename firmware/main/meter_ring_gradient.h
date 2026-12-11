#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Packs 0xRRGGBB into RGB565. */
uint16_t meter_ring_rgb565(uint32_t rgb888);

/*
 * Fills a side_px x side_px RGB565 square, centred on a ring, with a conic
 * gradient that starts at 12 o'clock and runs clockwise over sweep_deg:
 * stops[0] -> stops[1] -> stops[2]. Outside the sweep the half nearer the tip
 * takes stops[2] and the half nearer the start takes stops[0], so both round
 * caps keep the end colours. stride_px is the row pitch in pixels. Only pixels whose
 * distance from the centre lies in [band_inner_px, band_outer_px] are written.
 */
void meter_ring_gradient_fill(uint16_t *rgb565, uint32_t side_px, uint32_t stride_px,
                              const uint32_t stops[3], int32_t sweep_deg,
                              uint32_t band_inner_px, uint32_t band_outer_px);

#ifdef __cplusplus
}
#endif
