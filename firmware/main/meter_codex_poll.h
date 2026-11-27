#pragma once

#include "meter_codex_usage.h"

#define METER_CODEX_POLL_MIN_S 300
#define METER_CODEX_POLL_MAX_S 900
#define METER_CODEX_MANUAL_COOLDOWN_S 60
#define METER_CODEX_JITTER_MAX_S 15

typedef enum {
    METER_CODEX_POLL_OK = 0,
    METER_CODEX_POLL_TRANSPORT,
    METER_CODEX_POLL_BAD_PAYLOAD,
    METER_CODEX_POLL_AUTH_REQUIRED,
    METER_CODEX_POLL_FORBIDDEN,
    METER_CODEX_POLL_RATE_LIMITED,
    METER_CODEX_POLL_HTTP_ERROR,
} meter_codex_poll_error_t;

typedef enum {
    METER_CODEX_NO_DATA,
    METER_CODEX_FRESH,
    METER_CODEX_STALE,
} meter_codex_freshness_t;

typedef struct {
    bool has_usage;
    bool in_flight;
    bool suspended_for_auth;
    meter_codex_poll_error_t error;
    uint32_t interval_s;
    uint32_t backoff_s;
    uint64_t next_poll_s;
    uint64_t manual_after_s;
    uint64_t last_success_s;
    meter_codex_usage_t usage;
} meter_codex_poll_t;

/* All times here are monotonic boot seconds. One owner task; no I/O or waits.
 * Reinitialize on logout/account changes, after stopping/draining old work. */
void meter_codex_poll_init(meter_codex_poll_t *poll, uint32_t interval_s);
/* ready means network, trusted UTC and authorized credentials are available.
 * True claims one attempt; send exactly one completion, including when start
 * fails or on timeout/cancel. A denied manual request is never queued. */
bool meter_codex_poll_begin(meter_codex_poll_t *poll, uint64_t now_s, bool ready, bool manual);
/* HTTP 200 needs a successfully parsed body; status 0 means transport failure.
 * Retry-After is a validated relative delay for HTTP 429/503 (0 if unavailable).
 * jitter_s is supplied by the caller, clamped to METER_CODEX_JITTER_MAX_S. */
bool meter_codex_poll_complete(meter_codex_poll_t *poll, uint64_t now_s, int http_status,
                              const meter_codex_usage_t *usage, uint64_t retry_after_s,
                              uint32_t jitter_s);
/* Call only after authorized reauthentication of the SAME account. Data stays
 * stale until a quota reply succeeds. A different account requires init. */
void meter_codex_poll_reauthenticated(meter_codex_poll_t *poll);
meter_codex_freshness_t meter_codex_poll_freshness(const meter_codex_poll_t *poll,
                                                  uint64_t now_s, bool ready);
