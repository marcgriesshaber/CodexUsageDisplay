#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "meter_ring_gradient.h"

#define SIDE 101
#define SAMPLE_RADIUS 45.0

static const uint32_t CODEX[3] = {0x0b2f73, 0x0a84ff, 0x7fdcff};

/* Pixel on the sample radius at an angle measured clockwise from 12 o'clock. */
static uint16_t sample(const uint16_t *pixels, uint32_t stride, double degrees)
{
    const double centre = (SIDE - 1) / 2.0;
    const double radians = degrees * 3.14159265358979323846 / 180.0;
    const int x = (int)lround(centre + SAMPLE_RADIUS * sin(radians));
    const int y = (int)lround(centre - SAMPLE_RADIUS * cos(radians));
    return pixels[(uint32_t)y * stride + (uint32_t)x];
}

static void assert_close(uint16_t actual, uint32_t expected_rgb, const char *what)
{
    const uint16_t expected = meter_ring_rgb565(expected_rgb);
    const int dr = abs((int)(actual >> 11) - (int)(expected >> 11));
    const int dg = abs((int)((actual >> 5) & 0x3f) - (int)((expected >> 5) & 0x3f));
    const int db = abs((int)(actual & 0x1f) - (int)(expected & 0x1f));
    if (dr > 1 || dg > 1 || db > 1) {
        fprintf(stderr, "%s: got 0x%04x, expected ~0x%04x\n", what, actual, expected);
        assert(0);
    }
}

static uint16_t *filled(uint32_t stride, int32_t sweep)
{
    uint16_t *pixels = malloc(sizeof(uint16_t) * stride * SIDE);
    assert(pixels);
    for (uint32_t i = 0; i < stride * SIDE; i++) pixels[i] = 0xABCD;
    meter_ring_gradient_fill(pixels, SIDE, stride, CODEX, sweep, 0, SIDE);
    return pixels;
}

static void test_rgb565_conversion_is_exact(void)
{
    assert(meter_ring_rgb565(0x0a84ff) == 0x0C3F);
    assert(meter_ring_rgb565(0x000000) == 0x0000);
    assert(meter_ring_rgb565(0xffffff) == 0xFFFF);
}

static void test_half_sweep_runs_dark_to_bright_along_the_arc(void)
{
    uint16_t *pixels = filled(SIDE, 180);
    assert_close(sample(pixels, SIDE, 1), CODEX[0], "start");
    assert_close(sample(pixels, SIDE, 90), CODEX[1], "middle");
    assert_close(sample(pixels, SIDE, 179), CODEX[2], "tip");
    free(pixels);
}

static void test_caps_take_the_end_colours_outside_the_sweep(void)
{
    uint16_t *pixels = filled(SIDE, 180);
    assert_close(sample(pixels, SIDE, 200), CODEX[2], "past tip");
    assert_close(sample(pixels, SIDE, 350), CODEX[0], "before start");
    free(pixels);
}

static void test_full_sweep_ends_bright_just_before_twelve(void)
{
    uint16_t *pixels = filled(SIDE, 360);
    assert_close(sample(pixels, SIDE, 359), CODEX[2], "full tip");
    assert_close(sample(pixels, SIDE, 1), CODEX[0], "full start");
    free(pixels);
}

static void test_empty_sweep_is_the_start_colour(void)
{
    uint16_t *pixels = filled(SIDE, 0);
    for (int degrees = 0; degrees < 360; degrees += 15) {
        assert_close(sample(pixels, SIDE, degrees), CODEX[0], "empty");
    }
    free(pixels);
}

static void test_only_the_ring_band_is_written(void)
{
    uint16_t *pixels = malloc(sizeof(uint16_t) * SIDE * SIDE);
    assert(pixels);
    for (uint32_t i = 0; i < SIDE * SIDE; i++) pixels[i] = 0xABCD;
    meter_ring_gradient_fill(pixels, SIDE, SIDE, CODEX, 180, 40, 50);
    assert(pixels[50 * SIDE + 50] == 0xABCD);   /* centre, inside the band */
    assert(pixels[0] == 0xABCD);                /* corner, outside the band */
    assert(pixels[50 * SIDE + 20] == 0xABCD);   /* radius 30 */
    assert_close(sample(pixels, SIDE, 90), CODEX[1], "band middle");
    free(pixels);
}

static void test_in_between_colours_are_dithered_not_banded(void)
{
    /* Red 0x84 = 132 sits halfway between the RGB565 levels 16 (128) and 17 (136). */
    static const uint32_t GREY[3] = {0x848484, 0x848484, 0x848484};
    uint16_t *pixels = malloc(sizeof(uint16_t) * SIDE * SIDE);
    assert(pixels);
    meter_ring_gradient_fill(pixels, SIDE, SIDE, GREY, 360, 0, SIDE);
    int low = 0, high = 0, sum = 0;
    for (int y = 10; y < 14; y++) {
        for (int x = 48; x < 52; x++) {
            const int red = pixels[y * SIDE + x] >> 11;
            assert(red == 16 || red == 17);
            low += red == 16;
            high += red == 17;
            sum += red;
        }
    }
    assert(low > 0 && high > 0);           /* both neighbouring levels are used */
    assert(sum >= 16 * 16 + 6 && sum <= 16 * 16 + 10); /* mean stays near 16.5 */
    free(pixels);
}

static void test_stride_padding_is_left_untouched(void)
{
    const uint32_t stride = SIDE + 7;
    uint16_t *pixels = filled(stride, 180);
    for (uint32_t y = 0; y < SIDE; y++) {
        for (uint32_t x = SIDE; x < stride; x++) assert(pixels[y * stride + x] == 0xABCD);
    }
    assert_close(sample(pixels, stride, 90), CODEX[1], "strided middle");
    free(pixels);
}

int main(void)
{
    test_rgb565_conversion_is_exact();
    test_half_sweep_runs_dark_to_bright_along_the_arc();
    test_caps_take_the_end_colours_outside_the_sweep();
    test_full_sweep_ends_bright_just_before_twelve();
    test_empty_sweep_is_the_start_colour();
    test_stride_padding_is_left_untouched();
    test_only_the_ring_band_is_written();
    test_in_between_colours_are_dithered_not_banded();
    puts("ring gradient tests passed");
    return 0;
}
