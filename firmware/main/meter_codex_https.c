#include "meter_codex_https.h"
#include "meter_codex_retry_after.h"

#include <string.h>
#include <strings.h>

#include "esp_crt_bundle.h"
#include "esp_timer.h"
#include "esp_tls.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "http_parser.h"
#include "sdkconfig.h"

/* Use ESP-TLS directly: esp_http_client debug logs include full request headers. */
#if defined(METER_CODEX_HTTPS_HOST) && \
    (!defined(CONFIG_ESP_TLS_USING_MBEDTLS) || !defined(CONFIG_MBEDTLS_CERTIFICATE_BUNDLE) || \
     !defined(CONFIG_MBEDTLS_HAVE_TIME_DATE) || defined(CONFIG_ESP_TLS_SKIP_SERVER_CERT_VERIFY) || \
     defined(CONFIG_MBEDTLS_DEBUG) || defined(CONFIG_ESP_COREDUMP_ENABLE))
#error "Codex HTTPS requires verified mbedTLS with certificate dates and no TLS debug logging or core dumps"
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

#define TOKEN_MAX 4096
#define WIRE_MAX (24 * 1024)
#define DEADLINE_US INT64_C(10000000)

static const char retry_key[] = "Retry-After";
static const char encoding_key[] = "Transfer-Encoding";
static const char chunked[] = "chunked";

typedef struct {
    meter_codex_https_t *owner;
    size_t body_size, field_size, retry_size, retry_trimmed, encoding_size;
    bool in_value, retry_seen, retry_duplicate, retry_binary, encoding_seen, encoding_invalid;
    bool headers_done, complete;
    enum { FIELD_OTHER, FIELD_RETRY, FIELD_ENCODING } field_kind;
    enum { DELAY_START, DELAY_DIGITS, DELAY_TRAILING, DELAY_OTHER } delay_kind;
    uint64_t decimal_delay;
    char field[sizeof(encoding_key) - 1];
    char retry_value[128];
} response_t;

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
        if (r->field_size == sizeof(retry_key) - 1 && !strncasecmp(r->field, retry_key, r->field_size)) {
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

static int headers_complete(http_parser *parser)
{
    response_t *r = parser->data;
    if (parser->http_major != 1 || parser->http_minor > 1 || parser->status_code < 200 ||
        parser->status_code > 599 || parser->upgrade) {
        return -1;
    }
    r->headers_done = true;
    if (parser->status_code != 200) {
        return message_complete(parser); /* Status and header metadata suffice on errors. */
    }
    if (r->encoding_seen && (r->encoding_invalid || r->encoding_size != sizeof(chunked) - 1 ||
        !(parser->flags & F_CHUNKED))) {
        return -1;
    }
    if (!r->encoding_seen && (!(parser->flags & F_CONTENTLENGTH) ||
        !parser->content_length || parser->content_length > METER_CODEX_BODY_MAX)) {
        return -1; /* A close-delimited EOF cannot prove a complete quota body. */
    }
    return 0;
}

static int body_data(http_parser *parser, const char *data, size_t size)
{
    response_t *r = parser->data;
    if (size > sizeof(r->owner->body) - r->body_size) {
        return -1;
    }
    memcpy(r->owner->body + r->body_size, data, size);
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

static meter_codex_fetch_reply_t receive(esp_tls_t *tls, meter_codex_https_t *owner, int64_t deadline)
{
    const http_parser_settings settings = {
        .on_header_field = header_field, .on_header_value = header_value,
        .on_headers_complete = headers_complete, .on_body = body_data,
        .on_message_complete = message_complete,
    };
    response_t r = {.owner = owner};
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
            meter_codex_fetch_reply_t reply = {
                .http_status = parser.status_code, .received_at_utc = owner->trusted_utc(owner->clock_ctx),
            };
            if (reply.http_status == 200) {
                if (!reply.received_at_utc || !r.body_size || consumed != (size_t)n) {
                    break;
                }
                reply.body = owner->body;
                reply.body_size = r.body_size;
            } else if ((reply.http_status == 429 || reply.http_status == 503) &&
                       r.retry_seen && !r.retry_duplicate && !r.retry_binary) {
                if (r.retry_trimmed < sizeof(r.retry_value)) {
                    r.retry_value[r.retry_trimmed] = '\0';
                    reply.retry_after_s = meter_codex_retry_after(r.retry_value, reply.received_at_utc);
                } else if (r.delay_kind == DELAY_DIGITS || r.delay_kind == DELAY_TRAILING) {
                    reply.retry_after_s = r.decimal_delay;
                }
            }
            return reply;
        }
        if (HTTP_PARSER_ERRNO(&parser) != HPE_OK) {
            break;
        }
    }
    return (meter_codex_fetch_reply_t){0};
}

meter_codex_fetch_reply_t meter_codex_https_request(void *ctx)
{
    meter_codex_fetch_reply_t reply = {0};
    meter_codex_https_t *owner = ctx;
    if (!owner) {
        return reply;
    }
    memset(owner->body, 0, sizeof(owner->body));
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
    esp_tls_cfg_t cfg = {.crt_bundle_attach = esp_crt_bundle_attach, .non_block = true};
    const int64_t deadline = esp_timer_get_time() + DEADLINE_US;
    static const char prefix[] = "GET " METER_CODEX_HTTPS_PATH " HTTP/1.1\r\n"
        "Host: " METER_CODEX_HTTPS_HOST ORIGIN_PORT "\r\nConnection: close\r\nAccept: application/json\r\n"
        "Accept-Encoding: identity\r\nAuthorization: Bearer ";
    int64_t remaining;
    /* shortcut: ESP-TLS resolves DNS synchronously under lwIP's own timeout; revisit for cancellable DNS. */
    while ((remaining = deadline - esp_timer_get_time()) > 0) {
        cfg.timeout_ms = remaining >= 1000000 ? 1000 : (remaining + 999) / 1000;
        const int connected = esp_tls_conn_new_async(METER_CODEX_HTTPS_HOST, sizeof(METER_CODEX_HTTPS_HOST) - 1,
                                                      METER_CODEX_HTTPS_PORT, &cfg, tls);
        if (connected == 0) {
            vTaskDelay(1);
            continue;
        }
        if (connected == 1 && tls_write(tls, prefix, sizeof(prefix) - 1, deadline) &&
            tls_write(tls, owner->token, owner->token_size, deadline) && tls_write(tls, "\r\n\r\n", 4, deadline)) {
            reply = receive(tls, owner, deadline);
        }
        break;
    }
    esp_tls_conn_destroy(tls);
    if (!reply.body) {
        memset(owner->body, 0, sizeof(owner->body));
    }
    return reply;
}
