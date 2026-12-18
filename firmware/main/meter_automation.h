#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

typedef struct {
    unsigned enabled, start, end, cap, zone, seconds, minutes, offline_cap;
} meter_automation_t;
#define METER_AUTOMATION_INITIALIZER {0, 1320, 420, 10, 0, 0, 0, 10}
#define METER_AUTOMATION_DEFAULT ((meter_automation_t)METER_AUTOMATION_INITIALIZER)

static inline bool meter_automation_valid(meter_automation_t a)
{
    return a.enabled <= 1 && a.start < 1440 && a.end < 1440 && a.start != a.end &&
        a.cap >= 5 && a.cap <= 100 && a.zone <= 1561 && a.minutes <= 1440 && a.offline_cap >= 5 && a.offline_cap <= 100 &&
        (!a.seconds || (a.seconds >= 3 && a.seconds <= 3600));
}

/* Canonical ASCII decimals only: no padding, signs, whitespace or suffixes. */
static inline bool meter_automation_number(const char **text, unsigned *out, bool last)
{
    const char *p = *text;
    if (*p < '0' || *p > '9' || (*p == '0' && p[1] >= '0' && p[1] <= '9')) return false;
    unsigned n = 0;
    do {
        n = n * 10 + (unsigned)(*p++ - '0');
        if (n > 3600) return false;
    } while (*p >= '0' && *p <= '9');
    if (*p != (last ? '\0' : '-')) return false;
    *text = p + (last ? 0 : 1);
    *out = n;
    return true;
}

static inline bool meter_automation_parse(const char *text, meter_automation_t old, meter_automation_t *out)
{
    if (!text || !out) return false;
    meter_automation_t a = old;
    if (!strncmp(text, "schedule-", 9)) {
        text += 9;
        if (!meter_automation_number(&text, &a.enabled, false) ||
            !meter_automation_number(&text, &a.start, false) ||
            !meter_automation_number(&text, &a.end, false) ||
            !meter_automation_number(&text, &a.cap, false) ||
            !meter_automation_number(&text, &a.zone, true)) return false;
    } else if (!strncmp(text, "carousel-", 9)) {
        text += 9;
        if (!meter_automation_number(&text, &a.seconds, true)) return false;
    } else if (!strncmp(text, "offline-", 8)) {
        text += 8;
        if (!meter_automation_number(&text, &a.minutes, false) ||
            !meter_automation_number(&text, &a.offline_cap, true)) return false;
    } else return false;
    if (!meter_automation_valid(a)) return false;
    *out = a;
    return true;
}

/* Gregorian civil date to Unix day, independent of global TZ/localtime state. */
static inline int64_t meter_automation_day(int year, unsigned month, unsigned day)
{
    year -= month <= 2;
    int era = year / 400;
    unsigned y = (unsigned)(year - era * 400);
    unsigned m = month > 2 ? month - 3 : month + 9;
    return (int64_t)era * 146097 + y * 365 + y / 4 - y / 100 +
        (153 * m + 2) / 5 + day - 1 - 719468;
}

static inline bool meter_automation_clock(time_t now)
{
    return (int64_t)now >= 1735689600LL && (int64_t)now <= 253402300799LL;
}

static inline unsigned meter_automation_minute(meter_automation_t a, time_t now)
{
    int64_t utc = (int64_t)now;
    int offset = (int)a.zone - 721;
    if (!a.zone) {
        int lo = 2025, hi = 10000;
        while (lo + 1 < hi) {
            int mid = (lo + hi) / 2;
            if (meter_automation_day(mid, 1, 1) * 86400 <= utc) lo = mid;
            else hi = mid;
        }
        /* Europe/Berlin: last Sunday in March/October at 01:00 UTC. */
        int64_t march = meter_automation_day(lo, 3, 31);
        int64_t october = meter_automation_day(lo, 10, 31);
        int64_t begin = (march - (march + 4) % 7) * 86400 + 3600;
        int64_t end = (october - (october + 4) % 7) * 86400 + 3600;
        offset = utc >= begin && utc < end ? 120 : 60;
    }
    return (unsigned)((utc / 60 + offset) % 1440);
}

static inline bool meter_automation_active(meter_automation_t a, time_t now)
{
    if (!a.enabled || !meter_automation_clock(now)) return false;
    unsigned m = meter_automation_minute(a, now);
    return a.start < a.end ? m >= a.start && m < a.end : m >= a.start || m < a.end;
}

static inline int meter_automation_state(char *dst, size_t size, meter_automation_t a, time_t now)
{
    return snprintf(dst, size, "%u-%u-%u-%u-%u-%u-%d-%d-%u-%u", a.enabled, a.start, a.end,
        a.cap, a.zone, a.seconds, meter_automation_clock(now), meter_automation_active(a, now), a.minutes, a.offline_cap);
}

static inline int meter_automation_brightness(meter_automation_t a, time_t now,
                                             int manual, bool night, bool idle, int idle_cap)
{
    int result = night && manual > 20 ? 20 : manual;
    if (meter_automation_active(a, now) && result > (int)a.cap) result = (int)a.cap;
    if (idle) {
        if (night && idle_cap > 10) idle_cap = 10;
        if (result > idle_cap) result = idle_cap;
    }
    return result;
}

/* Unsigned subtraction keeps deadlines correct across the millisecond wrap. */
static inline bool meter_automation_due(unsigned seconds, uint32_t now, uint32_t *since, bool paused)
{
    if (paused || !seconds) { *since = now; return false; }
    if ((uint32_t)(now - *since) < seconds * 1000U) return false;
    *since = now;
    return true;
}

/* Monotonic milliseconds, deliberately wider than the LVGL/RTOS tick. Repeated
 * loss notifications (retry/discovery/cached data) never restart the deadline. */
typedef struct {
    bool initialized, connected;
    uint64_t since;
} meter_automation_connection_t;

static inline void meter_automation_connection(meter_automation_connection_t *c,
                                               bool connected, uint64_t now)
{
    if (!c->initialized || c->connected != connected) c->since = now;
    c->initialized = true;
    c->connected = connected;
}

static inline int meter_automation_offline_brightness(meter_automation_t a,
    const meter_automation_connection_t *c, uint64_t now, bool setup, int brightness)
{
    if (!setup && a.minutes && c->initialized && !c->connected &&
        now >= c->since && now - c->since >= (uint64_t)a.minutes * 60000 &&
        brightness > (int)a.offline_cap) return (int)a.offline_cap;
    return brightness;
}
