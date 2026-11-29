#include "meter_codex_account_provider.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

#define VERIFY "https://issuer.example/activate"
#define CLIENT_FORM "client_id=meter%2Btest%26%3D"
#define DEVICE_FORM CLIENT_FORM "&scope=quota.read+offline_access"
#define POLL_FORM CLIENT_FORM "&grant_type=urn%3Aietf%3Aparams%3Aoauth%3Agrant-type%3Adevice_code&device_code=D%2B%2F%26%3D+code"
#define REFRESH_FORM CLIENT_FORM "&grant_type=refresh_token&refresh_token="
#define CHALLENGE_PREFIX "{\"device_code\":\"D+/&= code\",\"user_code\":\"WXYZ-1234\",\"verification_uri\":\"" VERIFY "\","
#define CHALLENGE CHALLENGE_PREFIX "\"expires_in\":120,\"verification_uri_complete\":\"https://untrusted.example\",\"ext\":{\"ok\":[null,true,0,-1.2e+3,\"\\ud83d\\ude00\"]}}"
#define TOKEN(account, access, extras) "{\"token_type\":\"bEaReR\",\"account_id\":\"" account "\",\"access_token\":\"" access "\"" extras "}"
#define INITIAL TOKEN("acct.A", "initial-abc", ",\"expires_in\":3600,\"refresh_token\":\"refresh+one/=&\"")
#define ERROR(e) "{\"error\":\"" e "\"}"

static meter_codex_account_provider_t provider;
static meter_codex_account_worker_t worker;
static meter_codex_login_session_t saved, issued, next;
static meter_codex_account_worker_ops_t ops;
static uint64_t now;
static unsigned saves, requests, quota_requests;
static bool scripted, fail_save;
static const char *expected_url, *expected_form, *response, *quota_token, *retry_token;
static size_t response_size;
static int response_status, quota_status;

static void script(const char *url, const char *form, int status, const char *body)
{
    assert(!scripted);
    scripted = true;
    expected_url = url;
    expected_form = form;
    response_status = status;
    response = body;
    response_size = body ? strlen(body) : 0;
}

static int fixture_post(void *ctx, const char *url, const char *form, size_t n,
    char *body, size_t cap, size_t *size)
{
    assert(ctx == &requests && scripted);
    assert(!strcmp(url, expected_url) && n == strlen(expected_form) && !memcmp(form, expected_form, n));
    assert(cap == METER_CODEX_OAUTH_BODY_CAP && !*size);
    for (size_t i = 0; i < cap; i++) assert(!body[i]);
    if (response && response_size <= cap) memcpy(body, response, response_size);
    *size = response_size;
    scripted = false;
    requests++;
    return response_status;
}

static void all_zero(const void *buf, size_t n)
{
    const unsigned char *bytes = buf;
    for (size_t i = 0; i < n; i++) assert(!bytes[i]);
}

static void consumed(void)
{
    assert(!scripted);
    all_zero(provider.form, sizeof(provider.form));
    all_zero(provider.body, sizeof(provider.body));
}

static uint64_t clock_s(void *ctx) { assert(ctx == &provider); return now; }
static uint64_t utc(void *ctx) { assert(ctx == &provider); return 1760000000; }
static meter_codex_account_restore_t load(void *ctx, meter_codex_login_session_t *out)
{
    assert(ctx == &provider);
    *out = saved;
    return saved.size ? METER_CODEX_ACCOUNT_STORE_LOADED : METER_CODEX_ACCOUNT_STORE_EMPTY;
}
static bool save(void *ctx, const uint8_t *data, size_t n)
{
    assert(ctx == &provider && n <= sizeof(saved.bytes));
    if (fail_save) return false;
    saved.size = n;
    memcpy(saved.bytes, data, n);
    saves++;
    return true;
}
static bool erase(void *ctx)
{
    assert(ctx == &provider);
    saved = (meter_codex_login_session_t){0};
    return true;
}

meter_codex_fetch_reply_t meter_codex_https_request(void *ctx)
{
    meter_codex_https_t *https = ctx;
    assert(https->token_size == strlen(quota_token) && !memcmp(https->token, quota_token, https->token_size));
    quota_requests++;
    static const char body[] = "{\"rate_limit\":{\"primary_window\":{\"used_percent\":42,\"limit_window_seconds\":18000,\"reset_at\":1760003600}}}";
    int status = quota_status;
    quota_status = 200;
    if (status == 401 && retry_token) {
        quota_token = retry_token;
        retry_token = NULL;
    }
    return (meter_codex_fetch_reply_t){.http_status = status, .body = status == 200 ? body : NULL,
        .body_size = status == 200 ? sizeof(body) - 1 : 0, .received_at_utc = utc(https->clock_ctx)};
}

static void expect_token(const meter_codex_login_session_t *s, const char *token)
{
    meter_codex_account_fields_t f;
    assert(ops.inspect(ops.ctx, s, &f));
    assert(f.account_size == 6 && !memcmp(s->bytes + f.account_offset, "acct.A", f.account_size));
    assert(f.token_size == strlen(token) && !memcmp(s->bytes + f.token_offset, token, f.token_size));
}

static bool step(void)
{
    bool ran = meter_codex_account_worker_step(&worker, true, false, 0);
    consumed();
    return ran;
}

static void start(void)
{
    assert(meter_codex_account_worker_start(&worker));
    script("https://issuer.example/device", DEVICE_FORM, 200, CHALLENGE);
    assert(!step());
    meter_codex_login_view_t view = meter_codex_account_worker_login_view(&worker);
    assert(view.status == METER_CODEX_LOGIN_WAITING && view.remaining_s == 120);
    assert(!strcmp(view.verification_uri, VERIFY) && !strcmp(view.user_code, "WXYZ-1234"));
}

static void worker_flow(void)
{
    assert(meter_codex_account_worker_init(&worker, &ops, 300) == METER_CODEX_ACCOUNT_STORE_EMPTY);
    assert(!requests);
    now = 100;
    start();
    assert(worker.login.next_poll_s == 105);
    now = 104;
    assert(!step() && requests == 1);
    now = 105;
    script("https://issuer.example/token", POLL_FORM, 400, ERROR("authorization_pending"));
    assert(!step() && worker.login.next_poll_s == 110);
    now = 110;
    script("https://issuer.example/token", POLL_FORM, 400, ERROR("slow_down"));
    assert(!step() && worker.login.next_poll_s == 120);
    now = 120;
    script("https://issuer.example/token", POLL_FORM, METER_CODEX_OAUTH_POST_TIMEOUT, NULL);
    assert(!step() && worker.login.next_poll_s == 135);
    now = 135;
    script("https://issuer.example/token", POLL_FORM, 200, INITIAL);
    assert(!step() && worker.login.status == METER_CODEX_LOGIN_SAVED && saves == 1);
    expect_token(&saved, "initial-abc");
    assert(meter_codex_account_worker_init(&worker, &ops, 300) == METER_CODEX_ACCOUNT_STORE_LOADED);

    quota_status = 401;
    quota_token = "initial-abc";
    script("https://issuer.example/token", REFRESH_FORM "refresh%2Bone%2F%3D%26", 429, NULL);
    assert(step() && saves == 1 && quota_requests == 1 && worker.quota.error == METER_CODEX_POLL_TRANSPORT);
    now = worker.quota.next_poll_s;
    quota_status = 401;
    retry_token = "renewed-xyz";
    script("https://issuer.example/token", REFRESH_FORM "refresh%2Bone%2F%3D%26", 200,
        TOKEN("acct.A", "renewed-xyz", ",\"refresh_token\":\"refresh-two\""));
    /* The first request uses the old token; the immediate retry must use the saved one. */
    assert(meter_codex_account_worker_step(&worker, true, false, 0));
    consumed();
    assert(saves == 2 && quota_requests == 3 && worker.quota.has_usage);
    expect_token(&saved, "renewed-xyz");
    now = worker.quota.next_poll_s;
    quota_status = 401;
    script("https://issuer.example/token", REFRESH_FORM "refresh-two", 200,
        TOKEN("acct.B", "wrong-owner", ",\"refresh_token\":\"do-not-store\""));
    assert(step() && saves == 2 && quota_requests == 4 && worker.quota.suspended_for_auth && !step());
    expect_token(&saved, "renewed-xyz");

    start();
    now += 5;
    script("https://issuer.example/token", POLL_FORM, 200, INITIAL);
    fail_save = true;
    assert(!step() && saves == 2 && worker.login.status == METER_CODEX_LOGIN_STORAGE_FAILED);
    expect_token(&saved, "renewed-xyz");
    fail_save = false;
    assert(meter_codex_account_worker_logout(&worker) && !saved.size && !worker.session.size);
}

static void bad_challenge(size_t n, const char *body)
{
    meter_codex_login_challenge_t challenge;
    memset(&challenge, 0xaa, sizeof(challenge));
    script("https://issuer.example/device", DEVICE_FORM, 200, body);
    if (n) response_size = n;
    assert(!ops.begin(ops.ctx, &challenge));
    all_zero(&challenge, sizeof(challenge));
    consumed();
}

static void poll_result(int status, const char *body, meter_codex_login_poll_result_t result)
{
    script("https://issuer.example/token", POLL_FORM, status, body);
    assert(ops.poll(ops.ctx, (const uint8_t *)"D+/&= code", 10, &next) == result);
    if (result != METER_CODEX_LOGIN_POLL_AUTHORIZED) all_zero(&next, sizeof(next));
    consumed();
}

static void refresh_result(const char *form, int status, const char *body, meter_codex_refresh_result_t result)
{
    script("https://issuer.example/token", form, status, body);
    assert(ops.refresh(ops.ctx, &issued, &next) == result);
    if (result != METER_CODEX_REFRESH_RENEWED) all_zero(&next, sizeof(next));
    consumed();
}

static void bounds_and_status(void)
{
    bad_challenge(0, "{\"device_code\":\"d\",\"user_code\":\"AB\",\"verification_uri\":\"https://issuer.example/activate?lookalike\",\"expires_in\":60}");
    bad_challenge(0, CHALLENGE_PREFIX "\"expires_in\":120,\"interval\":0}");
    bad_challenge(0, CHALLENGE_PREFIX "\"expires_in\":901}");
    bad_challenge(0, CHALLENGE_PREFIX "\"expires_in\":1e2}");
    bad_challenge(0, CHALLENGE_PREFIX "\"expires_in\":060}");
    bad_challenge(0, CHALLENGE_PREFIX "\"expires_in\":120,\"\\u0069nterval\":5,\"interval\":10}");
    bad_challenge(0, CHALLENGE_PREFIX "\"expires_in\":120,\"x\":[[[[[[[[[1]]]]]]]]]}");
    bad_challenge(0, CHALLENGE_PREFIX "\"expires_in\":120,\"x\":\"\xc0\x80\"}");
    bad_challenge(0, CHALLENGE_PREFIX "\"expires_in\":120,\"x\":\"\\ud800\"}");
    bad_challenge(0, CHALLENGE "{}");
    bad_challenge(sizeof(CHALLENGE), CHALLENGE); /* Raw NUL in the supplied byte length. */
    bad_challenge(METER_CODEX_OAUTH_BODY_CAP + 1, NULL);

    poll_result(400, ERROR("access_denied"), METER_CODEX_LOGIN_POLL_DENIED);
    poll_result(400, ERROR("expired_token"), METER_CODEX_LOGIN_POLL_EXPIRED);
    poll_result(400, ERROR("unknown"), METER_CODEX_LOGIN_POLL_FAILED);
    poll_result(400, "{\"error\":\"authorization_pending\",\"access_token\":\"mixed\"}", METER_CODEX_LOGIN_POLL_FAILED);
    poll_result(429, ERROR("slow_down"), METER_CODEX_LOGIN_POLL_FAILED);
    poll_result(302, INITIAL, METER_CODEX_LOGIN_POLL_FAILED);
    poll_result(200, ERROR("authorization_pending"), METER_CODEX_LOGIN_POLL_FAILED);
    poll_result(200, TOKEN("acct.A", "a\\u0000b", ""), METER_CODEX_LOGIN_POLL_FAILED);
    poll_result(200, TOKEN("acct.A", "a\\r\\nb", ""), METER_CODEX_LOGIN_POLL_FAILED);
    poll_result(200, TOKEN("acct.A", "token", ",\"expires_in\":4294967297"), METER_CODEX_LOGIN_POLL_FAILED);
    poll_result(200, "{\"token_type\":\"Bearer\",\"access_token\":\"a\",\"id_token\":\"unverified\"}", METER_CODEX_LOGIN_POLL_FAILED);
    poll_result(200, TOKEN("acct.A", "token", ""), METER_CODEX_LOGIN_POLL_AUTHORIZED);
    unsigned before = requests;
    assert(ops.refresh(ops.ctx, &next, &issued) == METER_CODEX_REFRESH_REAUTH_REQUIRED && requests == before);

    poll_result(200, INITIAL, METER_CODEX_LOGIN_POLL_AUTHORIZED);
    issued = next;
    refresh_result(REFRESH_FORM "refresh%2Bone%2F%3D%26", 200, TOKEN("acct.A", "no-rotation", ""), METER_CODEX_REFRESH_RENEWED);
    expect_token(&next, "no-rotation");
    issued = next;
    refresh_result(REFRESH_FORM "refresh%2Bone%2F%3D%26", 400, ERROR("invalid_grant"), METER_CODEX_REFRESH_REAUTH_REQUIRED);
    refresh_result(REFRESH_FORM "refresh%2Bone%2F%3D%26", 503, NULL, METER_CODEX_REFRESH_RETRY_LATER);
    refresh_result(REFRESH_FORM "refresh%2Bone%2F%3D%26", 0, NULL, METER_CODEX_REFRESH_RETRY_LATER);
    refresh_result(REFRESH_FORM "refresh%2Bone%2F%3D%26", 200, TOKEN("acct.A", "a", ",\"refresh_token\":\"\""), METER_CODEX_REFRESH_REAUTH_REQUIRED);
    refresh_result(REFRESH_FORM "refresh%2Bone%2F%3D%26", 200, TOKEN("acct.A", "a", ",\"refresh_token\":false"), METER_CODEX_REFRESH_REAUTH_REQUIRED);
    meter_codex_account_fields_t fields;
    issued.size--;
    assert(!ops.inspect(ops.ctx, &issued, &fields));
    issued.size++;
    issued.bytes[4] ^= 1;
    assert(!ops.inspect(ops.ctx, &issued, &fields));
}

int main(int argc, char **argv)
{
    const bool enabled = argc == 1;
    (void)argv;
    provider.post = fixture_post;
    provider.post_ctx = &requests;
    ops = (meter_codex_account_worker_ops_t){.verification_uri = meter_codex_account_provider_verification_uri(),
        .monotonic_s = clock_s, .trusted_utc = utc, .begin = meter_codex_account_provider_begin,
        .poll = meter_codex_account_provider_poll, .refresh = meter_codex_account_provider_refresh,
        .inspect = meter_codex_account_provider_inspect, .load = load, .save = save, .erase = erase, .ctx = &provider};
    if (!enabled) {
        meter_codex_login_challenge_t challenge;
        assert(!ops.verification_uri && !ops.begin(ops.ctx, &challenge) && !requests);
        puts("OAuth unconfigured: disabled without HTTP");
        return 0;
    }
    assert(ops.verification_uri && !strcmp(ops.verification_uri, VERIFY));
    worker_flow();
    puts("OAuth worker integration: device login, polling, restore and same-account rotation");
    bounds_and_status();
    puts("OAuth protocol: malformed and bounded schema, status mapping, retained refresh token and record validation");
    return 0;
}
