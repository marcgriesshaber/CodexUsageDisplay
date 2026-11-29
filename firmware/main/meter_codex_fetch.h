#pragma once

#include "meter_codex_poll.h"

typedef struct {
    int http_status;           /* 0 for transport failure */
    const char *body;          /* Complete HTTP 200 body, or NULL; borrowed until run returns */
    size_t body_size;
    uint64_t received_at_utc;   /* Trusted receipt UTC, or 0 if unavailable */
    uint64_t retry_after_s;     /* Validated relative delay for 429/503; 0 if unavailable */
} meter_codex_fetch_reply_t;

typedef enum {
    METER_CODEX_REFRESH_REAUTH_REQUIRED = 0,
    METER_CODEX_REFRESH_RENEWED,
    METER_CODEX_REFRESH_RETRY_LATER,
} meter_codex_refresh_result_t;

typedef struct {
    uint64_t (*monotonic_s)(void *ctx);
    meter_codex_fetch_reply_t (*request)(void *ctx);
    /* Optional. RENEWED means the next request uses the renewed session for the same account. */
    meter_codex_refresh_result_t (*refresh)(void *ctx);
    void *ctx;
} meter_codex_fetch_ops_t;

/* Synchronous, single-owner worker call with an initialized poll and required clock/request.
 * Callbacks share the owner's context and must not mutate the poll. Return true if an
 * attempt ran, including failures; ready/manual/jitter have the poll policy's semantics. */
bool meter_codex_fetch_run(meter_codex_poll_t *poll, const meter_codex_fetch_ops_t *ops,
                          bool ready, bool manual, uint32_t jitter_s);
