#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "esp_crt_bundle.h"
#include "esp_tls.h"
#include "meter_codex_https.h"

#define UTC UINT64_C(784111777)

static const char token[] = "synthetic.quota-token_123";
static const char request[] = "GET /fixture/quota HTTP/1.1\r\nHost: localhost:18443\r\nConnection: close\r\n"
    "Accept: application/json\r\nAccept-Encoding: identity\r\nAuthorization: Bearer synthetic.quota-token_123\r\n\r\n";
static struct esp_tls {
    unsigned connects, writes, reads;
    size_t sent, received;
} handle;
static const char *wire;
static const char *expected_request = request;
static size_t wire_len, fragment = 1;
static int64_t now;
static unsigned opened, destroyed, clocks;
static enum { NORMAL, CONNECT_FAIL, CONNECT_STALL, CONNECT_LATE, WRITE_FAIL, WRITE_STALL, READ_STALL, CLOCK_LOST } mode;

int64_t esp_timer_get_time(void) { return now; }
void vTaskDelay(unsigned ticks) { now += 1000 * ticks; }
int esp_crt_bundle_attach(void *unused) { (void)unused; return 0; }
esp_tls_t *esp_tls_init(void) { ++opened; handle = (struct esp_tls){0}; return &handle; }
int esp_tls_conn_destroy(esp_tls_t *tls) { assert(tls == &handle); ++destroyed; return 0; }

int esp_tls_conn_new_async(const char *host, int size, int port, const esp_tls_cfg_t *cfg, esp_tls_t *tls)
{
    assert(tls == &handle && !strcmp(host, "localhost") && size == 9 && port == 18443);
    assert(cfg->crt_bundle_attach == esp_crt_bundle_attach && cfg->non_block && cfg->timeout_ms > 0);
    assert(!cfg->skip_common_name && !cfg->common_name);
    if (mode == CONNECT_FAIL) return -1;
    if (mode == CONNECT_LATE) {
        now += 11000000;
        return 1;
    }
    return (++tls->connects == 1 || mode == CONNECT_STALL) ? 0 : 1;
}

ssize_t esp_tls_conn_write(esp_tls_t *tls, const void *data, size_t size)
{
    assert(tls->connects >= 2);
    if (mode == WRITE_FAIL) return -1;
    if (!tls->writes++ || mode == WRITE_STALL) return ESP_TLS_ERR_SSL_WANT_WRITE;
    if (size > 3) size = 3;
    assert(tls->sent + size <= strlen(expected_request) && !memcmp(data, expected_request + tls->sent, size));
    tls->sent += size;
    return size;
}

ssize_t esp_tls_conn_read(esp_tls_t *tls, void *data, size_t size)
{
    assert(tls->sent == strlen(expected_request));
    if (!tls->reads++) return ESP_TLS_ERR_SSL_WANT_READ;
    if (mode == READ_STALL) now += 400000; /* Progress must not reset the overall deadline. */
    assert(tls->received <= wire_len);
    if (size > fragment) size = fragment;
    if (size > wire_len - tls->received) size = wire_len - tls->received;
    memcpy(data, wire + tls->received, size);
    tls->received += size;
    return size ? (ssize_t)size : mode == READ_STALL ? ESP_TLS_ERR_SSL_WANT_READ : 0;
}

static uint64_t clock_utc(void *unused)
{
    (void)unused;
    ++clocks;
    return clocks == 2 ? (mode == CLOCK_LOST ? 0 : UTC) : UTC - 10;
}

static meter_codex_https_t owner = {.token = token, .token_size = sizeof(token) - 1, .trusted_utc = clock_utc};

static void check(const char *response, int status, size_t body, uint64_t retry)
{
    clocks = 0;
    now = 0;
    unsigned before = opened;
    wire = response;
    wire_len = strlen(response);
    memset(owner.body, 'x', sizeof(owner.body));
    meter_codex_fetch_reply_t got = meter_codex_https_request(&owner);
    assert(opened == before + 1 && destroyed == opened);
    if (got.http_status != status || got.body_size != body || got.retry_after_s != retry) {
        fprintf(stderr, "mode %d response %.120s: got %d/%zu/%llu want %d/%zu/%llu\n", mode, response,
                got.http_status, got.body_size, (unsigned long long)got.retry_after_s, status, body,
                (unsigned long long)retry);
        assert(0);
    }
    if (body) {
        assert(got.body == owner.body && got.received_at_utc == UTC);
    } else {
        assert(!got.body);
        for (size_t i = 0; i < sizeof(owner.body); ++i) assert(owner.body[i] == 0);
    }
    if (mode == CONNECT_STALL || mode == WRITE_STALL || mode == READ_STALL) assert(now >= 10000000 && now <= 10201000);
    if (mode == CONNECT_LATE) assert(!handle.writes);
}

static void check_post(void)
{
    const char url[] = METER_CODEX_OAUTH_DEVICE_URL;
    meter_codex_https_clock_t clock = {.trusted_utc = clock_utc};
    char body[2] = {'x', 'x'};
    size_t size = sizeof(body);
    mode = NORMAL;
    clocks = 0;
    unsigned before = opened;
    assert(!meter_codex_https_post_form(&clock, "https://localhost/fixture/other", "x=y", 3,
        body, sizeof(body), &size));
    assert(!size && !body[0] && !body[1] && opened == before);
    assert(!meter_codex_https_post_form(&clock, url, "x=y", METER_CODEX_HTTPS_FORM_MAX + 1,
        body, sizeof(body), &size));
    assert(opened == before);

    expected_request = "POST /fixture/challenge HTTP/1.1\r\nHost: localhost:18443\r\nConnection: close\r\n"
        "Accept: application/json\r\nAccept-Encoding: identity\r\n"
        "Content-Type: application/x-www-form-urlencoded\r\nContent-Length: 3\r\n\r\nx=y";
    wire = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}";
    wire_len = strlen(wire);
    now = 0;
    assert(meter_codex_https_post_form(&clock, url, "x=y", 3, body, sizeof(body), &size) == 200);
    assert(size == 2 && !memcmp(body, "{}", size));

    now = 0;
    clocks = 0;
    mode = READ_STALL;
    fragment = 512;
    --wire_len; /* Copy the first body byte, then time out waiting for the rest. */
    assert(meter_codex_https_post_form(&clock, url, "x=y", 3, body, sizeof(body), &size) ==
        METER_CODEX_HTTPS_POST_TIMEOUT);
    assert(!size && !body[0] && !body[1] && opened == before + 2 && destroyed == opened);
}

int main(void)
{
    assert(!meter_codex_https_request(NULL).http_status);
    meter_codex_https_t invalid = owner;
    invalid.token = "a\r\nOther: bad";
    invalid.token_size = strlen(invalid.token);
    assert(!meter_codex_https_request(&invalid).http_status && !opened);
    invalid.token_size = 4097;
    assert(!meter_codex_https_request(&invalid).http_status && !opened);
    invalid = owner;
    invalid.trusted_utc = NULL;
    assert(!meter_codex_https_request(&invalid).http_status && !opened);
    clocks = 1;
    mode = CLOCK_LOST;
    assert(!meter_codex_https_request(&owner).http_status && !opened);
    mode = NORMAL;

    static const char okay[] = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}";
    check(okay, 200, 2, 0);
    assert(!memcmp(owner.body, "{}", 2));
    check("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n1\r\n{\r\n1\r\n}\r\n0\r\nRetry-After: 9\r\n\r\n", 200, 2, 0);
    assert(!memcmp(owner.body, "{}", 2));
    check("HTTP/1.1 401 Unauthorized\r\nContent-Length: 800000\r\n\r\n", 401, 0, 0);
    check("HTTP/1.1 403 Forbidden\r\nRetry-After: 999\r\n\r\n", 403, 0, 0);
    check("HTTP/1.1 302 Redirect\r\nLocation: https://example.invalid/\r\n\r\n", 302, 0, 0);
    check("HTTP/1.1 500 Server Error\r\n\r\n", 500, 0, 0);
    check("HTTP/1.1 429 Limited\r\nX-Retry-After: 77\r\nrEtRy-AfTeR: 4321 \t\r\n\r\n", 429, 0, 4321);
    check("HTTP/1.1 503 Later\r\nRetry-After: Sun, 06 Nov 1994 08:50:37 GMT\r\n\r\n", 503, 0, 60);
    check("HTTP/1.1 429 Limited\r\nRetry-After: 1\r\nRetry-After: 2\r\n\r\n", 429, 0, 0);
    check("HTTP/1.1 429 Limited\r\nRetry-After:\r\nRetry-After: 2\r\n\r\n", 429, 0, 0);
    check("HTTP/1.1 503 Later\r\nRetry-After: -1\r\n\r\n", 503, 0, 0);
    check("HTTP/1.1 429 Limited\r\nRetry-After: 2\r\n", 0, 0, 0);
    check("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{", 0, 0, 0);
    check("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n", 0, 0, 0);
    check("HTTP/1.1 200 OK\r\n\r\n{}", 0, 0, 0);
    check("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\n{}\r\n", 0, 0, 0);
    check("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nContent-Length: 2\r\n\r\n", 0, 0, 0);
    check("HTTP/1.1 200 OK\r\nTransfer-Encoding: identity\r\nContent-Length: 2\r\n\r\n{}", 0, 0, 0);
    check("HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip, chunked\r\n\r\n2\r\n{}\r\n0\r\n\r\n", 0, 0, 0);
    check("HTTP/1.1 200 OK\r\nContent-Length: 8193\r\n\r\n", 0, 0, 0);

    char big[26000];
    int head = snprintf(big, sizeof(big), "HTTP/1.1 429 Limited\r\nRetry-After: ");
    memset(big + head, '0', 200);
    strcpy(big + head + 200, "123 \t\r\n\r\n");
    check(big, 429, 0, 123);
    memset(big + head, '8', 200);
    check(big, 429, 0, UINT64_MAX);
    head = snprintf(big, sizeof(big), "HTTP/1.1 503 Later\r\nRetry-After: Sun, 06 Nov 1994 08:50:37 GMT");
    memset(big + head, ' ', 200);
    strcpy(big + head + 200, "\r\n\r\n");
    check(big, 503, 0, 60);

    fragment = 512;
    check("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}extra", 0, 0, 0);
    head = snprintf(big, sizeof(big), "HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n", METER_CODEX_BODY_MAX);
    memset(big + head, 'a', METER_CODEX_BODY_MAX);
    big[head + METER_CODEX_BODY_MAX] = '\0';
    check(big, 200, METER_CODEX_BODY_MAX, 0);
    head = snprintf(big, sizeof(big), "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n%x\r\n", METER_CODEX_BODY_MAX + 1);
    memset(big + head, 'a', METER_CODEX_BODY_MAX + 1);
    strcpy(big + head + METER_CODEX_BODY_MAX + 1, "\r\n0\r\n\r\n");
    check(big, 0, 0, 0);
    head = snprintf(big, sizeof(big), "HTTP/1.1 200 OK\r\nX-Long-Header: ");
    memset(big + head, 'a', sizeof(big) - head - 1);
    big[sizeof(big) - 1] = '\0';
    check(big, 0, 0, 0);
    assert(handle.received == 24 * 1024);

    fragment = 1;
    for (mode = CONNECT_FAIL; mode <= CLOCK_LOST; ++mode) check(okay, 0, 0, 0);
    check_post();
    puts("Codex HTTPS stub checks passed");
    return 0;
}
