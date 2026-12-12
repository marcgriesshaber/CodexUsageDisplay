#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Single-owner state. Serialize every call; never log or persist these values.
 * Supply a random four-digit PIN and a fresh random session secret. */
#define METER_PHONE_SECRET_BYTES 32
typedef struct {
    enum { PHONE_CLOSED, PHONE_QR, PHONE_ACTIVE } phase;
    char pin[5];
    unsigned attempts;
    int64_t deadline;
    uint8_t secret[METER_PHONE_SECRET_BYTES];
} meter_phone_access_t;

void meter_phone_close(meter_phone_access_t *s);
bool meter_phone_open(meter_phone_access_t *s, int64_t now, const char pin[5]);
bool meter_phone_claim(meter_phone_access_t *s, int64_t now, const char *pin, const uint8_t session[32]);
bool meter_phone_allowed(meter_phone_access_t *s, int64_t now, const uint8_t session[32]);
/* Only after validating a remembered browser, inside a physically opened PIN window. */
bool meter_phone_resume(meter_phone_access_t *s, int64_t now, const uint8_t session[32]);
