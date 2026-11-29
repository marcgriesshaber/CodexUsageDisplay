#include "meter_codex_login.h"

#include <string.h>
#include "mbedtls/platform_util.h"

#define MIN_POLL_S 5U
#define SLOW_DOWN_S 5U

static void finish(meter_codex_login_t *login, meter_codex_login_status_t status)
{
    mbedtls_platform_zeroize(&login->challenge, sizeof(login->challenge));
    login->deadline_s = 0;
    login->next_poll_s = 0;
    login->status = status;
}

static bool active(const meter_codex_login_t *login)
{
    return login->status == METER_CODEX_LOGIN_REQUESTED || login->status == METER_CODEX_LOGIN_WAITING;
}

bool meter_codex_login_start(meter_codex_login_t *login)
{
    if (active(login)) return false;
    login->status = METER_CODEX_LOGIN_REQUESTED;
    return true;
}

void meter_codex_login_cancel(meter_codex_login_t *login)
{
    if (active(login)) finish(login, METER_CODEX_LOGIN_CANCELLED);
}

static bool valid_challenge(const meter_codex_login_challenge_t *challenge)
{
    if (!challenge->device_code_size || challenge->device_code_size > sizeof(challenge->device_code) ||
        !challenge->expires_in_s || challenge->expires_in_s > METER_CODEX_LOGIN_MAX_LIFETIME_S) {
        return false;
    }
    bool alnum_seen = false;
    for (size_t i = 0; i < sizeof(challenge->user_code); ++i) {
        const char c = challenge->user_code[i];
        if (!c) return alnum_seen;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            alnum_seen = true;
        } else if (c != '-') {
            return false;
        }
    }
    return false;
}

static bool cancelled(const meter_codex_login_ops_t *ops)
{
    return ops->cancel_requested && ops->cancel_requested(ops->ctx);
}

static void schedule(meter_codex_login_t *login, uint64_t now)
{
    const uint64_t remaining = login->deadline_s - now;
    login->next_poll_s = now + (login->challenge.interval_s < remaining ? login->challenge.interval_s : remaining);
}

static void begin(meter_codex_login_t *login, const meter_codex_login_ops_t *ops, uint64_t now)
{
    meter_codex_login_challenge_t *challenge = &login->challenge;
    const bool accepted = ops->begin(ops->ctx, challenge);
    if (cancelled(ops)) {
        finish(login, METER_CODEX_LOGIN_CANCELLED);
    } else if (!accepted || !valid_challenge(challenge) || challenge->expires_in_s > UINT64_MAX - now) {
        finish(login, METER_CODEX_LOGIN_FAILED);
    } else {
        // Count request time toward expiry; never extend the server-issued lifetime.
        login->deadline_s = now + challenge->expires_in_s;
        const uint64_t received_at = ops->monotonic_s(ops->ctx);
        if (received_at < now || received_at >= login->deadline_s) {
            finish(login, METER_CODEX_LOGIN_EXPIRED);
            return;
        }
        if (challenge->interval_s < MIN_POLL_S) challenge->interval_s = MIN_POLL_S;
        schedule(login, received_at);
        login->status = METER_CODEX_LOGIN_WAITING;
    }
}

static void poll(meter_codex_login_t *login, const meter_codex_login_ops_t *ops, uint64_t now)
{
    meter_codex_login_session_t session = {0};
    const meter_codex_login_poll_result_t result = ops->poll(
        ops->ctx, login->challenge.device_code, login->challenge.device_code_size, &session);
    const uint64_t received_at = ops->monotonic_s(ops->ctx);
    meter_codex_login_status_t status;
    if (cancelled(ops)) {
        status = METER_CODEX_LOGIN_CANCELLED;
    } else if (received_at < now || received_at >= login->deadline_s || result == METER_CODEX_LOGIN_POLL_EXPIRED) {
        status = METER_CODEX_LOGIN_EXPIRED;
    } else if (result == METER_CODEX_LOGIN_POLL_PENDING || result == METER_CODEX_LOGIN_POLL_SLOW_DOWN) {
        if (result == METER_CODEX_LOGIN_POLL_SLOW_DOWN) {
            // Only a cadence below the login horizon can have been reached.
            login->challenge.interval_s += SLOW_DOWN_S;
        }
        schedule(login, received_at);
        status = METER_CODEX_LOGIN_WAITING;
    } else if (result == METER_CODEX_LOGIN_POLL_DENIED) {
        status = METER_CODEX_LOGIN_DENIED;
    } else if (result == METER_CODEX_LOGIN_POLL_AUTHORIZED && session.size && session.size <= sizeof(session.bytes)) {
        mbedtls_platform_zeroize(&login->challenge, sizeof(login->challenge));
        status = ops->persist(ops->ctx, session.bytes, session.size) ? METER_CODEX_LOGIN_SAVED
                                                                   : METER_CODEX_LOGIN_STORAGE_FAILED;
    } else {
        status = METER_CODEX_LOGIN_FAILED;
    }
    mbedtls_platform_zeroize(&session, sizeof(session));
    if (status != METER_CODEX_LOGIN_WAITING) finish(login, status);
}

void meter_codex_login_step(meter_codex_login_t *login, const meter_codex_login_ops_t *ops)
{
    if (!active(login)) return;
    if (!ops || !ops->monotonic_s || !ops->begin || !ops->poll || !ops->persist ||
        !ops->verification_uri || strncmp(ops->verification_uri, "https://", 8) || !ops->verification_uri[8]) {
        finish(login, METER_CODEX_LOGIN_UNAVAILABLE);
        return;
    }
    if (cancelled(ops)) {
        meter_codex_login_cancel(login);
        return;
    }
    const uint64_t now = ops->monotonic_s(ops->ctx);
    if (login->status == METER_CODEX_LOGIN_REQUESTED) begin(login, ops, now);
    else if (now >= login->deadline_s) finish(login, METER_CODEX_LOGIN_EXPIRED);
    else if (now >= login->next_poll_s) poll(login, ops, now);
}

meter_codex_login_view_t meter_codex_login_view(const meter_codex_login_t *login,
                                               const meter_codex_login_ops_t *ops)
{
    meter_codex_login_view_t view = {.status = login->status};
    if (view.status == METER_CODEX_LOGIN_WAITING) {
        const uint64_t now = ops->monotonic_s(ops->ctx);
        if (now >= login->deadline_s) {
            view.status = METER_CODEX_LOGIN_EXPIRED;
        } else if (!cancelled(ops)) {
            view.verification_uri = ops->verification_uri;
            view.user_code = login->challenge.user_code;
            view.remaining_s = (uint32_t)(login->deadline_s - now);
        } else {
            view.status = METER_CODEX_LOGIN_CANCELLED;
        }
    }
    return view;
}
