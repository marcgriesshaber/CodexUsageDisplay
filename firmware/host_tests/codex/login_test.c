#include "meter_codex_login.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static const uint8_t fixture_device_code[] = {0x11, 0x00, 0x22};
static const uint8_t fixture_session[] = {0x33, 0x00, 0x44};

typedef struct {
    uint64_t now;
    uint32_t interval, lifetime, request_time, poll_time;
    unsigned starts, polls, saves;
    bool reject_begin, reject_save, cancel_on_poll, cancelled;
    char bad_code;
    size_t device_size, session_size;
    meter_codex_login_poll_result_t result;
    uint8_t stored[sizeof(fixture_session)];
} fake_t;

static uint64_t clock_s(void *ctx) { return ((fake_t *)ctx)->now; }
static bool cancel_requested(void *ctx) { return ((fake_t *)ctx)->cancelled; }

static bool fake_begin(void *ctx, meter_codex_login_challenge_t *challenge)
{
    fake_t *f = ctx;
    ++f->starts;
    f->now += f->request_time;
    strcpy(challenge->user_code, "FIXTURE-1234");
    if (f->bad_code) memset(challenge->user_code, f->bad_code, sizeof(challenge->user_code));
    memcpy(challenge->device_code, fixture_device_code, sizeof(fixture_device_code));
    challenge->device_code_size = f->device_size;
    challenge->expires_in_s = f->lifetime;
    challenge->interval_s = f->interval;
    return !f->reject_begin;
}

static meter_codex_login_poll_result_t fake_poll(void *ctx, const uint8_t *code, size_t size,
                                                 meter_codex_login_session_t *session)
{
    fake_t *f = ctx;
    ++f->polls;
    f->now += f->poll_time;
    f->cancelled = f->cancel_on_poll;
    assert(size == sizeof(fixture_device_code) && !memcmp(code, fixture_device_code, size));
    memcpy(session->bytes, fixture_session, sizeof(fixture_session));
    session->size = f->session_size;
    return f->result;
}

static bool fake_persist(void *ctx, const uint8_t *session, size_t size)
{
    fake_t *f = ctx;
    ++f->saves;
    assert(size == sizeof(fixture_session) && !memcmp(session, fixture_session, size));
    if (f->reject_save) return false;
    memcpy(f->stored, session, size);
    return true;
}

static meter_codex_login_ops_t operations(fake_t *f)
{
    return (meter_codex_login_ops_t){.verification_uri = "https://login.example.invalid",
        .monotonic_s = clock_s, .begin = fake_begin, .poll = fake_poll, .persist = fake_persist,
        .cancel_requested = cancel_requested, .ctx = f};
}

static fake_t defaults(void)
{
    return (fake_t){.lifetime = 60, .device_size = sizeof(fixture_device_code),
                    .session_size = sizeof(fixture_session), .stored = {0x99}};
}

static void assert_hidden(meter_codex_login_view_t view, meter_codex_login_status_t status)
{
    assert(view.status == status && !view.user_code && !view.verification_uri && !view.remaining_s);
}

static void assert_finished(meter_codex_login_t *login, const meter_codex_login_ops_t *ops,
                            meter_codex_login_status_t status)
{
    assert_hidden(meter_codex_login_view(login, ops), status);
    assert(!login->next_poll_s && !login->deadline_s);
    const unsigned char *buf = (const unsigned char *)&login->challenge;
    for (size_t i = 0; i < sizeof(login->challenge); ++i) assert(!buf[i]);
}

static void start(meter_codex_login_t *login, meter_codex_login_ops_t *ops)
{
    assert(meter_codex_login_start(login));
    meter_codex_login_step(login, ops);
}

static void test_owner_only(void)
{
    fake_t f = defaults();
    meter_codex_login_ops_t ops = operations(&f);
    meter_codex_login_t login = {0};
    meter_codex_login_step(&login, &ops);
    assert_finished(&login, &ops, METER_CODEX_LOGIN_IDLE);
    assert(meter_codex_login_start(&login) && !meter_codex_login_start(&login));
    assert_hidden(meter_codex_login_view(&login, &ops), METER_CODEX_LOGIN_REQUESTED);
    meter_codex_login_cancel(&login);
    meter_codex_login_step(&login, &ops);
    assert_finished(&login, &ops, METER_CODEX_LOGIN_CANCELLED);
    assert(!f.starts && !f.polls && !f.saves);
    start(&login, NULL);
    assert_finished(&login, NULL, METER_CODEX_LOGIN_UNAVAILABLE);
    ops.verification_uri = "http://login.example.invalid";
    start(&login, &ops);
    assert_finished(&login, &ops, METER_CODEX_LOGIN_UNAVAILABLE);
    assert(!f.starts);
}

static void test_schedule(void)
{
    fake_t f = defaults();
    f.interval = 6;
    f.request_time = 2;
    f.poll_time = 2;
    meter_codex_login_ops_t ops = operations(&f);
    meter_codex_login_t login = {0};
    start(&login, &ops);
    const meter_codex_login_view_t view = meter_codex_login_view(&login, &ops);
    assert(!strcmp(view.user_code, "FIXTURE-1234") && !strcmp(view.verification_uri, ops.verification_uri));
    assert(view.remaining_s == 58 && login.next_poll_s == 8 && f.starts == 1);
    f.now = 7;
    meter_codex_login_step(&login, &ops);
    assert(!f.polls && !f.saves && !meter_codex_login_start(&login));
    f.result = METER_CODEX_LOGIN_POLL_PENDING;
    f.now = 8;
    meter_codex_login_step(&login, &ops);
    assert(f.polls == 1 && login.next_poll_s == 16);
    f.result = METER_CODEX_LOGIN_POLL_SLOW_DOWN;
    f.now = 16;
    meter_codex_login_step(&login, &ops);
    assert(f.polls == 2 && login.next_poll_s == 29);
    f.now = 28;
    meter_codex_login_step(&login, &ops);
    assert(f.polls == 2);
    f.now = 29;
    meter_codex_login_step(&login, &ops);
    assert(f.polls == 3 && login.next_poll_s == 47);
    f.result = METER_CODEX_LOGIN_POLL_PENDING;
    f.now = 47;
    meter_codex_login_step(&login, &ops);
    assert(f.polls == 4 && login.next_poll_s == 60 && !f.saves);
    f.now = 60;
    assert_hidden(meter_codex_login_view(&login, &ops), METER_CODEX_LOGIN_EXPIRED);
    meter_codex_login_step(&login, &ops);
    assert_finished(&login, &ops, METER_CODEX_LOGIN_EXPIRED);
    assert(f.polls == 4);
}

static void test_terminal(void)
{
    const struct {
        meter_codex_login_poll_result_t result;
        meter_codex_login_status_t expected;
        uint32_t latency;
        bool bad_session, reject_save, cancel;
    } cases[] = {
        {METER_CODEX_LOGIN_POLL_DENIED, METER_CODEX_LOGIN_DENIED, 0, false, false, false},
        {METER_CODEX_LOGIN_POLL_EXPIRED, METER_CODEX_LOGIN_EXPIRED, 0, false, false, false},
        {METER_CODEX_LOGIN_POLL_FAILED, METER_CODEX_LOGIN_FAILED, 0, false, false, false},
        {METER_CODEX_LOGIN_POLL_AUTHORIZED, METER_CODEX_LOGIN_FAILED, 0, true, false, false},
        {METER_CODEX_LOGIN_POLL_AUTHORIZED, METER_CODEX_LOGIN_EXPIRED, 55, false, false, false},
        {METER_CODEX_LOGIN_POLL_AUTHORIZED, METER_CODEX_LOGIN_CANCELLED, 0, false, false, true},
        {METER_CODEX_LOGIN_POLL_AUTHORIZED, METER_CODEX_LOGIN_STORAGE_FAILED, 0, false, true, false},
        {METER_CODEX_LOGIN_POLL_AUTHORIZED, METER_CODEX_LOGIN_SAVED, 0, false, false, false},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
        fake_t f = defaults();
        f.result = cases[i].result;
        f.poll_time = cases[i].latency;
        if (cases[i].bad_session) f.session_size = METER_CODEX_SESSION_CAP + 1;
        f.reject_save = cases[i].reject_save;
        f.cancel_on_poll = cases[i].cancel;
        meter_codex_login_t login = {0};
        meter_codex_login_ops_t ops = operations(&f);
        start(&login, &ops);
        f.now = 5;
        meter_codex_login_step(&login, &ops);
        meter_codex_login_step(&login, &ops);
        assert_finished(&login, &ops, cases[i].expected);
        const bool saved = cases[i].expected == METER_CODEX_LOGIN_SAVED;
        assert(f.starts == 1 && f.polls == 1 && f.saves == (unsigned)(saved || f.reject_save));
        if (saved) assert(!memcmp(f.stored, fixture_session, sizeof(f.stored)));
        else assert(f.stored[0] == 0x99);
    }
}

static void test_challenge_edges(void)
{
    for (int i = 0; i < 10; ++i) {
        fake_t f = defaults();
        meter_codex_login_ops_t ops = operations(&f);
        meter_codex_login_t login = {0};
        switch (i) {
        case 0: f.reject_begin = true; break;
        case 1: f.bad_code = 'A'; break; // Missing terminator.
        case 2: f.bad_code = '\n'; break;
        case 3: f.lifetime = 0; break;
        case 4: f.lifetime = METER_CODEX_LOGIN_MAX_LIFETIME_S + 1; break;
        case 5: f.device_size = 0; break;
        case 6: f.device_size = METER_CODEX_DEVICE_CODE_CAP + 1; break;
        case 7: f.now = UINT64_MAX - 1; break;
        case 8: f.request_time = 60; break;
        case 9: f.interval = UINT32_MAX; break;
        }
        start(&login, &ops);
        if (i == 9) {
            assert(login.next_poll_s == login.deadline_s);
            meter_codex_login_cancel(&login);
            assert_finished(&login, &ops, METER_CODEX_LOGIN_CANCELLED);
            f.interval = 1;
            start(&login, &ops);
            assert(login.next_poll_s == 5);
            meter_codex_login_cancel(&login);
        } else {
            assert_finished(&login, &ops, i == 8 ? METER_CODEX_LOGIN_EXPIRED : METER_CODEX_LOGIN_FAILED);
        }
        assert(!f.polls && !f.saves);
    }
}

static void test_poll_bound(void)
{
    fake_t f = defaults();
    f.lifetime = METER_CODEX_LOGIN_MAX_LIFETIME_S;
    f.interval = 1;
    f.result = METER_CODEX_LOGIN_POLL_PENDING;
    meter_codex_login_ops_t ops = operations(&f);
    meter_codex_login_t login = {0};
    start(&login, &ops);
    for (f.now = 1; f.now <= f.lifetime; ++f.now) {
        meter_codex_login_step(&login, &ops);
        meter_codex_login_step(&login, &ops);
    }
    assert_finished(&login, &ops, METER_CODEX_LOGIN_EXPIRED);
    assert(f.starts == 1 && f.polls == 179 && !f.saves);
}

int main(void)
{
    test_owner_only();
    test_challenge_edges();
    test_schedule();
    test_poll_bound();
    test_terminal();
    puts("Codex device login: all synthetic checks passed");
    return 0;
}
