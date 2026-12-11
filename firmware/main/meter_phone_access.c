#include "meter_phone_access.h"
#include <string.h>

enum { QR_SECONDS = 90, MAX_ATTEMPTS = 3, SESSION_SECONDS = 600 };
static const uint8_t zero[32];

static bool equal(const uint8_t *a, const uint8_t *b)
{
    if (!a || !b) return false;
    volatile uint8_t diff = 0;
    for (unsigned i = 0; i < 32; ++i) diff |= a[i] ^ b[i];
    return diff == 0;
}

void meter_phone_close(meter_phone_access_t *s)
{
    memset(s, 0, sizeof(*s));
}

static bool live(meter_phone_access_t *s, int64_t now)
{
    if (now < 0 || now >= s->deadline || now > INT64_MAX - SESSION_SECONDS) {
        meter_phone_close(s);
        return false;
    }
    return s->phase != PHONE_CLOSED;
}

bool meter_phone_open(meter_phone_access_t *s, int64_t now, const char pin[5])
{
    meter_phone_close(s);
    if (now < 0 || now > INT64_MAX - SESSION_SECONDS || !pin || strlen(pin) != 4 || strspn(pin, "0123456789") != 4) return false;
    memcpy(s->pin, pin, sizeof(s->pin));
    s->phase = PHONE_QR;
    s->deadline = now + QR_SECONDS;
    return true;
}

bool meter_phone_claim(meter_phone_access_t *s, int64_t now, const char *pin, const uint8_t session[32])
{
    if (!live(s, now) || s->phase != PHONE_QR || !session || equal(session, zero)) return false;
    if (!pin || strlen(pin) != 4 || memcmp(s->pin, pin, 4)) {
        if (++s->attempts >= MAX_ATTEMPTS) meter_phone_close(s);
        return false;
    }
    return meter_phone_resume(s, now, session);
}

bool meter_phone_resume(meter_phone_access_t *s, int64_t now, const uint8_t session[32])
{
    if (!live(s, now) || s->phase != PHONE_QR || !session || equal(session, zero)) return false;
    memset(s->pin, 0, sizeof(s->pin));
    memcpy(s->secret, session, sizeof(s->secret));

    s->phase = PHONE_ACTIVE;
    s->deadline = now + SESSION_SECONDS;
    return true;
}

bool meter_phone_allowed(meter_phone_access_t *s, int64_t now, const uint8_t session[32])
{
    return live(s, now) && s->phase == PHONE_ACTIVE && equal(session, s->secret);
}
