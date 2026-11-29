#include "meter_codex_fetch.h"

bool meter_codex_fetch_run(meter_codex_poll_t *poll, const meter_codex_fetch_ops_t *ops,
                          bool ready, bool manual, uint32_t jitter_s)
{
    if (!meter_codex_poll_begin(poll, ops->monotonic_s(ops->ctx), ready, manual)) {
        return false;
    }

    meter_codex_fetch_reply_t reply = ops->request(ops->ctx);
    if (reply.http_status == 401 && ops->refresh) {
        switch (ops->refresh(ops->ctx)) {
        case METER_CODEX_REFRESH_RENEWED:
            reply = ops->request(ops->ctx);
            break;
        case METER_CODEX_REFRESH_RETRY_LATER:
            reply = (meter_codex_fetch_reply_t){0};
            break;
        case METER_CODEX_REFRESH_REAUTH_REQUIRED:
            break;
        }
    }

    meter_codex_usage_t usage;
    const meter_codex_usage_t *snapshot = NULL;
    if (reply.http_status == 200) {
        if (!reply.received_at_utc) {
            reply.http_status = 0;
        } else if (meter_codex_usage_parse(reply.body, reply.body_size, reply.received_at_utc, &usage)) {
            snapshot = &usage;
        }
    }
    meter_codex_poll_complete(poll, ops->monotonic_s(ops->ctx), reply.http_status,
                              snapshot, reply.retry_after_s, jitter_s);
    return true;
}
