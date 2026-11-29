#include "meter_wifi_phone.h"
#include "meter_wifi_phone_verifier.h"
#include "meter_wifi_standalone.h"

#include <errno.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "mbedtls/platform_util.h"
#include "protocomm_security2.h"
#include "wifi_config.pb-c.h"
#include "session.pb-c.h"

#define WINDOW_US INT64_C(180000000)
#define SESSION_ID 1U
#define AP_IPV4 "192.168.4.1"
#define GCM_TAG_LEN 16

enum { WAITING, APPLYING, SAVED, FAILED };
static atomic_int trial;
static atomic_bool status_sent;
static int64_t deadline;
static bool (*authorized)(void);
static char ssid[33], key[64];
static struct ifreq ap_interface;
static protocomm_security_handle_t security;
static protocomm_security2_params_t params;

static bool within_window(void)
{
    return esp_timer_get_time() < deadline;
}

static bool alive(void)
{
    return within_window() && authorized();
}

static void wipe_free(void *data, size_t n)
{
    if (data) mbedtls_platform_zeroize(data, n);
    free(data);
}

static bool stage(const CmdSetConfig *cmd)
{
    if (!cmd || !cmd->ssid.len || cmd->ssid.len >= sizeof(ssid) ||
        cmd->passphrase.len < 8 || cmd->passphrase.len >= sizeof(key) ||
        memchr(cmd->ssid.data, 0, cmd->ssid.len)) return false;
    for (size_t i = 0; i < cmd->passphrase.len; ++i) {
        if (cmd->passphrase.data[i] < 0x20 || cmd->passphrase.data[i] > 0x7e) return false;
    }
    memcpy(ssid, cmd->ssid.data, cmd->ssid.len);
    memcpy(key, cmd->passphrase.data, cmd->passphrase.len);
    return true;
}

static void clear_candidate(void)
{
    mbedtls_platform_zeroize(ssid, sizeof(ssid));
    mbedtls_platform_zeroize(key, sizeof(key));
}

// Also wipe protobuf's temporary copies, including on partial decode failure.
static void *pb_alloc(void *opaque, size_t n)
{
    (void)opaque;
    size_t *buf = malloc(sizeof(max_align_t) + n);
    if (!buf) return NULL;
    *buf = n;
    return (uint8_t *)buf + sizeof(max_align_t);
}

static void pb_free(void *opaque, void *data)
{
    (void)opaque;
    if (!data) return;
    size_t *buf = (size_t *)((uint8_t *)data - sizeof(max_align_t));
    wipe_free(buf, sizeof(max_align_t) + *buf);
}

static size_t config_reply(uint8_t *input, size_t length, uint8_t *output, bool *apply, bool *terminal)
{
    ProtobufCAllocator allocator = {.alloc = pb_alloc, .free = pb_free};
    WiFiConfigPayload *req = wi_fi_config_payload__unpack(&allocator, length, input);
    if (!req) return 0;
    WiFiConfigPayload resp = WI_FI_CONFIG_PAYLOAD__INIT;
    RespSetConfig set = RESP_SET_CONFIG__INIT;
    RespApplyConfig start = RESP_APPLY_CONFIG__INIT;
    RespGetStatus status = RESP_GET_STATUS__INIT;
    WifiConnectedState connected = WIFI_CONNECTED_STATE__INIT;
    const int current = atomic_load(&trial);
    switch (req->msg) {
    case WI_FI_CONFIG_MSG_TYPE__TypeCmdSetConfig:
        if (req->payload_case != WI_FI_CONFIG_PAYLOAD__PAYLOAD_CMD_SET_CONFIG) break;
        set.status = STATUS__InvalidArgument;
        if (current == WAITING) {
            clear_candidate();
            if (stage(req->cmd_set_config)) set.status = STATUS__Success;
        }
        resp.msg = WI_FI_CONFIG_MSG_TYPE__TypeRespSetConfig;
        resp.payload_case = WI_FI_CONFIG_PAYLOAD__PAYLOAD_RESP_SET_CONFIG;
        resp.resp_set_config = &set;
        break;
    case WI_FI_CONFIG_MSG_TYPE__TypeCmdApplyConfig:
        if (req->payload_case != WI_FI_CONFIG_PAYLOAD__PAYLOAD_CMD_APPLY_CONFIG) break;
        *apply = current == WAITING && ssid[0];
        start.status = *apply ? STATUS__Success : STATUS__InvalidArgument;
        resp.msg = WI_FI_CONFIG_MSG_TYPE__TypeRespApplyConfig;
        resp.payload_case = WI_FI_CONFIG_PAYLOAD__PAYLOAD_RESP_APPLY_CONFIG;
        resp.resp_apply_config = &start;
        break;
    case WI_FI_CONFIG_MSG_TYPE__TypeCmdGetStatus:
        if (req->payload_case != WI_FI_CONFIG_PAYLOAD__PAYLOAD_CMD_GET_STATUS) break;
        if (current == SAVED) {
            status.state_case = RESP_GET_STATUS__STATE_CONNECTED;
            status.connected = &connected;
            *terminal = true;
        } else if (current == FAILED) {
            status.sta_state = WIFI_STATION_STATE__ConnectionFailed;
            status.state_case = RESP_GET_STATUS__STATE_FAIL_REASON;
            *terminal = true;
        } else {
            status.sta_state = current == APPLYING ? WIFI_STATION_STATE__Connecting : WIFI_STATION_STATE__Disconnected;
        }
        resp.msg = WI_FI_CONFIG_MSG_TYPE__TypeRespGetStatus;
        resp.payload_case = WI_FI_CONFIG_PAYLOAD__PAYLOAD_RESP_GET_STATUS;
        resp.resp_get_status = &status;
        break;
    default:
        break;
    }
    wi_fi_config_payload__free_unpacked(req, &allocator);
    return resp.payload_case ? wi_fi_config_payload__pack(&resp, output) : 0;
}

static esp_err_t post(httpd_req_t *req)
{
    uint8_t body[512], response[32];
    if (!alive() || !req->content_len || req->content_len > sizeof(body)) return ESP_FAIL;
    for (size_t offset = 0; offset < req->content_len;) {
        int n = httpd_req_recv(req, (char *)body + offset, req->content_len - offset);
        if (n <= 0) return ESP_FAIL;
        offset += (size_t)n;
    }
    if (!alive()) return ESP_FAIL;
    if (!strcmp(req->uri, "/proto-ver")) {
        httpd_resp_set_type(req, "application/json");
        return httpd_resp_sendstr(req, "{\"prov\":{\"ver\":\"v1.1\",\"sec_ver\":2,\"sec_patch_ver\":1,\"cap\":[]}}");
    }

    uint8_t *out = NULL;
    ssize_t out_len = 0;
    bool apply = false, terminal = false;
    esp_err_t err = ESP_FAIL;
    const protocomm_security_t *sec = &protocomm_security2;
    if (!strcmp(req->uri, "/prov-session")) {
        // A new handshake must not inherit credentials staged by another session.
        SessionData *msg = session_data__unpack(NULL, req->content_len, body);
        if (!msg) return ESP_FAIL;
        bool is_sec2 = msg->sec_ver == SEC_SCHEME_VERSION__SecScheme2 &&
                       msg->proto_case == SESSION_DATA__PROTO_SEC2 && msg->sec2;
        bool first = is_sec2 && msg->sec2->msg == SEC2_MSG_TYPE__S2Session_Command0;
        session_data__free_unpacked(msg, NULL);
        if (!is_sec2) return ESP_FAIL;
        if (first) {
            if (atomic_load(&trial) == WAITING) clear_candidate();
            if (sec->new_transport_session(security, SESSION_ID) != ESP_OK) return ESP_FAIL;
        }
        err = sec->security_req_handler(security, &params, SESSION_ID, body, req->content_len, &out, &out_len, NULL);
    } else if (req->content_len > GCM_TAG_LEN) {
        uint8_t *plain = NULL;
        ssize_t plain_len = 0;
        const esp_err_t decrypted = sec->decrypt(security, SESSION_ID, body, req->content_len, &plain, &plain_len);
        const size_t n = decrypted == ESP_OK ? config_reply(plain, plain_len, response, &apply, &terminal) : 0;
        wipe_free(plain, req->content_len - GCM_TAG_LEN);
        if (n) err = sec->encrypt(security, SESSION_ID, response, n, &out, &out_len);
    }
    if (err == ESP_OK && alive()) {
        httpd_resp_set_type(req, "application/octet-stream");
        err = httpd_resp_send(req, (char *)out, out_len);
        if (err == ESP_OK && apply) atomic_store(&trial, APPLYING);
        if (err == ESP_OK && terminal) atomic_store(&status_sent, true);
    } else {
        err = ESP_FAIL;
    }
    free(out);
    return err;
}

static int bounded_recv(httpd_handle_t server, int fd, char *buf, size_t n, int flags)
{
    (void)server;
    if (!alive()) return HTTPD_SOCK_ERR_FAIL;
    int ret = recv(fd, buf, n, flags);
    if (ret >= 0) return ret;
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ? HTTPD_SOCK_ERR_TIMEOUT : HTTPD_SOCK_ERR_FAIL;
}

static esp_err_t open_ap_socket(httpd_handle_t server, int fd)
{
    struct sockaddr_storage local = {0};
    socklen_t size = sizeof(local);
    if (!alive() || getsockname(fd, (struct sockaddr *)&local, &size)) return ESP_FAIL;
    const in_addr_t ap = inet_addr(AP_IPV4);
    bool ap_ip = local.ss_family == AF_INET && ((struct sockaddr_in *)&local)->sin_addr.s_addr == ap;
#if CONFIG_LWIP_IPV6
    if (local.ss_family == AF_INET6) {
        const struct in6_addr *addr = &((struct sockaddr_in6 *)&local)->sin6_addr;
        ap_ip = IN6_IS_ADDR_V4MAPPED(addr) && !memcmp(&addr->s6_addr[12], &ap, sizeof(ap));
    }
#endif
    if (!ap_ip ||
        setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, &ap_interface, sizeof(ap_interface))) return ESP_FAIL;
    return httpd_sess_set_recv_override(server, fd, bounded_recv);
}

static bool start_server(httpd_handle_t *server)
{
    esp_netif_t *iface = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
    if (!iface || esp_netif_get_netif_impl_name(iface, ap_interface.ifr_name) != ESP_OK) return false;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    cfg.max_open_sockets = 1;
    cfg.lru_purge_enable = true;
    cfg.recv_wait_timeout = cfg.send_wait_timeout = 1;
    cfg.open_fn = open_ap_socket;
    if (httpd_start(server, &cfg) != ESP_OK) return false;
    static const char *const uris[] = {"/proto-ver", "/prov-session", "/prov-config"};
    for (size_t i = 0; i < sizeof(uris) / sizeof(*uris); ++i) {
        const httpd_uri_t uri = {.uri = uris[i], .method = HTTP_POST, .handler = post};
        if (httpd_register_uri_handler(*server, &uri) != ESP_OK) return false;
    }
    return true;
}

static void hex(char *out, const uint8_t *bytes, size_t n)
{
    static const char alphabet[] = "0123456789abcdef";
    while (n--) {
        *out++ = alphabet[*bytes >> 4];
        *out++ = alphabet[*bytes++ & 15];
    }
    *out = 0;
}

bool meter_wifi_phone_run(bool (*allowed)(void), bool (*allow_save)(void), void (*display)(const char *))
{
    uint8_t random[27 + 16], verifier[384];
    char name[12] = "PROV_", ap_key[25], proof[25];
    httpd_handle_t server = NULL;
    bool ap = false, saved = false;
    authorized = allowed;
    deadline = esp_timer_get_time() + WINDOW_US;
    atomic_store(&trial, WAITING);
    atomic_store(&status_sent, false);
    // The SDK's security debug output can contain session keys.
    esp_log_level_set("security2", ESP_LOG_NONE);
    esp_log_level_set("srp6a", ESP_LOG_NONE);
    if (!alive() || meter_wifi_standalone_phone_random(random, sizeof(random)) != ESP_OK) goto end;
    hex(name + 5, random, 3);
    hex(ap_key, random + 3, 12);
    hex(proof, random + 15, 12);
    // Espressif's clients may decode the salt as an unsigned integer.
    random[27] |= 0x80;
    if (!meter_wifi_phone_verifier(random + 27, proof, verifier)) goto end;
    if (!alive() || meter_wifi_standalone_phone_begin(name, ap_key) != ESP_OK) goto end;
    ap = true;
    if (protocomm_security2.patch_ver != 1 || protocomm_security2.init(&security) != ESP_OK) goto end;
    params = (protocomm_security2_params_t){(const char *)random + 27, 16, (const char *)verifier, sizeof(verifier)};
    if (!alive() || !start_server(&server)) goto end;
    char info[METER_WIFI_PHONE_TEXT_CAPACITY];
    snprintf(info, sizeof(info), METER_WIFI_PHONE_INSTRUCTIONS, name, ap_key, proof);
    display(info);
    mbedtls_platform_zeroize(info, sizeof(info));
    mbedtls_platform_zeroize(ap_key, sizeof(ap_key));
    mbedtls_platform_zeroize(proof, sizeof(proof));
    mbedtls_platform_zeroize(random, 27);
    while (alive() && atomic_load(&trial) == WAITING) vTaskDelay(pdMS_TO_TICKS(50));
    if (alive() && atomic_load(&trial) == APPLYING) {
        display("Testing home Wi-Fi. Keep the phone connected...");
        saved = meter_wifi_standalone_phone_trial(ssid, key, alive, allow_save) == ESP_OK;
        clear_candidate();
        atomic_store(&trial, saved ? SAVED : FAILED);
        display(saved ? "Home Wi-Fi saved. Closing setup..." : "Home Wi-Fi not saved. Closing setup...");
        int64_t grace = esp_timer_get_time() + INT64_C(6000000);
        while (alive() && !atomic_load(&status_sent) && esp_timer_get_time() < grace) vTaskDelay(pdMS_TO_TICKS(50));
        if (alive() && atomic_load(&status_sent)) vTaskDelay(pdMS_TO_TICKS(250));
    }
end:
    if (server && httpd_stop(server) != ESP_OK) esp_restart();
    if (security) protocomm_security2.cleanup(security);
    security = NULL;
    params = (protocomm_security2_params_t){0};
    mbedtls_platform_zeroize(verifier, sizeof(verifier));
    clear_candidate();
    mbedtls_platform_zeroize(ap_key, sizeof(ap_key));
    mbedtls_platform_zeroize(proof, sizeof(proof));
    mbedtls_platform_zeroize(random, sizeof(random));
    if (ap) (void)meter_wifi_standalone_phone_end(saved);
    return saved;
}
