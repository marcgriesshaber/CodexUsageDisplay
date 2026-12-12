#pragma once

typedef enum {
    METER_ROTATION_0 = 0,
    METER_ROTATION_90,
    METER_ROTATION_180,
    METER_ROTATION_270,
    METER_ROTATION_INVALID,
} meter_rotation_t;

meter_rotation_t meter_rotation_from_qmi(meter_rotation_t rotation);

/* Waveshare 2.16: quarter-turn panel commands are reversed. The physical
 * button overlay and the panel must use the same command convention. */
static inline meter_rotation_t meter_panel_rotation(meter_rotation_t rotation)
{
    if (rotation == METER_ROTATION_90) return METER_ROTATION_270;
    if (rotation == METER_ROTATION_270) return METER_ROTATION_90;
    return rotation;
}
