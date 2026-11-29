// Reuse the ESP-TLS/OpenSSL test shim without changing the standalone HTTPS suite.
#define main quota_https_test_main
#include "../codex_https/openssl_test.c"
#undef main

#include <errno.h>
#include <stdio.h>
#include "meter_codex_account_worker.h"

static meter_codex_account_worker_t worker;
static struct {
    const char *file, *temporary, *issued, *rotate;
    uint64_t now, utc;
    unsigned begins, polls, saves, refreshes;
    bool cancel, cancel_on_poll, pending, fail_save, fail_erase, retry_refresh;
} fixture;

static void issue(meter_codex_login_session_t *out, const char *record)
{
    out->size = strlen(record);
    memcpy(out->bytes, record, out->size);
}

static uint64_t monotonic(void *ctx) { (void)ctx; return fixture.now; }
static uint64_t trusted(void *ctx) { (void)ctx; return fixture.utc; }
static bool cancelled(void *ctx) { (void)ctx; return fixture.cancel; }

static bool begin(void *ctx, meter_codex_login_challenge_t *out)
{
    (void)ctx;
    fixture.begins++;
    *out = (meter_codex_login_challenge_t){.user_code = "AB-CD", .device_code = {42},
        .device_code_size = 1, .expires_in_s = 20, .interval_s = 5};
    return true;
}

static meter_codex_login_poll_result_t poll(void *ctx, const uint8_t *code, size_t size,
                                           meter_codex_login_session_t *out)
{
    (void)ctx;
    assert(size == 1 && code[0] == 42);
    fixture.polls++;
    if (fixture.pending) return METER_CODEX_LOGIN_POLL_PENDING;
    fixture.cancel = fixture.cancel_on_poll;
    issue(out, fixture.issued);
    return METER_CODEX_LOGIN_POLL_AUTHORIZED;
}

static bool inspect(void *ctx, const meter_codex_login_session_t *record, meter_codex_account_fields_t *out)
{
    (void)ctx;
    if (record->size != 4 || record->bytes[1] != ':' || record->bytes[0] != record->bytes[2]) return false;
    *out = (meter_codex_account_fields_t){.account_size = 1, .token_offset = 2, .token_size = 2};
    return true;
}

static meter_codex_refresh_result_t refresh(void *ctx, const meter_codex_login_session_t *current,
                                            meter_codex_login_session_t *out)
{
    (void)ctx;
    fixture.refreshes++;
    assert(current->size == 4 && fixture.rotate);
    if (fixture.retry_refresh) return METER_CODEX_REFRESH_RETRY_LATER;
    issue(out, fixture.rotate);
    return METER_CODEX_REFRESH_RENEWED;
}

static meter_codex_account_restore_t load(void *ctx, meter_codex_login_session_t *out)
{
    (void)ctx;
    FILE *file = fopen(fixture.file, "rb");
    if (!file) return errno == ENOENT ? METER_CODEX_ACCOUNT_STORE_EMPTY : METER_CODEX_ACCOUNT_STORE_ERROR;
    out->size = fread(out->bytes, 1, sizeof(out->bytes), file);
    bool complete = feof(file) && !ferror(file);
    assert(fclose(file) == 0);
    return complete ? METER_CODEX_ACCOUNT_STORE_LOADED : METER_CODEX_ACCOUNT_STORE_ERROR;
}

static bool save(void *ctx, const uint8_t *record, size_t size)
{
    (void)ctx;
    fixture.saves++;
    if (fixture.fail_save) return false;
    FILE *file = fopen(fixture.temporary, "wb");
    assert(file && fwrite(record, 1, size, file) == size && fclose(file) == 0);
    assert(rename(fixture.temporary, fixture.file) == 0);
    return true;
}

static bool erase(void *ctx)
{
    (void)ctx;
    return !fixture.fail_erase && (!remove(fixture.file) || errno == ENOENT);
}

static const meter_codex_account_worker_ops_t ops = {
    .verification_uri = "https://fixture.invalid/verify", .monotonic_s = monotonic, .trusted_utc = trusted,
    .begin = begin, .poll = poll, .inspect = inspect, .refresh = refresh, .cancel_requested = cancelled,
    .load = load, .save = save, .erase = erase,
};

static bool step(void) { return meter_codex_account_worker_step(&worker, true, false, 0); }

static void challenge(void)
{
    assert(meter_codex_account_worker_start(&worker));
    assert(!meter_codex_account_worker_start(&worker) && !step());
    meter_codex_login_view_t view = meter_codex_account_worker_login_view(&worker);
    assert(view.status == METER_CODEX_LOGIN_WAITING && view.remaining_s == 20);
    assert(!strcmp(view.verification_uri, ops.verification_uri) && !strcmp(view.user_code, "AB-CD"));
}

static void authorize(const char *record, meter_codex_login_status_t expected)
{
    fixture.issued = record;
    challenge();
    fixture.now += 5;
    assert(!step());
    meter_codex_login_view_t view = meter_codex_account_worker_login_view(&worker);
    assert(view.status == expected && !view.user_code && !view.verification_uri);
    assert(!worker.login.challenge.device_code_size && !worker.candidate.size);
}

static void check_saved(const char *record)
{
    meter_codex_login_session_t out;
    assert(load(NULL, &out) == METER_CODEX_ACCOUNT_STORE_LOADED);
    assert(out.size == 4 && !memcmp(out.bytes, record, 4));
}

static void check_quota(int used)
{
    assert(worker.quota.has_usage && worker.quota.usage.limit_count == 1);
    assert(worker.quota.usage.limits[0].primary.used_percent == used);
    assert(!worker.https.token && !worker.https.token_size);
    for (size_t i = 0; i < sizeof(worker.https.body); i++) assert(!worker.https.body[i]);
}

static void pair(void)
{
    assert(meter_codex_account_worker_init(&worker, &ops, 300) == METER_CODEX_ACCOUNT_STORE_EMPTY);
    assert(!step() && !fixture.begins);
    assert(meter_codex_account_worker_start(&worker));
    fixture.utc = 0;
    assert(!step() && !fixture.begins);
    fixture.utc = 784111777;
    assert(!meter_codex_account_worker_step(&worker, false, false, 0) && !fixture.begins);
    meter_codex_account_worker_cancel(&worker);
    assert(worker.login.status == METER_CODEX_LOGIN_CANCELLED);

    fixture.pending = true;
    challenge();
    fixture.now += 4;
    assert(!step() && !fixture.polls);
    fixture.now++;
    assert(!meter_codex_account_worker_step(&worker, false, false, 0) && !fixture.polls);
    assert(!step() && fixture.polls == 1 && worker.login.status == METER_CODEX_LOGIN_WAITING);
    fixture.now += 15;
    assert(!meter_codex_account_worker_step(&worker, false, false, 0));
    assert(fixture.polls == 1 && worker.login.status == METER_CODEX_LOGIN_EXPIRED);
    fixture.pending = false;
    fixture.cancel_on_poll = true;
    authorize("A:A1", METER_CODEX_LOGIN_CANCELLED);
    assert(!fixture.saves && !step());
    fixture.cancel_on_poll = fixture.cancel = false;

    authorize("A:A1", METER_CODEX_LOGIN_SAVED);
    assert(fixture.saves == 1 && !worker.quota.has_usage && step());
    check_saved("A:A1");
    check_quota(12);
    assert(!step() && !meter_codex_account_worker_step(&worker, true, true, 0));
}

static void rotate(void)
{
    assert(meter_codex_account_worker_init(&worker, &ops, 300) == METER_CODEX_ACCOUNT_STORE_LOADED);
    assert(!fixture.begins && !worker.quota.has_usage && worker.login.status == METER_CODEX_LOGIN_IDLE);
    fixture.rotate = "A:A2";
    fixture.retry_refresh = true;
    assert(step() && fixture.refreshes == 1 && !fixture.saves && worker.quota.error == METER_CODEX_POLL_TRANSPORT);
    assert(!step());
    fixture.retry_refresh = false;
    fixture.now = worker.quota.next_poll_s;
    assert(step() && fixture.refreshes == 2 && fixture.saves == 1);
    check_saved("A:A2");
    check_quota(34);

    fixture.now += 60;
    assert(meter_codex_account_worker_step(&worker, true, true, 0));
    assert(worker.quota.error == METER_CODEX_POLL_RATE_LIMITED && worker.quota.next_poll_s == fixture.now + 350);
    assert(!meter_codex_account_worker_step(&worker, true, true, 0));
    fixture.now = worker.quota.next_poll_s;
    fixture.rotate = "B:B1";
    assert(step() && fixture.refreshes == 3 && fixture.saves == 1 && worker.quota.suspended_for_auth);
    assert(meter_codex_poll_freshness(&worker.quota, fixture.now, true) == METER_CODEX_STALE && !step());
    check_quota(34);
    authorize("A:A2", METER_CODEX_LOGIN_SAVED);
    assert(!worker.quota.suspended_for_auth && meter_codex_poll_freshness(&worker.quota, fixture.now, true) == METER_CODEX_STALE);
    assert(step());
    check_quota(56);
}

static void logout(void)
{
    assert(meter_codex_account_worker_init(&worker, &ops, 300) == METER_CODEX_ACCOUNT_STORE_LOADED);
    assert(!worker.quota.has_usage && step());
    check_quota(56);
    fixture.fail_save = true;
    authorize("B:B1", METER_CODEX_LOGIN_STORAGE_FAILED);
    check_quota(56);
    check_saved("A:A2");
    fixture.fail_save = false;
    authorize("B:B1", METER_CODEX_LOGIN_SAVED);
    assert(!worker.quota.has_usage && !worker.quota.usage.limit_count && step());
    check_quota(78);

    fixture.now = worker.quota.next_poll_s;
    fixture.fail_save = true;
    fixture.rotate = "B:B2";
    assert(step() && fixture.refreshes == 1 && worker.quota.suspended_for_auth && !step());
    check_saved("B:B1");
    fixture.fail_save = false;
    authorize("B:B2", METER_CODEX_LOGIN_SAVED);
    fixture.rotate = "B:B3";
    assert(step() && fixture.refreshes == 2 && worker.quota.suspended_for_auth && !step());
    check_saved("B:B3");
    authorize("B:B3", METER_CODEX_LOGIN_SAVED);
    assert(step() && fixture.refreshes == 2 && worker.quota.error == METER_CODEX_POLL_FORBIDDEN && !step());

    challenge();
    fixture.fail_erase = true;
    assert(!meter_codex_account_worker_logout(&worker));
    assert(!worker.session.size && !worker.quota.has_usage && !worker.login.challenge.device_code_size);
    assert(!meter_codex_account_worker_start(&worker) && !step());
    check_saved("B:B3");
    fixture.fail_erase = false;
    assert(meter_codex_account_worker_logout(&worker) && !step());
}

int main(int argc, char **argv)
{
    assert(argc == 5);
    signal(SIGPIPE, SIG_IGN);
    ca_file = argv[1];
    fixture.file = argv[2];
    fixture.temporary = argv[3];
    fixture.utc = 784111777;
    if (!strcmp(argv[4], "pair")) pair();
    else if (!strcmp(argv[4], "rotate")) rotate();
    else if (!strcmp(argv[4], "logout")) logout();
    else {
        assert(!strcmp(argv[4], "empty") || !strcmp(argv[4], "invalid"));
        assert(meter_codex_account_worker_init(&worker, &ops, 300) ==
            (!strcmp(argv[4], "empty") ? METER_CODEX_ACCOUNT_STORE_EMPTY : METER_CODEX_ACCOUNT_STORE_ERROR));
        assert(!worker.session.size && !step() && !fixture.begins && !worker.quota.has_usage);
        assert(meter_codex_account_worker_logout(&worker));
    }
}
