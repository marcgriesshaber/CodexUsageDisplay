#include "meter_codex_poll.h"

#define BACKOFF_INITIAL_S 30

static uint64_t deadline(uint64_t now_s, uint64_t delay_s)
{
    return delay_s > UINT64_MAX - now_s ? UINT64_MAX : now_s + delay_s;
}

void meter_codex_poll_init(meter_codex_poll_t *poll, uint32_t interval_s)
{
    if (interval_s < METER_CODEX_POLL_MIN_S) {
        interval_s = METER_CODEX_POLL_MIN_S;
    } else if (interval_s > METER_CODEX_POLL_MAX_S) {
        interval_s = METER_CODEX_POLL_MAX_S;
    }
    *poll = (meter_codex_poll_t){.interval_s = interval_s};
}

bool meter_codex_poll_begin(meter_codex_poll_t *poll, uint64_t now_s, bool ready, bool manual)
{
    if (!ready || poll->in_flight || poll->suspended_for_auth) {
        return false;
    }
    if (manual ? (now_s < poll->manual_after_s ||
                  (poll->error != METER_CODEX_POLL_OK && now_s < poll->next_poll_s))
               : now_s < poll->next_poll_s) {
        return false;
    }
    poll->in_flight = true;
    return true;
}

static meter_codex_poll_error_t result(int status, const meter_codex_usage_t *usage)
{
    switch (status) {
    case 0:   return METER_CODEX_POLL_TRANSPORT;
    case 200: return usage && usage->limit_count ? METER_CODEX_POLL_OK : METER_CODEX_POLL_BAD_PAYLOAD;
    case 401: return METER_CODEX_POLL_AUTH_REQUIRED;
    case 403: return METER_CODEX_POLL_FORBIDDEN;
    case 429: return METER_CODEX_POLL_RATE_LIMITED;
    default:  return METER_CODEX_POLL_HTTP_ERROR;
    }
}

bool meter_codex_poll_complete(meter_codex_poll_t *poll, uint64_t now_s, int http_status,
                              const meter_codex_usage_t *usage, uint64_t retry_after_s,
                              uint32_t jitter_s)
{
    if (!poll->in_flight) {
        return false;
    }
    poll->in_flight = false;
    poll->error = result(http_status, usage);
    poll->suspended_for_auth = poll->error == METER_CODEX_POLL_AUTH_REQUIRED ||
                               poll->error == METER_CODEX_POLL_FORBIDDEN;
    poll->manual_after_s = deadline(now_s, METER_CODEX_MANUAL_COOLDOWN_S);
    uint64_t delay_s = poll->interval_s;
    if (poll->error == METER_CODEX_POLL_OK) {
        poll->usage = *usage;
        poll->has_usage = true;
        poll->last_success_s = now_s;
        poll->backoff_s = 0;
    } else if (!poll->suspended_for_auth) {
        uint32_t backoff_s = poll->backoff_s ? poll->backoff_s * 2 : BACKOFF_INITIAL_S;
        if (poll->error == METER_CODEX_POLL_RATE_LIMITED && backoff_s < METER_CODEX_POLL_MIN_S) {
            backoff_s = METER_CODEX_POLL_MIN_S;
        }
        if (backoff_s > METER_CODEX_POLL_MAX_S) {
            backoff_s = METER_CODEX_POLL_MAX_S;
        }
        poll->backoff_s = backoff_s;
        if (jitter_s > METER_CODEX_JITTER_MAX_S) {
            jitter_s = METER_CODEX_JITTER_MAX_S;
        }
        delay_s = (uint64_t)backoff_s + jitter_s;
        if ((http_status == 429 || http_status == 503) && retry_after_s > delay_s) {
            delay_s = retry_after_s;
        }
    }
    poll->next_poll_s = deadline(now_s, delay_s);
    return true;
}

void meter_codex_poll_reauthenticated(meter_codex_poll_t *poll)
{
    if (poll->suspended_for_auth) {
        poll->suspended_for_auth = false;
        poll->backoff_s = 0;
        poll->next_poll_s = 0;
        poll->manual_after_s = 0;
    }
}

meter_codex_freshness_t meter_codex_poll_freshness(const meter_codex_poll_t *poll,
                                                  uint64_t now_s, bool ready)
{
    if (!poll->has_usage) {
        return METER_CODEX_NO_DATA;
    }
    return ready && poll->error == METER_CODEX_POLL_OK &&
                   now_s - poll->last_success_s < 2u * poll->interval_s
               ? METER_CODEX_FRESH : METER_CODEX_STALE;
}
