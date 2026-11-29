#pragma once

#include "meter_codex_fetch.h"

/* Single owner. Token is borrowed from the authorized caller for this request only.
 * The clock callback returns 0 until the platform's TLS wall clock is trusted. */
typedef struct {
    const char *token;
    size_t token_size;
    uint64_t (*trusted_utc)(void *ctx);
    void *clock_ctx;
    char body[METER_CODEX_BODY_MAX];
} meter_codex_https_t;

/* Request callback for meter_codex_fetch_ops_t (or call through the owner's wrapper).
 * No origin is configured by default; the trusted adapter build owns HOST, PATH and PORT.
 * A successful body is valid until the next call. */
meter_codex_fetch_reply_t meter_codex_https_request(void *ctx);

#define METER_CODEX_HTTPS_FORM_MAX 8192
#define METER_CODEX_HTTPS_POST_TIMEOUT (-1)

typedef struct {
    uint64_t (*trusted_utc)(void *ctx);
    void *ctx;
} meter_codex_https_clock_t;

/* OAuth POST callback. ctx is a meter_codex_https_clock_t attesting to the TLS
 * wall clock. Only exact METER_CODEX_OAUTH_{DEVICE,TOKEN}_URL build literals
 * are accepted when METER_CODEX_OAUTH_APPROVED=1; default builds fail closed.
 * Body cap must be in 1..METER_CODEX_BODY_MAX. Returns status, 0 on failure,
 * or POST_TIMEOUT when the 10 s budget is exhausted. ESP-TLS DNS can delay
 * return past that budget. Redirects are returned without body or follow-up.
 * The reply is framed bytes, not a C string. Failure wipes the reply buffer;
 * callers must wipe their form and response after use. Buffers must not overlap. */
int meter_codex_https_post_form(void *ctx, const char *url, const char *form, size_t form_size,
    char *body, size_t body_cap, size_t *body_size);
