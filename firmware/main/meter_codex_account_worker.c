#include "meter_codex_account_worker.h"

#include <string.h>

#include "mbedtls/platform_util.h"

typedef meter_codex_account_worker_t worker_t;

static bool contains(size_t size, size_t offset, size_t len)
{
    return len && offset <= size && len <= size - offset;
}

static bool inspect(const worker_t *w, const meter_codex_login_session_t *session,
                    meter_codex_account_fields_t *fields)
{
    *fields = (meter_codex_account_fields_t){0};
    if (!session->size || session->size > sizeof(session->bytes) ||
        !w->ops->inspect(w->ops->ctx, session, fields) ||
        !contains(session->size, fields->account_offset, fields->account_size) ||
        !contains(session->size, fields->token_offset, fields->token_size)) {
        return false;
    }
    for (size_t i = 0; i < fields->token_size; ++i) {
        uint8_t c = session->bytes[fields->token_offset + i];
        if (c <= ' ' || c >= 127) return false;
    }
    return true;
}

static bool commit(worker_t *w, bool refresh)
{
    meter_codex_account_fields_t next;
    if (!inspect(w, &w->candidate, &next)) return false;
    const bool same = w->session.size && next.account_size == w->fields.account_size &&
        !memcmp(w->candidate.bytes + next.account_offset, w->session.bytes + w->fields.account_offset,
                next.account_size);
    if ((refresh && !same) || !w->ops->save(w->ops->ctx, w->candidate.bytes, w->candidate.size)) {
        return false;
    }
    mbedtls_platform_zeroize(&w->session, sizeof(w->session));
    memcpy(w->session.bytes, w->candidate.bytes, w->candidate.size);
    w->session.size = w->candidate.size;
    w->fields = next;
    if (!same) {
        meter_codex_poll_init(&w->quota, w->quota.interval_s);
    } else if (!refresh) {
        meter_codex_poll_reauthenticated(&w->quota);
    }
    return true;
}

static uint64_t monotonic_s(void *ctx)
{
    const worker_t *w = ctx;
    return w->ops->monotonic_s(w->ops->ctx);
}

static bool login_begin(void *ctx, meter_codex_login_challenge_t *challenge)
{
    const worker_t *w = ctx;
    return w->ops->begin(w->ops->ctx, challenge);
}

static meter_codex_login_poll_result_t login_poll(void *ctx, const uint8_t *code, size_t size,
                                                 meter_codex_login_session_t *session)
{
    const worker_t *w = ctx;
    return w->ops->poll(w->ops->ctx, code, size, session);
}

static bool login_persist(void *ctx, const uint8_t *record, size_t size)
{
    worker_t *w = ctx;
    memcpy(w->candidate.bytes, record, size);
    w->candidate.size = size;
    const bool saved = commit(w, false);
    mbedtls_platform_zeroize(&w->candidate, sizeof(w->candidate));
    return saved;
}

static bool login_cancel_requested(void *ctx)
{
    const worker_t *w = ctx;
    return w->ops->cancel_requested && w->ops->cancel_requested(w->ops->ctx);
}

static meter_codex_login_ops_t login_ops(worker_t *w)
{
    return (meter_codex_login_ops_t){
        .verification_uri = w->ops->verification_uri, .monotonic_s = monotonic_s,
        .begin = login_begin, .poll = login_poll, .persist = login_persist,
        .cancel_requested = login_cancel_requested, .ctx = w,
    };
}

static meter_codex_fetch_reply_t quota_request(void *ctx)
{
    worker_t *w = ctx;
    w->https.token = (const char *)w->session.bytes + w->fields.token_offset;
    w->https.token_size = w->fields.token_size;
    const meter_codex_fetch_reply_t reply = meter_codex_https_request(&w->https);
    w->https.token = NULL;
    w->https.token_size = 0;
    return reply;
}

static meter_codex_refresh_result_t quota_refresh(void *ctx)
{
    worker_t *w = ctx;
    if (!w->ops->trusted_utc(w->ops->ctx)) return METER_CODEX_REFRESH_RETRY_LATER;
    meter_codex_refresh_result_t result = w->ops->refresh(w->ops->ctx, &w->session, &w->candidate);
    if (result == METER_CODEX_REFRESH_RENEWED && !commit(w, true)) {
        // Rotation may already have consumed the saved credential; do not loop or retry with it.
        result = METER_CODEX_REFRESH_REAUTH_REQUIRED;
    }
    mbedtls_platform_zeroize(&w->candidate, sizeof(w->candidate));
    return result;
}

meter_codex_account_restore_t meter_codex_account_worker_init(worker_t *w,
                                                               const meter_codex_account_worker_ops_t *ops,
                                                               uint32_t interval_s)
{
    mbedtls_platform_zeroize(w, sizeof(*w));
    meter_codex_poll_init(&w->quota, interval_s);
    if (!ops || !ops->monotonic_s || !ops->trusted_utc || !ops->begin || !ops->poll ||
        !ops->inspect || !ops->load || !ops->save || !ops->erase) {
        return METER_CODEX_ACCOUNT_STORE_ERROR;
    }
    w->ops = ops;
    w->https.trusted_utc = ops->trusted_utc;
    w->https.clock_ctx = ops->ctx;
    meter_codex_account_restore_t result = ops->load(ops->ctx, &w->session);
    if (result == METER_CODEX_ACCOUNT_STORE_LOADED && inspect(w, &w->session, &w->fields)) {
        mbedtls_platform_zeroize(w->session.bytes + w->session.size, sizeof(w->session.bytes) - w->session.size);
        return result;
    }
    mbedtls_platform_zeroize(&w->session, sizeof(w->session));
    w->fields = (meter_codex_account_fields_t){0};
    return result == METER_CODEX_ACCOUNT_STORE_EMPTY ? result : METER_CODEX_ACCOUNT_STORE_ERROR;
}

bool meter_codex_account_worker_start(worker_t *w)
{
    return w->ops && !w->logout_pending && meter_codex_login_start(&w->login);
}

void meter_codex_account_worker_cancel(worker_t *w)
{
    meter_codex_login_cancel(&w->login);
}

bool meter_codex_account_worker_logout(worker_t *w)
{
    meter_codex_account_worker_cancel(w);
    w->login = (meter_codex_login_t){0};
    meter_codex_poll_init(&w->quota, w->quota.interval_s);
    mbedtls_platform_zeroize(&w->session, sizeof(w->session));
    mbedtls_platform_zeroize(&w->candidate, sizeof(w->candidate));
    w->fields = (meter_codex_account_fields_t){0};
    w->logout_pending = true;
    if (w->ops && w->ops->erase(w->ops->ctx)) w->logout_pending = false;
    return !w->logout_pending;
}

bool meter_codex_account_worker_step(worker_t *w, bool network_ready, bool manual, uint32_t jitter_s)
{
    if (!w->ops || w->logout_pending) return false;
    const bool ready = network_ready && w->ops->trusted_utc(w->ops->ctx);
    if (w->login.status == METER_CODEX_LOGIN_REQUESTED || w->login.status == METER_CODEX_LOGIN_WAITING) {
        const meter_codex_login_ops_t ops = login_ops(w);
        if (login_cancel_requested(w)) {
            meter_codex_login_cancel(&w->login);
        } else if (ready || (w->login.status == METER_CODEX_LOGIN_WAITING && monotonic_s(w) >= w->login.deadline_s)) {
            meter_codex_login_step(&w->login, &ops);
        }
        return false;
    }
    if (!ready || !w->session.size) return false;
    const meter_codex_fetch_ops_t ops = {
        .monotonic_s = monotonic_s, .request = quota_request,
        .refresh = w->ops->refresh ? quota_refresh : NULL, .ctx = w,
    };
    const bool ran = meter_codex_fetch_run(&w->quota, &ops, true, manual, jitter_s);
    if (ran) mbedtls_platform_zeroize(w->https.body, sizeof(w->https.body));
    return ran;
}

meter_codex_login_view_t meter_codex_account_worker_login_view(worker_t *w)
{
    if (!w->ops) return (meter_codex_login_view_t){.status = METER_CODEX_LOGIN_UNAVAILABLE};
    const meter_codex_login_ops_t ops = login_ops(w);
    return meter_codex_login_view(&w->login, &ops);
}
