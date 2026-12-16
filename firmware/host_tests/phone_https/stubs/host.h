#pragma once
#include <stdbool.h>
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <arpa/inet.h>
#include <sys/socket.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM -2
typedef unsigned TickType_t;
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(x) ((void)(x))
#define portEXIT_CRITICAL(x) ((void)(x))
#define pdPASS 1
#define pdMS_TO_TICKS(x) (x)
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
static bool fail_worker, fail_server;
static int server_starts;
static inline int xTaskCreateWithCaps(void (*f)(void *), const char *n, int s, void *a, int p, void *h, int caps)
{
    assert(caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (fail_worker) return 0;
    (void)f;
    (void)n;
    (void)s;
    (void)a;
    (void)p;
    (void)h;
    return pdPASS;
}
static void vTaskDelay(int n);
static inline void *xTaskGetCurrentTaskHandle(void) { return NULL; }
static inline void vTaskDeleteWithCaps(void *p) { (void)p; }
extern int64_t test_now;
static inline int64_t esp_timer_get_time(void) { return test_now * 1000000; }
static inline unsigned esp_random(void) { return 123456; }
static inline void esp_fill_random(void *p, size_t n)
{
    static unsigned v = 32;
    memset(p, ++v, n);
}
static inline void mbedtls_platform_zeroize(void *p, size_t n)
{
    volatile unsigned char *q = p;
    while (n--)
        *q++ = 0;
}
typedef void lv_display_t;
typedef int wifi_mode_t;
#define WIFI_MODE_STA 1
static inline int esp_wifi_get_mode(wifi_mode_t *m)
{
    *m = 1;
    return 0;
}
typedef int esp_netif_t;
typedef struct {
    struct {
        uint32_t addr;
    } ip;
} esp_netif_ip_info_t;
static inline esp_netif_t *esp_netif_get_handle_from_ifkey(const char *k)
{
    static int n;
    (void)k;
    return &n;
}
static inline bool esp_netif_is_netif_up(esp_netif_t *n)
{
    (void)n;
    return true;
}
static inline int esp_netif_get_ip_info(esp_netif_t *n, esp_netif_ip_info_t *i)
{
    (void)n;
    i->ip.addr = inet_addr("127.0.0.1");
    return 0;
}
#define IPSTR "%u.%u.%u.%u"
#define IP2STR(p) 127u, 0u, 0u, 1u
typedef struct {
    const char *version;
} esp_app_desc_t;
static inline const esp_app_desc_t *esp_app_get_description(void)
{
    static esp_app_desc_t d = {"host-fixture"};
    return &d;
}
typedef enum { HTTP_GET, HTTP_POST } httpd_method_t;
typedef struct {
    const char *key, *value;
} header_t;
typedef struct {
    httpd_method_t method;
    void *user_ctx;
    size_t content_len;
    const char *body, *query;
    size_t consumed;
    int fd;
    header_t in[8], out[16];
    int out_n;
    char status[32], response[131072];
    size_t response_len;
} httpd_req_t;
static inline int httpd_req_to_sockfd(httpd_req_t *r) { return r->fd; }
static inline int httpd_req_get_hdr_value_str(httpd_req_t *r, const char *k, char *b, size_t n)
{
    for (int i = 0; i < 8; i++)
        if (r->in[i].key && !strcmp(r->in[i].key, k)) {
            if (strlen(r->in[i].value) >= n)
                return -1;
            strcpy(b, r->in[i].value);
            return 0;
        }
    return -1;
}
static inline int httpd_req_recv(httpd_req_t *r, char *b, size_t n)
{
    if (n > 7)
        n = 7;
    memcpy(b, r->body + r->consumed, n);
    r->consumed += n;
    return n;
}
static inline int httpd_resp_set_hdr(httpd_req_t *r, const char *k, const char *v)
{
    extern char header_values[16][512];
    int i = r->out_n++;
    snprintf(header_values[i], 512, "%s", v);
    r->out[i] = (header_t){k, header_values[i]};
    return 0;
}
static inline int httpd_resp_set_status(httpd_req_t *r, const char *s)
{
    snprintf(r->status, sizeof(r->status), "%s", s);
    return 0;
}
static inline int httpd_resp_set_type(httpd_req_t *r, const char *t)
{
    return httpd_resp_set_hdr(r, "Content-Type", t);
}
static inline int httpd_resp_send(httpd_req_t *r, const char *s, ssize_t len)
{
    if (len < 0 || (size_t)len >= sizeof(r->response)) return -1;
    memcpy(r->response, s, len);
    r->response_len = len;
    r->response[len] = 0;
    return 0;
}
static inline int httpd_resp_sendstr(httpd_req_t *r, const char *s)
{
    return httpd_resp_send(r, s, strlen(s));
}
static inline int httpd_req_get_url_query_str(httpd_req_t *r, char *b, size_t n)
{
    if (!r->query || strlen(r->query) >= n)
        return -1;
    strcpy(b, r->query);
    return 0;
}
static inline int httpd_query_key_value(const char *q, const char *k, char *b, size_t n)
{
    size_t z = strlen(k);
    while (q && *q) {
        if (!strncmp(q, k, z) && q[z] == '=') {
            q += z + 1;
            size_t l = strcspn(q, "&");
            if (l >= n)
                return -1;
            memcpy(b, q, l);
            b[l] = 0;
            return 0;
        }
        q = strchr(q, '&');
        if (q)
            q++;
    }
    return -1;
}
typedef void *httpd_handle_t;
typedef struct {
    const char *uri;
    httpd_method_t method;
    esp_err_t (*handler)(httpd_req_t *);
    void *user_ctx;
} httpd_uri_t;
typedef struct {
    int max_req_hdr_len, max_resp_headers, max_uri_handlers, max_open_sockets;
    int server_port, ctrl_port, stack_size, task_caps;
    bool lru_purge_enable;
} httpd_config_t;
#define HTTPD_DEFAULT_CONFIG() {0}
static inline int httpd_start(httpd_handle_t *h, const httpd_config_t *c)
{
    assert(c->task_caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    assert(c->lru_purge_enable);
    if (fail_server) return ESP_FAIL;
    server_starts++;
    *h = (void *)1;
    return ESP_OK;
}
static inline int httpd_stop(httpd_handle_t h)
{
    (void)h;
    return ESP_OK;
}
static inline int httpd_register_uri_handler(httpd_handle_t h, const httpd_uri_t *u)
{
    (void)h;
    (void)u;
    return 0;
}
