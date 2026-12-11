/* Include the unchanged production translation unit to reach its static handler.
 * No production visibility, routing, authorization or state logic is replaced. */
#include "host.h"
#include <assert.h>
#include <unistd.h>
#define getsockname fake_getsockname
static int fake_getsockname(int fd, struct sockaddr *out, socklen_t *len)
{
    (void)fd;
    struct sockaddr_in local = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    memcpy(out, &local, sizeof(local));
    *len = sizeof(local);
    return 0;
}
#include "../../main/meter_phone_server.c"
#undef getsockname
int64_t test_now = 100;
char header_values[16][512];
static int reads, actions, brightness = 65, listener, checks;
#define CHECK(x)                                                                                             \
    do {                                                                                                     \
        checks++;                                                                                            \
        if (!(x)) {                                                                                          \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x);                                             \
            exit(1);                                                                                         \
        }                                                                                                    \
    } while (0)
esp_err_t meter_config_load(meter_config_t *c)
{
    memset(c, 0, sizeof(*c));
    return ESP_OK;
}
bool meter_config_is_complete(const meter_config_t *c)
{
    (void)c;
    return true;
}
bool meter_phone_tls_load(const char *i, char *c, size_t n, char *k, size_t m)
{
    (void)i;
    (void)c;
    (void)n;
    (void)k;
    (void)m;
    return false;
}
int meter_ui_remote_state(char *d, size_t n, const char *a, bool ok)
{
    (void)a;
    (void)ok;
    reads++;
    return snprintf(d, n, "%d:0:1:0:0:1:-:1:idle", brightness);
}
bool meter_ui_remote_action(const char *a)
{
    actions++;
    if (strcmp(a, "brightness-55"))
        return false;
    brightness -= 10;
    return true;
}
static const char *hdr(httpd_req_t *r, const char *k)
{
    for (int i = 0; i < r->out_n; i++)
        if (!strcmp(r->out[i].key, k))
            return r->out[i].value;
    return "";
}
static httpd_req_t request(const char *uri, httpd_method_t method, const char *session, const char *body,
                           const char *origin)
{
    httpd_req_t r = {.method = method, .fd = listener, .body = body, .content_len = body ? strlen(body) : 0};
    r.in[0] = (header_t){"Host", "127.0.0.1"};
    r.in[1] = (header_t){"Origin", origin ? origin : "https://127.0.0.1"};
    r.in[2] = (header_t){"X-Meter-Dashboard", "1"};
    r.in[3] = (header_t){"Cookie", session ? session : ""};
    const char *q = strchr(uri, '?');
    size_t len = q ? (size_t)(q - uri) : strlen(uri);
    r.query = q ? q + 1 : NULL;
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++)
        if (routes[i].method == method && strlen(routes[i].uri) == len && !strncmp(routes[i].uri, uri, len))
            r.user_ctx = (void *)&routes[i];
    CHECK(r.user_ctx);
    CHECK(handle(&r) == ESP_OK);
    CHECK(!strcmp(hdr(&r, "Cache-Control"), "no-store"));
    CHECK(!strcmp(hdr(&r, "Referrer-Policy"), "no-referrer"));
    CHECK(!strcmp(hdr(&r, "X-Content-Type-Options"), "nosniff"));
    CHECK(strstr(hdr(&r, "Content-Security-Policy"), "frame-ancestors 'none'"));
    return r;
}
static void denied(const char *u, httpd_method_t m, const char *c)
{
    int oldr = reads, olda = actions;
    httpd_req_t r = request(u, m, c, NULL, NULL);
    CHECK(!strcmp(r.status, "403 Forbidden"));
    CHECK(!strcmp(r.response, "Access unavailable. Scan a new code on the display."));
    CHECK(!*hdr(&r, "Set-Cookie"));
    CHECK(reads == oldr && actions == olda);
}
static void open_qr(char grant[65])
{
    uint8_t g[32];
    memset(g, 17, 32);
    test_now += 1000;
    wanted = true;
    strcpy(address, "127.0.0.1");
    CHECK(meter_phone_open(&access_state, test_now, g));
    char url[160], code[7], msg[96];
    meter_phone_status(url, code, msg);
    CHECK(!*code);
    CHECK(!strncmp(url, "https://127.0.0.1/phone#", 22));
    strcpy(grant, strchr(url, '#') + 1);
}
static void claim_qr(const char *g, char session[128], char code[7])
{
    httpd_req_t r = request("/phone/claim", HTTP_POST, NULL, g, NULL);
    CHECK(!*r.status);
    CHECK(sscanf(r.response, "{\"code\":\"%6[0-9]\"}", code) == 1);
    const char *h = hdr(&r, "Set-Cookie");
    CHECK(strstr(h, "; Secure; HttpOnly; SameSite=Strict; Path=/"));
    size_t n = strcspn(h, ";");
    memcpy(session, h, n);
    session[n] = 0;
    CHECK(!strstr(r.response, g));
    CHECK(!strstr(r.response, session + strlen(COOKIE)));
}
int main(void)
{
    listener = 42; /* Fake httpd socket: the sandbox disallows opening sockets. */
    char grant[65], session[128], code[7];
    open_qr(grant);
    httpd_req_t page = request("/phone", HTTP_GET, NULL, NULL, NULL);
    CHECK(strstr(page.response, "phone.js"));
    CHECK(!strstr(page.response, grant));
    denied("/phone/settings", HTTP_GET, NULL);
    denied("/api/display-settings", HTTP_GET, NULL);
    claim_qr(grant, session, code);
    httpd_req_t second = request("/phone/claim", HTTP_POST, NULL, grant, NULL);
    CHECK(!strcmp(second.status, "403 Forbidden"));
    CHECK(!*hdr(&second, "Set-Cookie"));
    httpd_req_t status = request("/phone/status", HTTP_GET, session, NULL, NULL);
    CHECK(!strcmp(status.response, "{\"active\":false}"));
    denied("/phone/settings", HTTP_GET, session);
    denied("/settings.js", HTTP_GET, session);
    denied("/api/display-settings", HTTP_GET, session);
    denied("/api/display-settings?id=local&action=brightness-55", HTTP_POST, session);
    CHECK(!meter_phone_approve("000000"));
    CHECK(meter_phone_approve(code));
    CHECK(!meter_phone_approve(code));
    denied("/api/display-settings", HTTP_GET,
           COOKIE "ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff");
    status = request("/phone/status", HTTP_GET, session, NULL, NULL);
    CHECK(!strcmp(status.response, "{\"active\":true}"));
    page = request("/phone/settings", HTTP_GET, session, NULL, NULL);
    CHECK(strstr(page.response, "settings.js"));
    CHECK(!strstr(page.response, grant));
    CHECK(!strstr(page.response, session + strlen(COOKIE)));
    httpd_req_t list = request("/api/display-settings", HTTP_GET, session, NULL, NULL);
    CHECK(strstr(list.response, "\"brightness\":65"));
    CHECK(strstr(list.response, "\"id\":\"local\""));
    CHECK(!strstr(list.response, grant));
    CHECK(!strstr(list.response, session + strlen(COOKIE)));
    CHECK(!strstr(list.response, "password"));
    CHECK(!strstr(list.response, "token"));
    httpd_req_t action =
        request("/api/display-settings?id=local&action=brightness-55", HTTP_POST, session, NULL, NULL);
    CHECK(!strcmp(action.response, "{}"));
    CHECK(actions == 1);
    list = request("/api/display-settings", HTTP_GET, session, NULL, NULL);
    CHECK(strstr(list.response, "\"brightness\":55"));
    action = request("/api/display-settings?id=local&action=brightness-55", HTTP_POST, session, NULL,
                     "https://other.invalid");
    CHECK(!strcmp(action.status, "403 Forbidden"));
    CHECK(actions == 1);
    httpd_req_t end = request("/phone/end", HTTP_POST, session, NULL, NULL);
    CHECK(strstr(hdr(&end, "Set-Cookie"), "Max-Age=0"));
    CHECK(access_state.phase == PHONE_CLOSED);
    denied("/api/display-settings", HTTP_GET, session);
    open_qr(grant);
    claim_qr(grant, session, code);
    meter_phone_cancel();
    CHECK(!meter_phone_approve(code));
    denied("/phone/status", HTTP_GET, session);
    open_qr(grant);
    test_now += 90;
    second = request("/phone/claim", HTTP_POST, NULL, grant, NULL);
    CHECK(!strcmp(second.status, "403 Forbidden"));
    open_qr(grant);
    claim_qr(grant, session, code);
    test_now += 60;
    CHECK(!meter_phone_approve(code));
    denied("/api/display-settings", HTTP_GET, session);
    open_qr(grant);
    claim_qr(grant, session, code);
    CHECK(meter_phone_approve(code));
    test_now += 599;
    list = request("/api/display-settings", HTTP_GET, session, NULL, NULL);
    CHECK(!*list.status);
    test_now++;
    denied("/api/display-settings", HTTP_GET, session);
    CHECK(access_state.phase == PHONE_CLOSED);
    printf("PASS: %d assertions; real production server/access, real assets and cJSON; fake IDF/httpd/UI.\n",
           checks);
    return 0;
}
