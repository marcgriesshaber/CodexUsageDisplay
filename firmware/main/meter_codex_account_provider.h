#pragma once

#include "meter_codex_account_worker.h"

#define METER_CODEX_OAUTH_BODY_CAP 8192
#define METER_CODEX_OAUTH_FORM_CAP (3 * (256 + 2048) + 96)
#define METER_CODEX_OAUTH_POST_TIMEOUT (-1)

/* Complete synchronous HTTPS POST, with application/x-www-form-urlencoded and
 * no redirects. Verify time, certificate and hostname, enforce a deadline, and
 * reject partial/oversized responses. Return HTTP status, 0 for transport failure,
 * or POST_TIMEOUT for timeout. Neither retain borrowed data nor log form/body. */
typedef int (*meter_codex_account_post_fn)(void *ctx, const char *url, const char *form,
    size_t form_size, char *body, size_t body_cap, size_t *body_size);

/* Single-owner scratch. Embed in owner storage, not on the task stack. */
typedef struct {
    meter_codex_account_post_fn post;
    void *post_ctx;
    char form[METER_CODEX_OAUTH_FORM_CAP];
    char body[METER_CODEX_OAUTH_BODY_CAP];
} meter_codex_account_provider_t;

/* Build opt-in only: METER_CODEX_OAUTH_APPROVED=1 and string macros
 * METER_CODEX_OAUTH_CLIENT_ID, METER_CODEX_OAUTH_DEVICE_URL,
 * METER_CODEX_OAUTH_TOKEN_URL, METER_CODEX_OAUTH_VERIFICATION_URI, plus optional
 * METER_CODEX_OAUTH_SCOPE. Requires an approved public client for the quota
 * resource, with a stable account_id extension in every successful token reply.
 * Null means unavailable; no defaults, discovery, or first-party client identity. */
const char *meter_codex_account_provider_verification_uri(void);

/* Worker callbacks taking meter_codex_account_provider_t* as ctx; use wrappers
 * when the worker's shared ctx points to a larger owner object. */
bool meter_codex_account_provider_begin(void *ctx, meter_codex_login_challenge_t *out);
meter_codex_login_poll_result_t meter_codex_account_provider_poll(void *ctx,
    const uint8_t *device_code, size_t device_code_size, meter_codex_login_session_t *out);
bool meter_codex_account_provider_inspect(void *ctx, const meter_codex_login_session_t *session,
    meter_codex_account_fields_t *out);
meter_codex_refresh_result_t meter_codex_account_provider_refresh(void *ctx,
    const meter_codex_login_session_t *current, meter_codex_login_session_t *out);
