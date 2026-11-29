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
