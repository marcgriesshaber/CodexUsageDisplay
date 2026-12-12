#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

// Wire and NVS order: short, long, double. Never accept arbitrary remote actions.
#define METER_KEY_DEFAULT "np0"
#define METER_KEY_ACTIONS "0npfbrutsld"
#define METER_KEY_DOUBLE_MS 350U

static inline bool meter_key_valid(const char *map)
{
    return map && strlen(map) == 3 && strspn(map, METER_KEY_ACTIONS) == 3;
}

typedef struct {
    bool waiting;
    uint32_t first;
} meter_key_sequence_t;

// Delimit a double press by two debounced short releases, including timer wrap.
static inline bool meter_key_due(meter_key_sequence_t *seq, uint32_t now)
{
    if (!seq->waiting || now - seq->first < METER_KEY_DOUBLE_MS) return false;
    seq->waiting = false;
    return true;
}

static inline int meter_key_release(meter_key_sequence_t *seq, uint32_t now, bool held, bool double_enabled)
{
    if (held || !double_enabled) {
        seq->waiting = false;
        return held ? 1 : 0;
    }
    if (seq->waiting) {
        seq->waiting = false;
        return 2;
    }
    seq->first = now;
    seq->waiting = true;
    return -1;
}