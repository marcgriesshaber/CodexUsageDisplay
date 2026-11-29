#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef int esp_err_t;
typedef int esp_netif_t;
typedef int nvs_handle_t;
typedef int esp_event_base_t;
typedef uint32_t TickType_t;
typedef unsigned *EventGroupHandle_t;
typedef struct { bool encrypted; } esp_partition_t;
typedef struct { unsigned char key[64]; } nvs_sec_cfg_t;
typedef struct { struct { unsigned addr; } ip; } esp_netif_ip_info_t;
typedef struct { esp_netif_t *esp_netif; } ip_event_got_ip_t;
typedef struct { int unused; } wifi_ap_record_t;
typedef struct { int nvs_enable; } wifi_init_config_t;
typedef struct {
    struct {
        char ssid[32];
        char password[64];
        struct { int authmode; } threshold;
        struct { bool capable; } pmf_cfg;
    } sta;
    struct {
        char ssid[32], password[64];
        int ssid_len, authmode, pairwise_cipher, max_connection, channel;
        struct { bool capable; } pmf_cfg;
    } ap;
} wifi_config_t;

enum {
    ESP_OK, ESP_ERR_NOT_SUPPORTED, ESP_ERR_INVALID_ARG, ESP_ERR_INVALID_STATE,
    ESP_ERR_TIMEOUT, ESP_ERR_NO_MEM, ESP_ERR_NVS_NOT_FOUND, ESP_ERR_NVS_KEYS_NOT_INITIALIZED,
    ESP_FAIL, ESP_FLASH_ENC_MODE_RELEASE, ESP_PARTITION_TYPE_DATA,
    ESP_PARTITION_SUBTYPE_DATA_NVS_KEYS, NVS_READONLY, NVS_READWRITE, WIFI_EVENT,
    WIFI_EVENT_STA_STOP, WIFI_AUTH_WPA2_PSK, WIFI_IF_STA, WIFI_STORAGE_RAM, WIFI_MODE_STA,
    WIFI_MODE_AP, WIFI_MODE_APSTA, WIFI_IF_AP, WIFI_CIPHER_TYPE_CCMP, IP_EVENT, IP_EVENT_STA_GOT_IP, ESP_LOG_NONE,
};
#define BIT0 1U
#define BIT1 2U
#define pdTRUE true

#define pdMS_TO_TICKS(ms) (ms)
#define WIFI_INIT_CONFIG_DEFAULT() ((wifi_init_config_t){1})

static bool release_mode, keys_ready, encrypted, radio, have_ip, associated, fail_write;
static bool pending_valid, fail_commit, fail_first_connect;
static int mode = WIFI_MODE_STA;
static unsigned attempts, writes, bits;
static TickType_t ticks;
static esp_netif_t netif;
static void (*stop_cb)(void *, esp_event_base_t, int32_t, void *);
static void (*ip_cb)(void *, esp_event_base_t, int32_t, void *);
static char stored[97], pending[97], active_ssid[33];

#if CONFIG_NVS_ENCRYPTION && !CONFIG_ESP_COREDUMP_ENABLE
static int esp_get_flash_encryption_mode(void) { return release_mode ? ESP_FLASH_ENC_MODE_RELEASE : 0; }
static const esp_partition_t *esp_partition_find_first(int type, int sub, const char *label)
{
    assert(type == ESP_PARTITION_TYPE_DATA && sub == ESP_PARTITION_SUBTYPE_DATA_NVS_KEYS);
    assert(!strcmp(label, "nvs_keys"));
    static esp_partition_t part = {.encrypted = true};
    return &part;
}
static esp_err_t nvs_flash_read_security_cfg(const esp_partition_t *part, nvs_sec_cfg_t *key)
{
    assert(part->encrypted && key);
    return keys_ready ? ESP_OK : ESP_ERR_NVS_KEYS_NOT_INITIALIZED;
}
static esp_err_t nvs_flash_secure_init_partition(const char *part, nvs_sec_cfg_t *key)
{
    assert(!strcmp(part, "meterwifi") && key);
    encrypted = true;
    return ESP_OK;
}
#endif
static esp_err_t nvs_open_from_partition(const char *part, const char *ns, int mode, nvs_handle_t *store)
{
    assert(encrypted && !strcmp(part, "meterwifi") && !strcmp(ns, "standalone"));
    *store = mode;
    return ESP_OK;
}
static esp_err_t nvs_get_blob(nvs_handle_t store, const char *key, void *out, size_t *size)
{
    assert(store == NVS_READONLY && !strcmp(key, "wpa2_v1") && *size == sizeof stored);
    if (!stored[0]) return ESP_ERR_NVS_NOT_FOUND;
    memcpy(out, stored, sizeof stored);
    return ESP_OK;
}
static esp_err_t nvs_set_blob(nvs_handle_t store, const char *key, const void *in, size_t size)
{
    assert(store == NVS_READWRITE && !strcmp(key, "wpa2_v1") && size == sizeof stored);
    assert(have_ip && associated);
    ++writes;
    if (fail_write) return ESP_FAIL;
    memcpy(pending, in, size);
    pending_valid = true;
    return ESP_OK;
}
static esp_err_t nvs_erase_key(nvs_handle_t store, const char *key)
{
    assert(store == NVS_READWRITE && !strcmp(key, "wpa2_v1") && !radio);
    memset(pending, 0, sizeof pending);
    pending_valid = true;
    return ESP_OK;
}
static esp_err_t nvs_commit(nvs_handle_t store)
{
    assert(store == NVS_READWRITE);
    if (fail_commit) return ESP_FAIL;
    if (pending_valid) memcpy(stored, pending, sizeof stored);
    return ESP_OK;
}
static void nvs_close(nvs_handle_t store) { (void)store; pending_valid = false; }
static void mbedtls_platform_zeroize(void *buf, size_t len) { memset(buf, 0, len); }

static void *esp_netif_get_handle_from_ifkey(const char *key) { (void)key; return NULL; }
static esp_err_t esp_netif_init(void) { return ESP_OK; }
static esp_err_t esp_event_loop_create_default(void) { return ESP_OK; }
static esp_netif_t *esp_netif_create_default_wifi_sta(void) { return &netif; }
static esp_netif_t *esp_netif_create_default_wifi_ap(void) { static esp_netif_t ap; return &ap; }
static esp_err_t esp_event_handler_register(int base, int id, void (*cb)(void *, int, int32_t, void *), void *arg)
{
    assert(!arg);
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_STOP) stop_cb = cb;
    else {
        assert(base == IP_EVENT && id == IP_EVENT_STA_GOT_IP);
        ip_cb = cb;
    }
    return ESP_OK;
}
static void esp_event_handler_unregister(int base, int id, void (*cb)(void *, int, int32_t, void *))
{ assert(base == IP_EVENT && id == IP_EVENT_STA_GOT_IP && cb == ip_cb); ip_cb = NULL; }
static EventGroupHandle_t xEventGroupCreate(void) { return &bits; }
static void xEventGroupSetBits(EventGroupHandle_t group, unsigned mask) { *group |= mask; }
static void xEventGroupClearBits(EventGroupHandle_t group, unsigned mask) { *group &= ~mask; }
static unsigned xEventGroupWaitBits(EventGroupHandle_t group, unsigned mask, bool clear, bool all, TickType_t time)
{
    assert(all && time);
    ticks += time;
    unsigned result = *group;
    if (clear) *group &= ~mask;
    return result;
}
static TickType_t xTaskGetTickCount(void) { return ticks; }
static void vTaskDelay(TickType_t delay) { ticks += delay; }

static esp_err_t esp_wifi_init(const wifi_init_config_t *config) { assert(config->nvs_enable == 0); return ESP_OK; }
static esp_err_t esp_wifi_set_storage(int storage) { assert(storage == WIFI_STORAGE_RAM); return ESP_OK; }
static esp_err_t esp_wifi_set_mode(int next) { mode = next; return ESP_OK; }
static void esp_log_level_set(const char *tag, int level) { assert(!strcmp(tag, "wifi") && level == ESP_LOG_NONE); }
static void esp_fill_random(void *bytes, size_t size) { assert(radio); memset(bytes, 0xa5, size); }
static void esp_restart(void) { assert(false); }
static esp_err_t esp_wifi_start(void) { assert(!radio); radio = true; return ESP_OK; }
static esp_err_t esp_wifi_stop(void)
{
    assert(radio);
    radio = associated = have_ip = false;
    if (mode != WIFI_MODE_AP) stop_cb(NULL, WIFI_EVENT, WIFI_EVENT_STA_STOP, NULL);
    return ESP_OK;
}
static esp_err_t esp_wifi_set_config(int iface, const wifi_config_t *config)
{
    if (iface == WIFI_IF_AP) {
        assert(!radio && mode == WIFI_MODE_AP && config->ap.authmode == WIFI_AUTH_WPA2_PSK &&
               config->ap.pairwise_cipher == WIFI_CIPHER_TYPE_CCMP &&
               config->ap.pmf_cfg.capable && config->ap.max_connection == 1 && config->ap.ssid_len);
        return ESP_OK;
    }
    assert((!radio || mode == WIFI_MODE_APSTA) && iface == WIFI_IF_STA);
    if (config->sta.ssid[0]) {
        assert(config->sta.threshold.authmode == WIFI_AUTH_WPA2_PSK && config->sta.pmf_cfg.capable);
    } else {
        assert(!config->sta.password[0]);
    }
    memcpy(active_ssid, config->sta.ssid, sizeof config->sta.ssid);
    return ESP_OK;
}
static esp_err_t esp_wifi_connect(void)
{
    assert(radio);
    ++attempts;
    if (fail_first_connect) { fail_first_connect = false; return ESP_FAIL; }
    associated = true;
    have_ip = strcmp(active_ssid, "No DHCP") != 0;
    if (have_ip && ip_cb) {
        ip_event_got_ip_t event = {.esp_netif = &netif};
        ip_cb(NULL, IP_EVENT, IP_EVENT_STA_GOT_IP, &event);
    }
    return ESP_OK;
}
static esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t *ap) { (void)ap; return associated ? ESP_OK : ESP_FAIL; }
static bool esp_netif_is_netif_up(esp_netif_t *iface) { assert(iface == &netif); return associated; }
static esp_err_t esp_netif_get_ip_info(esp_netif_t *iface, esp_netif_ip_info_t *ip)
{
    assert(iface == &netif);
    ip->ip.addr = have_ip;
    return ESP_OK;
}

#include "../main/meter_wifi_standalone.c"

#if CONFIG_NVS_ENCRYPTION && !CONFIG_ESP_COREDUMP_ENABLE
static bool phone_alive = true, phone_commit = true;
static bool phone_is_alive(void) { return phone_alive; }
static bool phone_can_commit(void) { return phone_commit; }
#endif

int main(void)
{
    assert(meter_wifi_standalone_start() == ESP_ERR_NOT_SUPPORTED);
    assert(meter_wifi_standalone_clear_saved() == ESP_ERR_NOT_SUPPORTED);
    assert(meter_wifi_standalone_configure("Demo", "synthetic") == ESP_ERR_INVALID_STATE);
    unsigned entropy = 0;
    assert(meter_wifi_standalone_phone_random(&entropy, sizeof entropy) == ESP_ERR_INVALID_STATE);
    assert(meter_wifi_standalone_phone_begin("PROV_fake", "fake-test-key") == ESP_ERR_INVALID_STATE);
    assert(!attempts && !writes);
    release_mode = true;
#if CONFIG_NVS_ENCRYPTION && !CONFIG_ESP_COREDUMP_ENABLE
    assert(meter_wifi_standalone_start() == ESP_ERR_NVS_KEYS_NOT_INITIALIZED);
    assert(meter_wifi_standalone_clear_saved() == ESP_ERR_NVS_KEYS_NOT_INITIALIZED);
#endif
    keys_ready = true;
#if CONFIG_NVS_ENCRYPTION && !CONFIG_ESP_COREDUMP_ENABLE
    assert(meter_wifi_standalone_start() == ESP_OK && !radio);
    assert(meter_wifi_standalone_phone_random(&entropy, sizeof entropy) == ESP_OK && entropy && !radio);
    assert(meter_wifi_standalone_configure("", "synthetic") == ESP_ERR_INVALID_ARG);
    assert(meter_wifi_standalone_configure("Demo", "too few") == ESP_ERR_INVALID_ARG);
    assert(meter_wifi_standalone_configure("Demo", "line\nbreak") == ESP_ERR_INVALID_ARG);
    assert(!attempts && !writes);
    assert(meter_wifi_standalone_configure("No DHCP", "synthetic") == ESP_ERR_TIMEOUT);
    assert(!writes && !radio && !active_ssid[0]);
    assert(meter_wifi_standalone_configure("First", "synthetic") == ESP_OK);
    assert(!strcmp(stored, "First") && writes == 1);
    assert(meter_wifi_standalone_poll());
    assert(meter_wifi_standalone_configure("No DHCP", "synthetic") == ESP_ERR_TIMEOUT);
    assert(!strcmp(stored, "First") && !strcmp(active_ssid, "First") && writes == 1);
    assert(meter_wifi_standalone_phone_begin("PROV_fake", "fake-test-key") == ESP_OK && mode == WIFI_MODE_AP);
    phone_alive = false;
    assert(meter_wifi_standalone_phone_trial("Cancelled", "fake-home-password", phone_is_alive, phone_can_commit) != ESP_OK);
    assert(writes == 1 && meter_wifi_standalone_phone_end(false) && mode == WIFI_MODE_STA);
    phone_alive = true;
    assert(meter_wifi_standalone_phone_begin("PROV_fake", "fake-test-key") == ESP_OK);
    assert(meter_wifi_standalone_phone_trial("No DHCP", "fake-home-password", phone_is_alive, phone_can_commit) == ESP_ERR_TIMEOUT);
    assert(writes == 1 && meter_wifi_standalone_phone_end(false) && !strcmp(active_ssid, "First"));
    assert(meter_wifi_standalone_phone_begin("PROV_fake", "fake-test-key") == ESP_OK);
    phone_commit = false;
    assert(meter_wifi_standalone_phone_trial("Cancelled", "fake-home-password", phone_is_alive, phone_can_commit) != ESP_OK);
    assert(writes == 1 && meter_wifi_standalone_phone_end(false) && !strcmp(active_ssid, "First"));
    assert(meter_wifi_standalone_phone_begin("PROV_fake", "fake-test-key") == ESP_OK);
    phone_commit = true;
    assert(meter_wifi_standalone_phone_trial("From Phone", "fake-home-password", phone_is_alive, phone_can_commit) == ESP_OK);
    assert(meter_wifi_standalone_phone_end(true) && mode == WIFI_MODE_STA && !strcmp(stored, "From Phone"));
    fail_write = true;
    assert(meter_wifi_standalone_phone_begin("PROV_fake", "fake-test-key") == ESP_OK);
    assert(meter_wifi_standalone_phone_trial("Second", "fake-home-password", phone_is_alive, phone_can_commit) == ESP_FAIL);
    assert(meter_wifi_standalone_phone_end(false) && mode == WIFI_MODE_STA);
    assert(!strcmp(stored, "From Phone") && !strcmp(active_ssid, "From Phone"));
    assert(meter_wifi_standalone_configure("Second", "synthetic") == ESP_FAIL);
    assert(!strcmp(stored, "From Phone") && !strcmp(active_ssid, "From Phone"));
    fail_write = false;
    assert(meter_wifi_standalone_configure("12345678901234567890123456789012", "synthetic") == ESP_OK);
    assert(strlen(stored) == 32);
    assert(switch_network(NULL) == ESP_OK);
    s_netif = NULL;
    s_ready = false;
    fail_first_connect = true;
    assert(meter_wifi_standalone_start() == ESP_OK && !associated);
    assert(!meter_wifi_standalone_poll() && meter_wifi_standalone_poll());
    assert(!strcmp(active_ssid, stored));
    associated = have_ip = false;
    assert(!meter_wifi_standalone_poll() && meter_wifi_standalone_poll());
    assert(meter_wifi_standalone_clear_saved() == ESP_ERR_INVALID_STATE);
    assert(meter_wifi_standalone_forget() == ESP_OK);
    assert(!stored[0] && !radio && !meter_wifi_standalone_poll());
    s_netif = NULL;
    strcpy(stored, "Synthetic prior SSID");
    fail_commit = true;
    assert(meter_wifi_standalone_clear_saved() == ESP_FAIL && stored[0]);
    fail_commit = false;
    assert(meter_wifi_standalone_clear_saved() == ESP_OK && !stored[0] && !radio);
    assert(meter_wifi_standalone_clear_saved() == ESP_OK && !radio);
#else
    assert(meter_wifi_standalone_start() == ESP_ERR_NOT_SUPPORTED);
    assert(!radio && !writes);
#endif
    printf("standalone Wi-Fi (NVS encryption=%d, core dumps=%d): passed\n",
           CONFIG_NVS_ENCRYPTION, CONFIG_ESP_COREDUMP_ENABLE);
    return 0;
}
