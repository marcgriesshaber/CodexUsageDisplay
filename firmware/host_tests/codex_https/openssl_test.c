#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <assert.h>
#include <openssl/ssl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "esp_crt_bundle.h"
#include "esp_tls.h"
#include "meter_codex_https.h"

static const char *ca_file;
struct esp_tls { SSL_CTX *ctx; SSL *ssl; int fd; };

int64_t esp_timer_get_time(void)
{
    struct timespec now;
    assert(clock_gettime(CLOCK_MONOTONIC, &now) == 0);
    return (int64_t)now.tv_sec * 1000000 + now.tv_nsec / 1000;
}
void vTaskDelay(unsigned ticks) { const struct timespec delay = {0, 1000000L * ticks}; nanosleep(&delay, NULL); }

int esp_crt_bundle_attach(void *conf)
{
    SSL_CTX_set_verify(conf, SSL_VERIFY_PEER, NULL);
    return ca_file && SSL_CTX_load_verify_locations(conf, ca_file, NULL) != 1 ? -1 : 0;
}

esp_tls_t *esp_tls_init(void)
{
    esp_tls_t *tls = calloc(1, sizeof(*tls));
    assert(tls);
    tls->fd = -1;
    return tls;
}

int esp_tls_conn_new_async(const char *hostname, int size, int port, const esp_tls_cfg_t *cfg, esp_tls_t *tls)
{
    assert(cfg->crt_bundle_attach == esp_crt_bundle_attach && !cfg->skip_common_name && !cfg->common_name);
    assert((size_t)size == strlen(hostname) && port == 18443);
    tls->ctx = SSL_CTX_new(TLS_client_method());
    assert(tls->ctx && !cfg->crt_bundle_attach(tls->ctx));
    tls->ssl = SSL_new(tls->ctx);
    assert(tls->ssl && SSL_set1_host(tls->ssl, hostname) == 1 && SSL_set_tlsext_host_name(tls->ssl, hostname) == 1);
    tls->fd = socket(AF_INET, SOCK_STREAM, 0);
    assert(tls->fd >= 0);
    const struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons(port),
                                     .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    if (connect(tls->fd, (const struct sockaddr *)&addr, sizeof(addr)) || SSL_set_fd(tls->ssl, tls->fd) != 1) {
        return -1;
    }
    return SSL_connect(tls->ssl) == 1 && SSL_get_verify_result(tls->ssl) == X509_V_OK ? 1 : -1;
}

ssize_t esp_tls_conn_write(esp_tls_t *tls, const void *data, size_t size) { return SSL_write(tls->ssl, data, size); }
ssize_t esp_tls_conn_read(esp_tls_t *tls, void *data, size_t size) { return SSL_read(tls->ssl, data, size); }
int esp_tls_conn_destroy(esp_tls_t *tls)
{
    SSL_free(tls->ssl);
    SSL_CTX_free(tls->ctx);
    if (tls->fd >= 0) close(tls->fd);
    free(tls);
    return 0;
}

static uint64_t utc(void *unused) { (void)unused; return 784111777; }

int main(int argc, char **argv)
{
    assert(argc == 4 || argc == 5);
    signal(SIGPIPE, SIG_IGN);
    ca_file = strcmp(argv[1], "-") ? argv[1] : NULL;
    if (argc == 5) {
        static char body[METER_CODEX_BODY_MAX];
        static const char form[] = "fixture_id=demo&opaque=a%2Bb";
        meter_codex_https_clock_t clock = {.trusted_utc = utc};
        const bool token = strcmp(argv[4], "challenge") != 0;
#ifndef METER_CODEX_OAUTH_DEVICE_URL
#define METER_CODEX_OAUTH_DEVICE_URL "https://localhost/fixture/challenge"
#define METER_CODEX_OAUTH_TOKEN_URL "https://localhost/fixture/exchange"
#endif
        const char *url = token ? METER_CODEX_OAUTH_TOKEN_URL : METER_CODEX_OAUTH_DEVICE_URL;
        size_t body_size = sizeof(body);
        memset(body, 'x', sizeof(body));
        assert(meter_codex_https_post_form(&clock, url, form, sizeof(form) - 1,
            body, sizeof(body), &body_size) == atoi(argv[2]));
        const size_t expected_size = atoi(argv[3]);
        assert(body_size == expected_size);
        if (expected_size == 2) assert(!memcmp(body, "{}", 2));
        if (expected_size == 16) assert(!memcmp(body, "{\"error\":\"demo\"}", 16));
        for (size_t i = expected_size; i < sizeof(body); ++i) assert(body[i] == 0);
        return 0;
    }
    static const char fake_token[] = "synthetic.quota-token_123";
    static meter_codex_https_t owner = {.token = fake_token, .token_size = sizeof(fake_token) - 1, .trusted_utc = utc};
    const meter_codex_fetch_reply_t got = meter_codex_https_request(&owner);
    assert(got.http_status == atoi(argv[2]) && got.retry_after_s == (uint64_t)atoi(argv[3]));
    if (got.http_status == 200) {
        assert(got.body == owner.body && got.body_size == 2 && !memcmp(got.body, "{}", 2));
    } else {
        assert(!got.body && !got.body_size);
    }
    return 0;
}
