#include "meter_glow_ring.h"

#include "meter_ring_gradient.h"

#include <math.h>

#define TRACK_OPA 41 /* 16 % */
#define ANIMATION_MS 600
/* Arcs run on a 0..1000 scale. A full ring never closes exactly (LVGL leaves gaps in a closed
   textured arc): it stops under the tip cap, whose front edge marks 12 o'clock. */
#define ARC_SCALE 1000
/* The tip cap's shadow is pushed clockwise and shrunk so it falls only on the dark start
   ahead of the tip; behind the tip it stays hidden under the cap (offset + |spread| >= blur/2). */
#define CAP_SHADOW 14
#define CAP_SHADOW_OFFSET 9
#define CAP_SHADOW_SPREAD -5

/* Extra width and opacity of each glow arc, widest and faintest first. */
static const struct {
    int32_t extra;
    lv_opa_t opa;
} GLOW[3] = {{26, 18}, {16, 28}, {8, 41}};

static lv_obj_t *make_arc(lv_obj_t *parent, int32_t cx, int32_t cy, int32_t size, int32_t width)
{
    lv_obj_t *arc = lv_arc_create(parent);
    lv_obj_set_size(arc, size, size);
    lv_obj_set_pos(arc, cx - size / 2, cy - size / 2);
    lv_arc_set_range(arc, 0, ARC_SCALE);
    lv_arc_set_bg_angles(arc, 0, 360);
    lv_arc_set_rotation(arc, 270);
    lv_arc_set_value(arc, 0);
    lv_obj_set_style_pad_all(arc, 0, 0);
    lv_obj_set_style_bg_opa(arc, LV_OPA_TRANSP, 0);
    lv_obj_set_style_arc_width(arc, width, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, width, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_INDICATOR);
    lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(arc, LV_OBJ_FLAG_EVENT_BUBBLE);
    return arc;
}

static void refresh_texture(meter_glow_ring_t *ring)
{
    if (!ring->texture) return;
    if (lv_obj_has_flag(ring->arc, LV_OBJ_FLAG_HIDDEN)) {
        ring->texture_stale = true; /* fill when shown; hidden rings cost no CPU */
        return;
    }
    ring->texture_stale = false;
    meter_ring_gradient_fill((uint16_t *)ring->texture->data, (uint32_t)ring->side,
                             ring->texture->header.stride / sizeof(uint16_t), ring->stops,
                             /* Full ring: reach the tip colour one cap width early so the cap
                                sits on a flat stretch of its own colour. */
                             ring->value == 100 ? 2 * ring->full_units * 360 / ARC_SCALE - 360
                                                : ring->value * 360 / 100,
                             ring->band_inner, ring->band_outer);
    /* The image cache is disabled (LV_CACHE_DEF_SIZE 0), so the arc reads the new pixels directly. */
    lv_obj_invalidate(ring->arc);
}

static int32_t arc_units(const meter_glow_ring_t *ring, int32_t value)
{
    return value >= 100 ? ring->full_units : value * (ARC_SCALE / 100);
}

/* value is in arc units (0..ARC_SCALE). */
static void apply_value(meter_glow_ring_t *ring, int32_t value)
{
    /* A full ring overlaps itself like an activity ring: the arc runs all the way round with
       square ends and the bright tip cap lies on top of the dark start, lifted by a shadow. */
    const bool full = value == ring->full_units;
    for (int i = 0; i < 3; i++) lv_arc_set_value(ring->glow[i], value);
    lv_obj_set_style_arc_rounded(ring->arc, !full, LV_PART_INDICATOR);
    lv_arc_set_value(ring->arc, value);
    lv_obj_set_flag(ring->cap, LV_OBJ_FLAG_HIDDEN, !full || lv_obj_has_flag(ring->arc, LV_OBJ_FLAG_HIDDEN));
}

static void animate_value(void *var, int32_t value)
{
    apply_value((meter_glow_ring_t *)var, value);
}

void meter_glow_ring_create(meter_glow_ring_t *ring, lv_obj_t *parent, int32_t cx, int32_t cy,
                            int32_t radius, int32_t width, const uint32_t stops[3])
{
    const lv_color_t middle = lv_color_hex(stops[1]);
    *ring = (meter_glow_ring_t){.side = 2 * radius + width,
                                .band_inner = (uint32_t)(radius - width / 2 - 2),
                                .band_outer = (uint32_t)(radius + width / 2 + 2),
                                .value = -1};
    for (int i = 0; i < 3; i++) ring->stops[i] = stops[i];

    for (int i = 0; i < 3; i++) {
        lv_obj_t *glow = ring->glow[i] = make_arc(parent, cx, cy, ring->side + GLOW[i].extra, width + GLOW[i].extra);
        lv_obj_set_style_arc_opa(glow, LV_OPA_TRANSP, LV_PART_MAIN);
        lv_obj_set_style_arc_color(glow, middle, LV_PART_INDICATOR);
        lv_obj_set_style_arc_opa(glow, GLOW[i].opa, LV_PART_INDICATOR);
    }

    ring->arc = make_arc(parent, cx, cy, ring->side, width);
    lv_obj_set_style_arc_color(ring->arc, middle, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(ring->arc, TRACK_OPA, LV_PART_MAIN);
    lv_obj_set_style_arc_color(ring->arc, middle, LV_PART_INDICATOR);

    ring->cap = lv_obj_create(parent);
    lv_obj_set_size(ring->cap, width, width);
    /* Centre the cap half a ring width before 12 o'clock so its front edge lands exactly there. */
    const float cap_degrees = (float)width / 2.0f / (float)radius * 180.0f / 3.14159265f;
    const float cap_radians = -cap_degrees * 3.14159265f / 180.0f;
    ring->full_units = (int32_t)((360.0f - cap_degrees) * ARC_SCALE / 360.0f);
    lv_obj_set_pos(ring->cap, cx + (int32_t)lroundf((float)radius * sinf(cap_radians)) - width / 2,
                   cy - (int32_t)lroundf((float)radius * cosf(cap_radians)) - width / 2);
    lv_obj_set_style_radius(ring->cap, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(ring->cap, 0, 0);
    lv_obj_set_style_bg_color(ring->cap, lv_color_hex(stops[2]), 0);
    lv_obj_set_style_bg_opa(ring->cap, LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_width(ring->cap, CAP_SHADOW, 0);
    lv_obj_set_style_shadow_color(ring->cap, lv_color_black(), 0);
    lv_obj_set_style_shadow_opa(ring->cap, LV_OPA_70, 0);
    lv_obj_set_style_shadow_offset_x(ring->cap, CAP_SHADOW_OFFSET, 0);
    lv_obj_set_style_shadow_spread(ring->cap, CAP_SHADOW_SPREAD, 0);
    lv_obj_remove_flag(ring->cap, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(ring->cap, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(ring->cap, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_add_flag(ring->cap, LV_OBJ_FLAG_HIDDEN);

    ring->texture = lv_draw_buf_create((uint32_t)ring->side, (uint32_t)ring->side, LV_COLOR_FORMAT_RGB565,
                                       LV_STRIDE_AUTO);
    if (!ring->texture) {
        LV_LOG_WARN("Quota ring texture unavailable; using a solid ring");
    } else {
        lv_obj_set_style_arc_image_src(ring->arc, ring->texture, LV_PART_INDICATOR);
    }
    meter_glow_ring_set_value(ring, 0, false);
}

void meter_glow_ring_set_value(meter_glow_ring_t *ring, int32_t value, bool animate)
{
    if (value < 0) value = 0;
    if (value > 100) value = 100;
    if (value == ring->value) return;

    lv_anim_delete(ring, animate_value);
    const int32_t from = lv_arc_get_value(ring->arc);
    ring->value = value;
    refresh_texture(ring); /* gradient for the target sweep; the arc grows into it */
    const int32_t to = arc_units(ring, value);
    if (!animate || from == to) {
        apply_value(ring, to);
        return;
    }

    lv_anim_t animation;
    lv_anim_init(&animation);
    lv_anim_set_var(&animation, ring);
    lv_anim_set_exec_cb(&animation, animate_value);
    lv_anim_set_values(&animation, from, to);
    lv_anim_set_duration(&animation, ANIMATION_MS);
    lv_anim_set_path_cb(&animation, lv_anim_path_ease_out);
    lv_anim_start(&animation);
}

void meter_glow_ring_set_hidden(meter_glow_ring_t *ring, bool hidden)
{
    for (int i = 0; i < 3; i++) lv_obj_set_flag(ring->glow[i], LV_OBJ_FLAG_HIDDEN, hidden);
    lv_obj_set_flag(ring->arc, LV_OBJ_FLAG_HIDDEN, hidden);
    lv_obj_set_flag(ring->cap, LV_OBJ_FLAG_HIDDEN, hidden || lv_arc_get_value(ring->arc) != ring->full_units);
    if (!hidden && ring->texture_stale) refresh_texture(ring);
}
