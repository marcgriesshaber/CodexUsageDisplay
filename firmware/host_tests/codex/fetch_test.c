#ifdef NDEBUG
#undef NDEBUG
#endif

#include <assert.h>
#include <stdio.h>

#include "meter_codex_fetch.h"

typedef struct {
    meter_codex_poll_t *poll;
    meter_codex_fetch_reply_t replies[2];
    meter_codex_refresh_result_t refresh_result;
    uint64_t now;
    unsigned requests;
    unsigned refreshes;
} scenario_t;

static uint64_t monotonic_s(void *ctx)
{
    return ((scenario_t *)ctx)->now;
}

static meter_codex_fetch_reply_t request(void *ctx)
{
    scenario_t *s = ctx;
    assert(s->poll->in_flight && s->requests < 2);
    if (s->requests == 1) {
        assert(s->refreshes == 1 && s->refresh_result == METER_CODEX_REFRESH_RENEWED);
    }
    s->now += 2;
    return s->replies[s->requests++];
}

static meter_codex_refresh_result_t refresh(void *ctx)
{
    scenario_t *s = ctx;
    assert(s->poll->in_flight && s->requests == 1 && s->refreshes == 0);
    ++s->refreshes;
    s->now += 3;
    return s->refresh_result;
}

static void check_success(const meter_codex_poll_t *poll, uint64_t now, uint64_t utc)
{
    assert(!poll->in_flight && !poll->suspended_for_auth && poll->error == METER_CODEX_POLL_OK);
    assert(poll->last_success_s == now && poll->next_poll_s == now + 300);
    assert(meter_codex_poll_freshness(poll, now, true) == METER_CODEX_FRESH);
    assert(poll->usage.fetched_at_utc == utc && poll->usage.limit_count == 2);
    assert(poll->usage.limits[0].secondary.used_percent == 100);
    assert(poll->usage.limits[1].primary.reset_at_utc == utc + 300);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    char body[METER_CODEX_BODY_MAX + 1];
    FILE *fixture = fopen(argv[1], "rb");
    assert(fixture);
    const size_t size = fread(body, 1, sizeof(body), fixture);
    assert(size > 8 && size <= METER_CODEX_BODY_MAX && feof(fixture) && !ferror(fixture));
    fclose(fixture);
    const meter_codex_fetch_reply_t ok = {200, body, size, 1900000000, 0};

    meter_codex_poll_t poll;
    meter_codex_poll_init(&poll, 0);
    scenario_t s = {.poll = &poll, .replies = {ok}, .now = 10};
    meter_codex_fetch_ops_t ops = {monotonic_s, request, refresh, &s};
    assert(!meter_codex_fetch_run(&poll, &ops, false, true, 0) && s.requests == 0);
    assert(meter_codex_fetch_run(&poll, &ops, true, false, 0) && s.requests == 1);
    check_success(&poll, 12, ok.received_at_utc);
    s.now = 71;
    assert(!meter_codex_fetch_run(&poll, &ops, true, true, 0) && s.requests == 1);
    assert(!meter_codex_fetch_run(&poll, &ops, true, false, 0) && s.requests == 1);

    const struct {
        meter_codex_fetch_reply_t reply;
        meter_codex_poll_error_t error;
        uint64_t delay;
    } failures[] = {
        {{200, body, size / 2, ok.received_at_utc, 0}, METER_CODEX_POLL_BAD_PAYLOAD, 37},
        {{200, body, sizeof(body), ok.received_at_utc, 0}, METER_CODEX_POLL_BAD_PAYLOAD, 67},
        {{200, body, size, 0, 0}, METER_CODEX_POLL_TRANSPORT, 127},
        {{0}, METER_CODEX_POLL_TRANSPORT, 247},
        {{429, body, size, ok.received_at_utc, 4000}, METER_CODEX_POLL_RATE_LIMITED, 4000},
        {{503, body, size, ok.received_at_utc, 5000}, METER_CODEX_POLL_HTTP_ERROR, 5000},
    };
    for (size_t i = 0; i < sizeof(failures) / sizeof(failures[0]); ++i) {
        s = (scenario_t){.poll = &poll, .replies = {failures[i].reply},
                         .now = i == 0 ? 72 : poll.next_poll_s};
        assert(meter_codex_fetch_run(&poll, &ops, true, i == 0, 7));
        assert(!poll.in_flight && s.requests == 1 && s.refreshes == 0);
        assert(poll.error == failures[i].error && poll.next_poll_s == s.now + failures[i].delay);
        assert(poll.last_success_s == 12 && poll.usage.fetched_at_utc == ok.received_at_utc);
        assert(meter_codex_poll_freshness(&poll, s.now, true) == METER_CODEX_STALE);
        s.now = poll.next_poll_s - 1;
        assert(!meter_codex_fetch_run(&poll, &ops, true, false, 0));
        assert(!meter_codex_fetch_run(&poll, &ops, true, true, 0) && s.requests == 1);
    }

    meter_codex_fetch_reply_t renewed = ok;
    renewed.received_at_utc += 900;
    const uint64_t renewal_start = poll.next_poll_s;
    s = (scenario_t){.poll = &poll, .replies = {{.http_status = 401}, renewed},
                     .refresh_result = METER_CODEX_REFRESH_RENEWED, .now = renewal_start};
    assert(meter_codex_fetch_run(&poll, &ops, true, false, 0));
    assert(s.requests == 2 && s.refreshes == 1);
    check_success(&poll, renewal_start + 7, renewed.received_at_utc);

    const struct {
        int first, second;
        meter_codex_refresh_result_t refresh_result;
        meter_codex_poll_error_t error;
        unsigned requests, refreshes;
    } auth[] = {
        {401, 401, METER_CODEX_REFRESH_RENEWED, METER_CODEX_POLL_AUTH_REQUIRED, 2, 1},
        {401, 0, METER_CODEX_REFRESH_REAUTH_REQUIRED, METER_CODEX_POLL_AUTH_REQUIRED, 1, 1},
        {401, 0, METER_CODEX_REFRESH_RETRY_LATER, METER_CODEX_POLL_TRANSPORT, 1, 1},
        {403, 0, METER_CODEX_REFRESH_RENEWED, METER_CODEX_POLL_FORBIDDEN, 1, 0},
        {401, 0, METER_CODEX_REFRESH_RENEWED, METER_CODEX_POLL_AUTH_REQUIRED, 1, 0},
    };
    for (size_t i = 0; i < sizeof(auth) / sizeof(auth[0]); ++i) {
        s = (scenario_t){.poll = &poll, .replies = {{.http_status = auth[i].first},
                                                   {.http_status = auth[i].second}},
                         .refresh_result = auth[i].refresh_result, .now = poll.next_poll_s};
        ops.refresh = (auth[i].refreshes || auth[i].first == 403) ? refresh : NULL;
        assert(meter_codex_fetch_run(&poll, &ops, true, false, 0));
        assert(!poll.in_flight && poll.error == auth[i].error);
        assert(s.requests == auth[i].requests && s.refreshes == auth[i].refreshes);
        assert(poll.usage.fetched_at_utc == renewed.received_at_utc);
        if (auth[i].error == METER_CODEX_POLL_TRANSPORT) {
            assert(!poll.suspended_for_auth && poll.next_poll_s == s.now + 30);
        } else {
            assert(poll.suspended_for_auth);
            s.now = poll.next_poll_s;
            assert(!meter_codex_fetch_run(&poll, &ops, true, true, 0));
            assert(!meter_codex_fetch_run(&poll, &ops, true, false, 0));
            meter_codex_poll_reauthenticated(&poll);
        }
    }
    puts("Codex offline fetch cases passed");
    return 0;
}
