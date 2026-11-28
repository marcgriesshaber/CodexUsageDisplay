#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define METER_CODEX_BODY_MAX 8192
#define METER_CODEX_LIMIT_MAX 4
#define METER_CODEX_NAME_MAX 48

typedef struct {
    bool present;
    int used_percent;         /* -1 when unavailable */
    uint32_t duration_s;      /* 0 when unavailable */
    uint64_t reset_at_utc;    /* 0 when unavailable */
} meter_codex_window_t;

typedef struct {
    char id[METER_CODEX_NAME_MAX];
    meter_codex_window_t primary;
    meter_codex_window_t secondary;
} meter_codex_limit_t;

typedef struct {
    uint64_t fetched_at_utc;   /* 0 when the clock is unsynchronized */
    char plan[METER_CODEX_NAME_MAX];
    size_t limit_count;
    meter_codex_limit_t limits[METER_CODEX_LIMIT_MAX];
} meter_codex_usage_t;

/* Parses a length-delimited complete body, not necessarily NUL terminated.
 * False leaves out untouched. Pass 0 for an unsynchronized clock. */
bool meter_codex_usage_parse(const char *body, size_t size, uint64_t fetched_at_utc,
                            meter_codex_usage_t *out);

/* Returns false for absent, unknown or expired data. With an unknown clock,
 * a known reset precludes showing remaining. False leaves outputs unchanged. */
bool meter_codex_remaining(const meter_codex_window_t *window, uint64_t now_utc, int *out);
bool meter_codex_reset_in(const meter_codex_window_t *window, uint64_t now_utc, uint64_t *out);
