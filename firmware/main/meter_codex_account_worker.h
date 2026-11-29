#pragma once

#include "meter_codex_https.h"
#include "meter_codex_login.h"

typedef enum {
    METER_CODEX_ACCOUNT_STORE_ERROR = 0,
    METER_CODEX_ACCOUNT_STORE_EMPTY,
    METER_CODEX_ACCOUNT_STORE_LOADED,
} meter_codex_account_restore_t;

typedef struct {
    size_t account_offset, account_size;
    size_t token_offset, token_size;
} meter_codex_account_fields_t;

typedef struct {
    const char *verification_uri;
    uint64_t (*monotonic_s)(void *ctx);
    uint64_t (*trusted_utc)(void *ctx);
    bool (*begin)(void *ctx, meter_codex_login_challenge_t *challenge);
    meter_codex_login_poll_result_t (*poll)(void *ctx, const uint8_t *device_code,
                                           size_t size, meter_codex_login_session_t *session);
    /* Validate a complete provider record without I/O. Account bytes identify the same account across
     * re-login and rotation; the bearer field is used only with the build-owned quota origin. */
    bool (*inspect)(void *ctx, const meter_codex_login_session_t *session,
                    meter_codex_account_fields_t *fields);
    meter_codex_refresh_result_t (*refresh)(void *ctx, const meter_codex_login_session_t *current,
                                           meter_codex_login_session_t *renewed); /* optional */
    meter_codex_account_restore_t (*load)(void *ctx, meter_codex_login_session_t *session);
    /* True only after atomic durable replacement. A failed save never activates the candidate;
     * the adapter must not report success if the durable state is uncertain. */
    bool (*save)(void *ctx, const uint8_t *record, size_t size);
    /* Idempotent. True only when durable absence is confirmed. */
    bool (*erase)(void *ctx);
    /* Optional synchronized signal for a cancel during a bounded login I/O call.
     * Sampled before commit; a commit already underway is not undone by cancel. */
    bool (*cancel_requested)(void *ctx);
    void *ctx;
} meter_codex_account_worker_ops_t;

/* Single owner, synchronous, no reentry. Other tasks signal cancellation or queue commands;
 * callbacks enforce bounded I/O and neither retain borrowed pointers nor log secrets.
 * Keep worker in owner storage, not a small task stack. Do not copy or expose it to UI. */
typedef struct {
    const meter_codex_account_worker_ops_t *ops;
    meter_codex_login_t login;
    meter_codex_poll_t quota;
    meter_codex_login_session_t session;
    meter_codex_login_session_t candidate;
    meter_codex_account_fields_t fields;
    meter_codex_https_t https;
    bool logout_pending;
} meter_codex_account_worker_t;

/* Initialize once per boot with ops that live as long as the worker. Restore does no network I/O
 * or automatic login; invalid stored data is treated as a storage error and never used. */
meter_codex_account_restore_t meter_codex_account_worker_init(meter_codex_account_worker_t *worker,
                                                               const meter_codex_account_worker_ops_t *ops,
                                                               uint32_t interval_s);
/* Only explicit local owner actions. */
bool meter_codex_account_worker_start(meter_codex_account_worker_t *worker);
void meter_codex_account_worker_cancel(meter_codex_account_worker_t *worker);
/* Always invalidates RAM session and quota. On false, remain disabled and retry logout;
 * storage may still hold the old record across a power cycle until erase succeeds. */
bool meter_codex_account_worker_logout(meter_codex_account_worker_t *worker);
/* Login supersedes quota work; network and trusted UTC gate both. Returns true if quota
 * was attempted. Manual quota requests are never queued. */
bool meter_codex_account_worker_step(meter_codex_account_worker_t *worker, bool network_ready,
                                     bool manual, uint32_t jitter_s);
meter_codex_login_view_t meter_codex_account_worker_login_view(meter_codex_account_worker_t *worker);
