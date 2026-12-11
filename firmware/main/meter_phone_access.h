#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Single-owner state. Serialize every call; never log or persist these values.
 * Supply fresh 32-byte cryptographic randomness separately for each QR grant and
 * browser session. now is monotonic uptime in seconds; zero-init before use. */
#define METER_PHONE_SECRET_BYTES 32
typedef struct {
    enum { PHONE_CLOSED, PHONE_QR, PHONE_PENDING, PHONE_ACTIVE } phase;
    int64_t deadline;
    uint8_t secret[METER_PHONE_SECRET_BYTES];
} meter_phone_access_t;

void meter_phone_close(meter_phone_access_t *s);
bool meter_phone_open(meter_phone_access_t *s, int64_t now, const uint8_t qr[32]);
bool meter_phone_claim(meter_phone_access_t *s, int64_t now, const uint8_t qr[32], const uint8_t session[32]);
/* Only call from the physical display, for the still-visible pending session. */
bool meter_phone_confirm(meter_phone_access_t *s, int64_t now, const uint8_t pending[32]);
bool meter_phone_allowed(meter_phone_access_t *s, int64_t now, const uint8_t session[32]);
