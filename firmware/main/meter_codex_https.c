#include "meter_codex_https.h"
#include "meter_codex_retry_after.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "esp_crt_bundle.h"
#include "esp_timer.h"
#include "esp_tls.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "http_parser.h"
#include "sdkconfig.h"

#ifndef METER_CODEX_OAUTH_APPROVED
#define METER_CODEX_OAUTH_APPROVED 0
#endif

/* Use ESP-TLS directly: esp_http_client debug logs include full request headers. */
#if (defined(METER_CODEX_HTTPS_HOST) || METER_CODEX_OAUTH_APPROVED == 1) && \
    (!defined(CONFIG_ESP_TLS_USING_MBEDTLS) || !defined(CONFIG_MBEDTLS_CERTIFICATE_BUNDLE) || \
     !defined(CONFIG_MBEDTLS_HAVE_TIME_DATE) || defined(CONFIG_ESP_TLS_SKIP_SERVER_CERT_VERIFY) || \
     defined(CONFIG_MBEDTLS_DEBUG) || defined(CONFIG_MBEDTLS_DYNAMIC_BUFFER) || defined(CONFIG_ESP_COREDUMP_ENABLE))
#error "Codex HTTPS requires verified mbedTLS with certificate dates, static TLS buffers, no TLS debugging or core dumps"
#endif

#ifndef METER_CODEX_HTTPS_HOST
#define METER_CODEX_HTTPS_HOST ""
#define METER_CODEX_HTTPS_PATH ""
#endif
#ifndef METER_CODEX_HTTPS_PORT
#define METER_CODEX_HTTPS_PORT 443
#define ORIGIN_PORT ""
#else
#define STRINGIFY_(x) #x
#define STRINGIFY(x) STRINGIFY_(x)
#define ORIGIN_PORT ":" STRINGIFY(METER_CODEX_HTTPS_PORT)
#endif

#if METER_CODEX_OAUTH_APPROVED == 1
static const char post_device_url[] = METER_CODEX_OAUTH_DEVICE_URL;
static const char post_token_url[] = METER_CODEX_OAUTH_TOKEN_URL;
#else
static const char post_device_url[] = "";
static const char post_token_url[] = "";
#endif
#ifdef METER_CODEX_HTTPS_POST_TEST_PORT
#ifdef ESP_PLATFORM
#error "The POST test port is not for firmware"
#endif
#define POST_PORT METER_CODEX_HTTPS_POST_TEST_PORT
#else
#define POST_PORT 443
#endif

#define TOKEN_MAX 4096
#define WIRE_MAX (24 * 1024)
#define DEADLINE_US INT64_C(10000000)

static const char retry_key[] = "Retry-After";
static const char encoding_key[] = "Transfer-Encoding";
static const char chunked[] = "chunked";

typedef struct {
    char *body;
    bool post;
    size_t body_cap, body_size, field_size, retry_size, retry_trimmed, encoding_size;
    bool in_value, retry_seen, retry_duplicate, retry_binary, encoding_seen, encoding_invalid;
    bool headers_done, complete;
    enum { FIELD_OTHER, FIELD_RETRY, FIELD_ENCODING } field_kind;
    enum { DELAY_START, DELAY_DIGITS, DELAY_TRAILING, DELAY_OTHER } delay_kind;
    uint64_t decimal_delay;
    char field[sizeof(encoding_key) - 1];
    char retry_value[128];
} response_t;

static void wipe(void *buffer, size_t size)
{
    volatile unsigned char *p = buffer;
    while (size--) {
        *p++ = 0;
    }
}

static int header_field(http_parser *parser, const char *data, size_t size)
{
    response_t *r = parser->data;
    if (r->headers_done) {
        return 0; /* Trailers are not response headers. */
    }
    if (r->in_value) {
        r->field_size = 0;
        r->in_value = false;
    }
    if (r->field_size <= sizeof(r->field) && size <= sizeof(r->field) - r->field_size) {
        memcpy(r->field + r->field_size, data, size);
    }
    r->field_size += size;
    return 0;
}

static void retry_data(response_t *r, const char *data, size_t size)
{
    /* Keep a valid decimal delay even when its field cannot fit the HTTP-date buffer. */
    for (size_t i = 0; i < size; ++i) {
        const char c = data[i];
        const bool space = c == ' ' || c == '\t';
        if (r->retry_size < sizeof(r->retry_value)) {
            r->retry_value[r->retry_size] = c;
        }
        ++r->retry_size;
        if (!space) {
            r->retry_trimmed = r->retry_size;
        }
        r->retry_binary |= c == '\0';
        unsigned d = (unsigned char)c - '0';
        if (r->delay_kind == DELAY_OTHER) {
            continue;
        }
        if (d <= 9 && r->delay_kind != DELAY_TRAILING) {
            r->delay_kind = DELAY_DIGITS;
            r->decimal_delay = r->decimal_delay > (UINT64_MAX - d) / 10 ? UINT64_MAX : r->decimal_delay * 10 + d;
        } else if (space) {
            if (r->delay_kind == DELAY_DIGITS) {
                r->delay_kind = DELAY_TRAILING;
            }
        } else {
            r->delay_kind = DELAY_OTHER;
        }
    }
}

static int header_value(http_parser *parser, const char *data, size_t size)
{
    response_t *r = parser->data;
    if (r->headers_done) {
        return 0;
    }
    if (!r->in_value) {
        r->field_kind = FIELD_OTHER;
        if (!r->post && r->field_size == sizeof(retry_key) - 1 && !strncasecmp(r->field, retry_key, r->field_size)) {
            r->field_kind = FIELD_RETRY;
            r->retry_duplicate = r->retry_seen;
            r->retry_seen = true;
        } else if (r->field_size == sizeof(encoding_key) - 1 && !strncasecmp(r->field, encoding_key, r->field_size)) {
            r->field_kind = FIELD_ENCODING;
            r->encoding_invalid = r->encoding_seen;
            r->encoding_seen = true;
        }
        r->in_value = true;
    }
    if (r->field_kind == FIELD_RETRY && !r->retry_duplicate) {
        retry_data(r, data, size);
    } else if (r->field_kind == FIELD_ENCODING && !r->encoding_invalid) {
        for (size_t i = 0; i < size; ++i) {
            if (r->encoding_size < sizeof(chunked) - 1) {
                if (strncasecmp(data + i, chunked + r->encoding_size++, 1)) {
                    r->encoding_invalid = true;
                }
            } else if (data[i] != ' ' && data[i] != '\t') {
                r->encoding_invalid = true;
            }
        }
    }
    return 0;
}

static int message_complete(http_parser *parser)
{
    response_t *r = parser->data;
    r->complete = true;
    http_parser_pause(parser, 1);
    return 0;
}

static bool status_only(bool post, unsigned status)
{
    return post ? status >= 300 && status < 400 : status != 200;
}

static int headers_complete(http_parser *parser)
{
    response_t *r = parser->data;
    if (parser->http_major != 1 || parser->http_minor > 1 || parser->status_code < 200 ||
        parser->status_code > 599 || parser->upgrade) {
        return -1;
    }
    r->headers_done = true;
    if (status_only(r->post, parser->status_code)) {
        return message_complete(parser);
    }
    if (r->post && parser->status_code == 204) {
        return (r->encoding_seen || (parser->flags & F_CONTENTLENGTH)) ? -1 : 1;
    }
    if (r->encoding_seen && (r->encoding_invalid || r->encoding_size != sizeof(chunked) - 1 ||
        !(parser->flags & F_CHUNKED))) {
        return -1;
    }
    if (!r->encoding_seen && (!(parser->flags & F_CONTENTLENGTH) ||
        (!r->post && !parser->content_length) || parser->content_length > r->body_cap)) {
        return -1; /* A close-delimited EOF cannot prove a complete body. */
    }
    return 0;
}

static int body_data(http_parser *parser, const char *data, size_t size)
{
    response_t *r = parser->data;
    if (size > r->body_cap - r->body_size) {
        return -1;
    }
    memcpy(r->body + r->body_size, data, size);
    r->body_size += size;
    return 0;
}

static bool tls_wait(ssize_t n)
{
    if (n != ESP_TLS_ERR_SSL_WANT_READ && n != ESP_TLS_ERR_SSL_WANT_WRITE) {
        return false;
    }
    vTaskDelay(1);
    return true;
}

static bool tls_write(esp_tls_t *tls, const char *data, size_t size, int64_t deadline)
{
    while (size && esp_timer_get_time() < deadline) {
        ssize_t n = esp_tls_conn_write(tls, data, size);
        if (n > 0) {
            data += n;
            size -= n;
        } else if (!tls_wait(n)) {
            return false;
        }
    }
    return !size;
}

static meter_codex_fetch_reply_t receive(esp_tls_t *tls, char *body, size_t body_cap, bool post,
    uint64_t (*trusted_utc)(void *), void *clock_ctx, int64_t deadline)
{
    const http_parser_settings settings = {
        .on_header_field = header_field, .on_header_value = header_value,
        .on_headers_complete = headers_complete, .on_body = body_data,
        .on_message_complete = message_complete,
    };
    meter_codex_fetch_reply_t reply = {0};
    response_t r = {.body = body, .body_cap = body_cap, .post = post};
    http_parser parser = {.data = &r};
    http_parser_init(&parser, HTTP_RESPONSE);
    char buf[512];
    size_t left = WIRE_MAX;
    while (left && esp_timer_get_time() < deadline) {
        ssize_t n = esp_tls_conn_read(tls, buf, left < sizeof(buf) ? left : sizeof(buf));
        if (n <= 0) {
            if (tls_wait(n)) {
                continue;
            }
            break;
        }
        left -= n;
        size_t consumed = http_parser_execute(&parser, &settings, buf, n);
        if (r.complete && HTTP_PARSER_ERRNO(&parser) == HPE_PAUSED && esp_timer_get_time() < deadline) {
            const uint64_t utc = trusted_utc(clock_ctx);
            const bool framed = !status_only(post, parser.status_code);
            if ((post && !utc) || (framed && (!utc || (!post && !r.body_size) || consumed != (size_t)n))) {
                break;
            }
            reply.http_status = parser.status_code;
            reply.received_at_utc = utc;
            if (r.body_size) {
                reply.body = body;
                reply.body_size = r.body_size;
            }
            if (!post && (reply.http_status == 429 || reply.http_status == 503) &&
                r.retry_seen && !r.retry_duplicate && !r.retry_binary) {
                if (r.retry_trimmed < sizeof(r.retry_value)) {
                    r.retry_value[r.retry_trimmed] = '\0';
                    reply.retry_after_s = meter_codex_retry_after(r.retry_value, reply.received_at_utc);
                } else if (r.delay_kind == DELAY_DIGITS || r.delay_kind == DELAY_TRAILING) {
                    reply.retry_after_s = r.decimal_delay;
                }
            }
            break;
        }
        if (HTTP_PARSER_ERRNO(&parser) != HPE_OK) {
            break;
        }
    }
    wipe(buf, sizeof(buf));
    wipe(&r, sizeof(r));
    return reply;
}

static bool tls_connect(esp_tls_t *tls, const char *host, int port, int64_t deadline)
{
    esp_tls_cfg_t cfg = {.crt_bundle_attach = esp_crt_bundle_attach, .non_block = true};
    int64_t remaining;
    /* shortcut: ESP-TLS resolves DNS synchronously under lwIP's own timeout; revisit for cancellable DNS. */
    while ((remaining = deadline - esp_timer_get_time()) > 0) {
        cfg.timeout_ms = remaining >= 1000000 ? 1000 : (remaining + 999) / 1000;
        const int connected = esp_tls_conn_new_async(host, strlen(host), port, &cfg, tls);
        if (connected != 0) {
            return connected == 1;
        }
        vTaskDelay(1);
    }
    return false;
}

meter_codex_fetch_reply_t meter_codex_https_request(void *ctx)
{
    meter_codex_fetch_reply_t reply = {0};
    meter_codex_https_t *owner = ctx;
    if (!owner) {
        return reply;
    }
    wipe(owner->body, sizeof(owner->body));
    if (!METER_CODEX_HTTPS_HOST[0] || METER_CODEX_HTTPS_PATH[0] != '/' ||
        !owner->token || !owner->token_size || owner->token_size > TOKEN_MAX || !owner->trusted_utc) {
        return reply;
    }
    for (size_t i = 0; i < owner->token_size; ++i) {
        const unsigned char c = owner->token[i];
        if (c <= ' ' || c >= 127) {
            return reply;
        }
    }
    if (!owner->trusted_utc(owner->clock_ctx)) {
        return reply;
    }

    esp_tls_t *tls = esp_tls_init();
    if (!tls) {
        return reply;
    }
    const int64_t deadline = esp_timer_get_time() + DEADLINE_US;
    static const char prefix[] = "GET " METER_CODEX_HTTPS_PATH " HTTP/1.1\r\n"
        "Host: " METER_CODEX_HTTPS_HOST ORIGIN_PORT "\r\nConnection: close\r\nAccept: application/json\r\n"
        "Accept-Encoding: identity\r\nAuthorization: Bearer ";
    if (tls_connect(tls, METER_CODEX_HTTPS_HOST, METER_CODEX_HTTPS_PORT, deadline) &&
        tls_write(tls, prefix, sizeof(prefix) - 1, deadline) &&
        tls_write(tls, owner->token, owner->token_size, deadline) && tls_write(tls, "\r\n\r\n", 4, deadline)) {
        reply = receive(tls, owner->body, sizeof(owner->body), false, owner->trusted_utc, owner->clock_ctx, deadline);
    }
    esp_tls_conn_destroy(tls);
    if (!reply.body) {
        wipe(owner->body, sizeof(owner->body));
    }
    return reply;
}

int meter_codex_https_post_form(void *ctx, const char *url, const char *form, size_t form_size,
    char *body, size_t body_cap, size_t *body_size)
{
    const meter_codex_https_clock_t *clock = ctx;
    if (body_size) {
        *body_size = 0;
    }
    if (!body || !body_cap || body_cap > METER_CODEX_BODY_MAX) {
        return 0;
    }
    wipe(body, body_cap);
    const char *approved = !url || !url[0] ? NULL :
        !strcmp(url, post_device_url) ? post_device_url :
        !strcmp(url, post_token_url) ? post_token_url : NULL;
    if (!body_size || !approved || strncmp(approved, "https://", sizeof("https://") - 1) ||
        !form || !form_size || form_size > METER_CODEX_HTTPS_FORM_MAX ||
        !clock || !clock->trusted_utc || !clock->trusted_utc(clock->ctx)) {
        return 0;
    }

    const char *authority = approved + sizeof("https://") - 1;
    const size_t host_len = strspn(authority, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-");
    const char *path = authority + host_len;
    char host[254];
    if (!host_len || host_len >= sizeof(host) || path[0] != '/' || path[1] == '/' ||
        path[strspn(path, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._~/")]) {
        return 0;
    }
    memcpy(host, authority, host_len);
    host[host_len] = '\0';

    char header[512];
    const int len = snprintf(header, sizeof(header), "POST %s HTTP/1.1\r\n"
#ifdef METER_CODEX_HTTPS_POST_TEST_PORT
        "Host: %s:%d\r\n"
#else
        "Host: %s\r\n"
#endif
        "Connection: close\r\nAccept: application/json\r\nAccept-Encoding: identity\r\n"
        "Content-Type: application/x-www-form-urlencoded\r\nContent-Length: %zu\r\n\r\n", path, host,
#ifdef METER_CODEX_HTTPS_POST_TEST_PORT
        POST_PORT,
#endif
        form_size);
    if (len <= 0 || (size_t)len >= sizeof(header)) {
        return 0;
    }
    esp_tls_t *tls = esp_tls_init();
    if (!tls) {
        return 0;
    }
    const int64_t deadline = esp_timer_get_time() + DEADLINE_US;
    meter_codex_fetch_reply_t got = {0};
    if (tls_connect(tls, host, POST_PORT, deadline) && tls_write(tls, header, len, deadline) &&
        tls_write(tls, form, form_size, deadline)) {
        got = receive(tls, body, body_cap, true, clock->trusted_utc, clock->ctx, deadline);
    }
    const bool timed_out = esp_timer_get_time() >= deadline;
    esp_tls_conn_destroy(tls);
    if (!got.body || timed_out) {
        wipe(body, body_cap);
    } else {
        *body_size = got.body_size;
    }
    return timed_out ? METER_CODEX_HTTPS_POST_TIMEOUT : got.http_status;
}
