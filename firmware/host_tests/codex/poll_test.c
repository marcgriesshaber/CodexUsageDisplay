#ifdef NDEBUG
#undef NDEBUG
#endif

#include <assert.h>
#include <stdio.h>

#include "meter_codex_poll.h"

static const meter_codex_usage_t sample = {
    .fetched_at_utc = 1900000000, .limit_count = 1,
    .limits = {{.id = "codex", .primary = {.present = true, .used_percent = 42}}},
};

static void normal_and_manual(void)
{
    meter_codex_poll_t poll;
    meter_codex_poll_init(&poll, 0);
    assert(poll.interval_s == 300);
    assert(meter_codex_poll_freshness(&poll, 0, true) == METER_CODEX_NO_DATA);
    assert(!meter_codex_poll_begin(&poll, 0, false, false));
    assert(!meter_codex_poll_begin(&poll, 0, false, true));
    assert(!meter_codex_poll_complete(&poll, 0, 200, &sample, 0, 0));
    assert(meter_codex_poll_begin(&poll, 0, true, false));
    assert(!meter_codex_poll_begin(&poll, 100, true, true));
    assert(!meter_codex_poll_begin(&poll, 100, true, false));
    assert(meter_codex_poll_complete(&poll, 100, 200, &sample, 0, 0));
    assert(poll.last_success_s == 100 && poll.next_poll_s == 400);
    assert(meter_codex_poll_freshness(&poll, 100, false) == METER_CODEX_STALE);
    assert(meter_codex_poll_freshness(&poll, 699, true) == METER_CODEX_FRESH);
    assert(meter_codex_poll_freshness(&poll, 700, true) == METER_CODEX_STALE);
    assert(!meter_codex_poll_begin(&poll, 159, true, true));
    assert(!meter_codex_poll_begin(&poll, 160, true, false));
    assert(meter_codex_poll_begin(&poll, 160, true, true));
    assert(meter_codex_poll_complete(&poll, 161, 200, &sample, 0, 0));
    assert(!meter_codex_poll_begin(&poll, 460, true, false));
    assert(meter_codex_poll_begin(&poll, 461, true, false));
}

static void failures_and_recovery(void)
{
    meter_codex_poll_t poll;
    meter_codex_poll_init(&poll, 3600);
    assert(poll.interval_s == 900);
    assert(meter_codex_poll_begin(&poll, 0, true, false));
    assert(meter_codex_poll_complete(&poll, 1, 200, &sample, 0, 0));
    const int statuses[] = {0, 200, 502, 503, 502, 503, 502};
    const unsigned delays[] = {45, 75, 135, 255, 495, 915, 915};
    const meter_codex_poll_error_t errors[] = {
        METER_CODEX_POLL_TRANSPORT, METER_CODEX_POLL_BAD_PAYLOAD, METER_CODEX_POLL_HTTP_ERROR,
    };
    for (size_t i = 0; i < sizeof(statuses) / sizeof(statuses[0]); ++i) {
        uint64_t now = poll.next_poll_s;
        assert(meter_codex_poll_begin(&poll, now, true, false));
        assert(meter_codex_poll_complete(&poll, now, statuses[i], NULL,
                                         statuses[i] == 503 ? 0 : 3000, 200));
        assert(poll.next_poll_s == now + delays[i]);
        assert(poll.error == errors[i < 3 ? i : 2]);
        assert(!meter_codex_poll_begin(&poll, poll.next_poll_s - 1, true, true));
        assert(!meter_codex_poll_begin(&poll, poll.next_poll_s - 1, true, false));
        assert(meter_codex_poll_freshness(&poll, now, true) == METER_CODEX_STALE);
        assert(poll.last_success_s == 1 && poll.usage.limits[0].primary.used_percent == 42);
    }
    uint64_t recovery = poll.next_poll_s + 10;
    assert(!meter_codex_poll_begin(&poll, recovery, false, false));
    assert(meter_codex_poll_begin(&poll, recovery, true, false));
    assert(meter_codex_poll_complete(&poll, recovery, 200, &sample, 0, 12));
    assert(poll.error == METER_CODEX_POLL_OK && poll.backoff_s == 0);
    assert(poll.next_poll_s == recovery + 900 && poll.last_success_s == recovery);
    assert(meter_codex_poll_freshness(&poll, recovery, true) == METER_CODEX_FRESH);
}

static void rate_limit_and_auth(void)
{
    meter_codex_poll_t poll;
    meter_codex_poll_init(&poll, 300);
    assert(meter_codex_poll_begin(&poll, 0, true, false));
    assert(meter_codex_poll_complete(&poll, 1, 429, &sample, 0, 7));
    assert(poll.error == METER_CODEX_POLL_RATE_LIMITED && poll.next_poll_s == 308);
    assert(!meter_codex_poll_begin(&poll, 307, true, true));
    assert(meter_codex_poll_freshness(&poll, 308, true) == METER_CODEX_NO_DATA);
    assert(meter_codex_poll_begin(&poll, 308, true, false));
    assert(meter_codex_poll_complete(&poll, 309, 429, NULL, 5000, 7));
    assert(poll.next_poll_s == 5309);
    meter_codex_poll_reauthenticated(&poll);
    assert(!meter_codex_poll_begin(&poll, 5308, true, true));
    assert(!meter_codex_poll_begin(&poll, 5308, true, false));
    assert(meter_codex_poll_begin(&poll, 5309, true, true));
    assert(meter_codex_poll_complete(&poll, 5310, 200, &sample, 0, 0));
    assert(meter_codex_poll_begin(&poll, 5610, true, false));
    assert(meter_codex_poll_complete(&poll, 5611, 401, NULL, 0, 0));
    assert(poll.error == METER_CODEX_POLL_AUTH_REQUIRED);
    assert(!meter_codex_poll_begin(&poll, 9000, true, true));
    assert(!meter_codex_poll_begin(&poll, 9000, true, false));
    meter_codex_poll_reauthenticated(&poll);
    assert(!poll.suspended_for_auth && poll.error == METER_CODEX_POLL_AUTH_REQUIRED);
    assert(meter_codex_poll_freshness(&poll, 5612, true) == METER_CODEX_STALE);
    assert(meter_codex_poll_begin(&poll, 5612, true, false));
    assert(meter_codex_poll_complete(&poll, 5613, 403, NULL, 0, 0));
    assert(poll.error == METER_CODEX_POLL_FORBIDDEN);
    assert(!meter_codex_poll_begin(&poll, 9000, true, true));
    assert(!meter_codex_poll_begin(&poll, 9000, true, false));
    assert(poll.last_success_s == 5310);
    meter_codex_poll_init(&poll, 300);
    assert(!poll.has_usage && poll.usage.limit_count == 0);
    assert(meter_codex_poll_begin(&poll, 9000, true, false));
    assert(meter_codex_poll_complete(&poll, 9001, 503, NULL, 4000, 15));
    assert(poll.error == METER_CODEX_POLL_HTTP_ERROR && poll.next_poll_s == 13001);
    assert(!meter_codex_poll_begin(&poll, 13000, true, true));
    assert(meter_codex_poll_begin(&poll, 13001, true, false));
    assert(meter_codex_poll_complete(&poll, 13002, 429, NULL, UINT64_MAX, 15));
    assert(poll.next_poll_s == UINT64_MAX);
    assert(!meter_codex_poll_begin(&poll, UINT64_MAX - 1, true, true));
}

int main(void)
{
    normal_and_manual();
    failures_and_recovery();
    rate_limit_and_auth();
    puts("Codex poll policy cases passed");
    return 0;
}
