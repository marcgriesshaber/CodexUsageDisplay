#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A quota ring: three translucent glow arcs under one arc textured with a conic gradient. */
typedef struct {
    lv_obj_t *glow[3];
    lv_obj_t *arc;
    lv_obj_t *cap; /* tip cap drawn over the start of a full ring */
    lv_draw_buf_t *texture; /* NULL: solid fallback in the middle stop */
    uint32_t stops[3];
    int32_t side;
    int32_t full_units; /* arc value of a full ring: ends under the tip cap centre */
    uint32_t band_inner, band_outer; /* texture pixels the arc can show */
    bool texture_stale;              /* value changed while hidden */
    int32_t value; /* last committed value 0..100, -1 before the first one */
} meter_glow_ring_t;

/* radius is the centre-line radius; (cx, cy) is the ring centre inside parent. */
void meter_glow_ring_create(meter_glow_ring_t *ring, lv_obj_t *parent, int32_t cx, int32_t cy,
                            int32_t radius, int32_t width, const uint32_t stops[3]);
void meter_glow_ring_set_value(meter_glow_ring_t *ring, int32_t value, bool animate);
void meter_glow_ring_set_hidden(meter_glow_ring_t *ring, bool hidden);

#ifdef __cplusplus
}
#endif
