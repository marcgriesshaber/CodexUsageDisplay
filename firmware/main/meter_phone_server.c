/* On-demand HTTPS endpoint for one physically authorized phone. No cloud or host identity. */
#include "meter_phone_server.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_err.h"
#include "bsp/esp-bsp.h"
#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_https_server.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "mbedtls/platform_util.h"
#include "meter_config.h"
#include "meter_phone_access.h"
#include "meter_phone_tls.h"
#include "meter_ui.h"

#define COOKIE "__Host-meterphone="
#define ASSET(name) extern const char name[] asm("_binary_" #name "_start")
ASSET(phone_html);
ASSET(phone_js);
ASSET(settings_html);
ASSET(settings_js);
ASSET(styles_css);
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static meter_phone_access_t access_state;
static bool worker, wanted;
static char address[16], comparison[7];
static const char *notice = "Open phone settings to start.";
static int64_t seconds(void) { return esp_timer_get_time() / 1000000; }
static void expire_locked(int64_t now)
{
    if (access_state.phase != PHONE_CLOSED && now >= access_state.deadline) {
        meter_phone_close(&access_state);
        wanted = false;
        notice = "Access expired. Open again for a new code.";
    }
}
static void hex(char dst[65], const uint8_t src[32])
{
    static const char digits[] = "0123456789abcdef";
    for (int i = 0; i < 32; i++) {
        dst[i * 2] = digits[src[i] >> 4];
        dst[i * 2 + 1] = digits[src[i] & 15];
    }
    dst[64] = 0;
}
static bool decode(const char *text, uint8_t out[32])
{
    if (strlen(text) != 64)
        return false;
    for (unsigned i = 0; i < 64; i++) {
        unsigned char c = text[i];
        int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (v < 0)
            return false;
        if (i % 2)
            out[i / 2] |= (uint8_t)v;
        else
            out[i / 2] = (uint8_t)(v << 4);
    }
    return true;
}
static bool station(char ip[16])
{
    wifi_mode_t mode;
    esp_netif_ip_info_t info;
    esp_netif_t *net = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (!net || esp_wifi_get_mode(&mode) != ESP_OK || mode != WIFI_MODE_STA || !esp_netif_is_netif_up(net) ||
        esp_netif_get_ip_info(net, &info) != ESP_OK || !info.ip.addr)
        return false;
    snprintf(ip, 16, IPSTR, IP2STR(&info.ip));
    return true;
}
static bool on_station_socket(httpd_req_t *r, const char *ip)
{
    struct sockaddr_storage local = {0};
    socklen_t len = sizeof(local);
    if (getsockname(httpd_req_to_sockfd(r), (struct sockaddr *)&local, &len) != 0)
        return false;
    uint32_t expected = inet_addr(ip);
    if (local.ss_family == AF_INET)
        return ((struct sockaddr_in *)&local)->sin_addr.s_addr == expected;
#if defined(AF_INET6) && (!defined(ESP_PLATFORM) || CONFIG_LWIP_IPV6)
    if (local.ss_family == AF_INET6) {
        const struct in6_addr *v6 = &((struct sockaddr_in6 *)&local)->sin6_addr;
        return IN6_IS_ADDR_V4MAPPED(v6) && !memcmp(v6->s6_addr + 12, &expected, sizeof(expected));
    }
#endif
    return false;
}
static bool permitted(httpd_req_t *r)
{
    char h[32], ip[16], origin[48], expected[48];
    if (!station(ip) || strcmp(ip, address) || !on_station_socket(r, ip) ||
        httpd_req_get_hdr_value_str(r, "Host", h, sizeof(h)) != ESP_OK || strcmp(h, ip))
        return false;
    if (r->method != HTTP_POST)
        return true;
    snprintf(expected, sizeof(expected), "https://%s", ip);
    return httpd_req_get_hdr_value_str(r, "Origin", origin, sizeof(origin)) == ESP_OK &&
           !strcmp(origin, expected) &&
           httpd_req_get_hdr_value_str(r, "X-Meter-Dashboard", h, sizeof(h)) == ESP_OK && !strcmp(h, "1");
}
static bool cookie(httpd_req_t *r, uint8_t out[32])
{
    char buf[512];
    if (httpd_req_get_hdr_value_str(r, "Cookie", buf, sizeof(buf)) != ESP_OK)
        return false;
    bool found = false;
    char *save = NULL;
    for (char *p = strtok_r(buf, ";", &save); p; p = strtok_r(NULL, ";", &save)) {
        while (*p == ' ')
            ++p;
        if (!strncmp(p, COOKIE, sizeof(COOKIE) - 1)) {
            if (found || !decode(p + sizeof(COOKIE) - 1, out))
                return false;
            found = true;
        }
    }
    return found;
}
static esp_err_t deny(httpd_req_t *r)
{
    httpd_resp_set_status(r, "403 Forbidden");
    return httpd_resp_sendstr(r, "Access unavailable. Scan a new code on the display.");
}
static bool authorized(const uint8_t session[32], bool *pending)
{
    int64_t now = seconds();
    portENTER_CRITICAL(&lock);
    expire_locked(now);
    *pending = access_state.phase == PHONE_PENDING && !memcmp(session, access_state.secret, 32);
    bool ok = meter_phone_allowed(&access_state, now, session);
    portEXIT_CRITICAL(&lock);
    return ok;
}
static esp_err_t claim(httpd_req_t *r)
{
    char body[65] = {0};
    uint8_t grant[32], session[32];
    size_t used = 0;
    if (r->content_len != 64)
        return deny(r);
    while (used < 64) {
        int n = httpd_req_recv(r, body + used, 64 - used);
        if (n <= 0)
            return ESP_FAIL;
        used += n;
    }
    if (!decode(body, grant))
        return deny(r);
    char code[7];
    snprintf(code, sizeof(code), "%06u", (unsigned)(esp_random() % 1000000));
    esp_fill_random(session, 32);
    int64_t now = seconds();
    portENTER_CRITICAL(&lock);
    bool ok = meter_phone_claim(&access_state, now, grant, session);
    if (ok)
        memcpy(comparison, code, sizeof(code));
    portEXIT_CRITICAL(&lock);
    if (!ok)
        return deny(r);
    char session_hex[65], header[160], json[32];
    hex(session_hex, session);
    snprintf(header, sizeof(header), COOKIE "%s; Secure; HttpOnly; SameSite=Strict; Path=/", session_hex);
    httpd_resp_set_hdr(r, "Set-Cookie", header);
    httpd_resp_set_type(r, "application/json");
    snprintf(json, sizeof(json), "{\"code\":\"%s\"}", code);
    return httpd_resp_sendstr(r, json);
}
static esp_err_t settings(httpd_req_t *r, const uint8_t session[32])
{
    bool pending;
    if (!bsp_display_lock(150)) {
        httpd_resp_set_status(r, "503 Service Unavailable");
        return httpd_resp_sendstr(r, "Display busy. Try again.");
    }
    if (!authorized(session, &pending)) {
        bsp_display_unlock();
        return deny(r);
    }
    bool ok = true;
    char report[200];
    int n = -1;
    if (r->method == HTTP_POST) {
        char query[96], id[12], action[32];
        ok = httpd_req_get_url_query_str(r, query, sizeof(query)) == ESP_OK &&
             httpd_query_key_value(query, "id", id, sizeof(id)) == ESP_OK && !strcmp(id, "local") &&
             httpd_query_key_value(query, "action", action, sizeof(action)) == ESP_OK &&
             meter_ui_remote_action(action);
    } else
        n = meter_ui_remote_state(report, sizeof(report), "-", true);
    bsp_display_unlock();
    if (!ok) {
        httpd_resp_set_status(r, "409 Conflict");
        return httpd_resp_sendstr(r, "The display could not apply this setting.");
    }
    httpd_resp_set_type(r, "application/json");
    if (r->method == HTTP_POST)
        return httpd_resp_sendstr(r, "{}");
    int b, night, dim, flags, index, count, pos = 0;
    if (n <= 0 || (size_t)n >= sizeof(report) ||
        sscanf(report, "%d:%d:%d:%d:%d:%d:-:1:%n", &b, &night, &dim, &flags, &index, &count, &pos) != 6 ||
        !pos)
        return ESP_FAIL;
    cJSON *root = cJSON_CreateObject(), *devices = cJSON_AddArrayToObject(root, "devices"),
          *d = cJSON_CreateObject();
    if (!root || !devices || !d) {
        cJSON_Delete(root);
        cJSON_Delete(d);
        return ESP_ERR_NO_MEM;
    }
    cJSON_AddItemToArray(devices, d);
    cJSON_AddStringToObject(d, "id", "local");
    cJSON_AddStringToObject(d, "address", address);
    cJSON_AddBoolToObject(d, "online", true);
    cJSON_AddNumberToObject(d, "brightness", b);
    cJSON_AddBoolToObject(d, "night", night);
    cJSON_AddBoolToObject(d, "autoDim", dim);
    cJSON_AddNumberToObject(d, "flags", flags);
    cJSON_AddNumberToObject(d, "index", index);
    cJSON_AddNumberToObject(d, "count", count);
    cJSON_AddStringToObject(d, "ota", report + pos);
    cJSON_AddStringToObject(d, "release", esp_app_get_description()->version);
    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!json)
        return ESP_ERR_NO_MEM;
    esp_err_t ret = httpd_resp_sendstr(r, json);
    cJSON_free(json);
    return ret;
}
struct route {
    const char *uri;
    httpd_method_t method;
    const char *type, *asset;
    bool protected;
};
static const struct route routes[] = {{"/phone", HTTP_GET, "text/html", phone_html, false},
                                      {"/phone.js", HTTP_GET, "text/javascript", phone_js, false},
                                      {"/styles.css", HTTP_GET, "text/css", styles_css, false},
                                      {"/phone/settings", HTTP_GET, "text/html", settings_html, true},
                                      {"/settings.js", HTTP_GET, "text/javascript", settings_js, true},
                                      {"/phone/claim", HTTP_POST},
                                      {"/phone/status", HTTP_GET},
                                      {"/phone/end", HTTP_POST},
                                      {"/api/display-settings", HTTP_GET},
                                      {"/api/display-settings", HTTP_POST}};
static esp_err_t handle(httpd_req_t *r)
{
    const struct route *t = r->user_ctx;
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    httpd_resp_set_hdr(r, "Referrer-Policy", "no-referrer");
    httpd_resp_set_hdr(r, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(
        r, "Content-Security-Policy",
        "default-src 'self'; object-src 'none'; base-uri 'none'; frame-ancestors 'none'; form-action 'none'");
    if (!permitted(r))
        return deny(r);
    uint8_t session[32] = {0};
    bool pending = false, ok = cookie(r, session) && authorized(session, &pending);
    if (t->asset) {
        if (t->protected && !ok)
            return deny(r);
        httpd_resp_set_type(r, t->type);
        return httpd_resp_sendstr(r, t->asset);
    }
    if (!strcmp(t->uri, "/phone/claim"))
        return claim(r);
    if (!ok && !pending)
        return deny(r);
    httpd_resp_set_type(r, "application/json");
    if (!strcmp(t->uri, "/phone/status"))
        return httpd_resp_sendstr(r, ok ? "{\"active\":true}" : "{\"active\":false}");
    if (!strcmp(t->uri, "/phone/end")) {
        meter_phone_cancel();
        httpd_resp_set_hdr(r, "Set-Cookie", COOKIE "; Max-Age=0; Secure; HttpOnly; SameSite=Strict; Path=/");
        return httpd_resp_sendstr(r, "{}");
    }
    return ok ? settings(r, session) : deny(r);
}
static void serve(void *arg)
{
    (void)arg;
    char ip[16];
    meter_config_t cfg = {0};
    httpd_handle_t server = NULL;
    const char *error = "Pair the display and connect to home Wi-Fi first.";
    bool ready = station(ip) && meter_config_load(&cfg) == ESP_OK && meter_config_is_complete(&cfg);
    mbedtls_platform_zeroize(&cfg, sizeof(cfg));
    char *pem = NULL, *key = NULL;
    if (!ready)
        goto done;
    error = "Could not prepare HTTPS. Check device time and try again.";
    pem = calloc(1, 4096);
    key = calloc(1, 1024);
    if (!pem || !key || !meter_phone_tls_load(ip, pem, 4096, key, 1024))
        goto done;
    httpd_ssl_config_t ssl = HTTPD_SSL_CONFIG_DEFAULT();
    ssl.httpd.max_req_hdr_len = 2048;
    ssl.httpd.max_resp_headers = 10;
    ssl.httpd.max_uri_handlers = sizeof(routes) / sizeof(routes[0]);
    ssl.httpd.max_open_sockets = 3;
    ssl.tls_handshake_timeout_ms = 5000;
    ssl.servercert = (void *)pem;
    ssl.servercert_len = strlen(pem) + 1;
    ssl.prvtkey_pem = (void *)key;
    ssl.prvtkey_len = strlen(key) + 1;
    memcpy(address, ip, sizeof(address));
    if (httpd_ssl_start(&server, &ssl) != ESP_OK)
        goto done;
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) {
        httpd_uri_t u = {.uri = routes[i].uri,
                         .method = routes[i].method,
                         .handler = handle,
                         .user_ctx = (void *)&routes[i]};
        if (httpd_register_uri_handler(server, &u) != ESP_OK)
            goto done;
    }
    uint8_t grant[32];
    esp_fill_random(grant, 32);
    int64_t now = seconds();
    portENTER_CRITICAL(&lock);
    if (wanted)
        meter_phone_open(&access_state, now, grant);
    portEXIT_CRITICAL(&lock);
    mbedtls_platform_zeroize(grant, sizeof(grant));
    error = NULL;
    for (;;) {
        char current[16];
        bool same = station(current) && !strcmp(current, ip);
        now = seconds();
        portENTER_CRITICAL(&lock);
        expire_locked(now);
        bool keep = wanted && same && access_state.phase != PHONE_CLOSED;
        if (!keep)
            meter_phone_close(&access_state);
        portEXIT_CRITICAL(&lock);
        if (!keep)
            break;
        vTaskDelay(pdMS_TO_TICKS(250));
    }
done:
    if (server)
        httpd_ssl_stop(server);
    if (key) {
        mbedtls_platform_zeroize(key, 1024);
        free(key);
    }
    free(pem);
    portENTER_CRITICAL(&lock);
    if (error && wanted)
        notice = error;
    meter_phone_close(&access_state);
    worker = wanted = false;
    portEXIT_CRITICAL(&lock);
    vTaskDelete(NULL);
}
void meter_phone_begin(void)
{
    portENTER_CRITICAL(&lock);
    bool start = !worker;
    if (start) {
        worker = wanted = true;
        notice = "Preparing secure connection...";
    }
    portEXIT_CRITICAL(&lock);
    if (start && xTaskCreate(serve, "phone-settings", 16384, NULL, 4, NULL) != pdPASS) {
        portENTER_CRITICAL(&lock);
        worker = wanted = false;
        notice = "Not enough memory. Close and retry.";
        portEXIT_CRITICAL(&lock);
    }
}
void meter_phone_cancel(void)
{
    portENTER_CRITICAL(&lock);
    wanted = false;
    meter_phone_close(&access_state);
    notice = "Phone access ended.";
    portEXIT_CRITICAL(&lock);
}
bool meter_phone_approve(const char *code)
{
    int64_t now = seconds();
    portENTER_CRITICAL(&lock);
    bool ok =
        code && !strcmp(code, comparison) && meter_phone_confirm(&access_state, now, access_state.secret);
    portEXIT_CRITICAL(&lock);
    return ok;
}
void meter_phone_status(char url[160], char code[7], char message[96])
{
    meter_phone_access_t state;
    char ip[16] = {0};
    int64_t now = seconds();
    portENTER_CRITICAL(&lock);
    expire_locked(now);
    state = access_state;
    const char *msg = notice;
    if (state.phase != PHONE_CLOSED)
        memcpy(ip, address, sizeof(ip));
    if (state.phase == PHONE_PENDING)
        memcpy(code, comparison, 7);
    else
        code[0] = 0;
    portEXIT_CRITICAL(&lock);
    url[0] = 0;
    if (state.phase == PHONE_QR) {
        char text[65];
        hex(text, state.secret);
        snprintf(url, 160, "https://%s/phone#%s", ip, text);
        msg = "Scan with your phone camera.";
    }
    if (state.phase == PHONE_PENDING)
        msg = "Approve only if your phone shows the same code.";
    if (state.phase == PHONE_ACTIVE)
        msg = "Phone connected. Access ends in 10 minutes.";
    snprintf(message, 96, "%s", msg);
    mbedtls_platform_zeroize(&state, sizeof(state));
}
