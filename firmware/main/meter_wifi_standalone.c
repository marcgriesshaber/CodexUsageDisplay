#include "meter_wifi_standalone.h"

#include <string.h>
#include "esp_event.h"
#include "esp_flash_encrypt.h"
#include "esp_netif.h"
#include "esp_partition.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "mbedtls/platform_util.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sdkconfig.h"
#if CONFIG_METER_WIFI_STANDALONE
#include "esp_log.h"
#include "esp_random.h"
#include "esp_system.h"
#endif

#define WIFI_PARTITION "meterwifi"
#define WIFI_NAMESPACE "standalone"
#define WIFI_RECORD "wpa2_v1"
#define STA_STOPPED BIT0

typedef struct {
    char ssid[33];
    char passphrase[64];
} credentials_t;

static esp_netif_t *s_netif;
static EventGroupHandle_t s_events;
static bool s_started;
static bool s_ready;
static bool s_fault;

static bool credentials_valid(const credentials_t *credentials)
{
    size_t ssid_len = strnlen(credentials->ssid, sizeof(credentials->ssid));
    size_t pass_len = strnlen(credentials->passphrase, sizeof(credentials->passphrase));
    if (!ssid_len || ssid_len >= sizeof(credentials->ssid) ||
        pass_len < 8 || pass_len >= sizeof(credentials->passphrase)) return false;
    for (size_t i = 0; i < pass_len; ++i) {
        unsigned char c = credentials->passphrase[i];
        if (c < 0x20 || c > 0x7e) return false;
    }
    return true;
}

static esp_err_t open_encrypted_store(void)
{
#if CONFIG_NVS_ENCRYPTION && !CONFIG_ESP_COREDUMP_ENABLE
    if (esp_get_flash_encryption_mode() != ESP_FLASH_ENC_MODE_RELEASE) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    const esp_partition_t *keys = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                                           ESP_PARTITION_SUBTYPE_DATA_NVS_KEYS,
                                                           "nvs_keys");
    if (!keys || !keys->encrypted) return ESP_ERR_NOT_SUPPORTED;
    nvs_sec_cfg_t security = {0};
    esp_err_t err = nvs_flash_read_security_cfg(keys, &security);
    if (err == ESP_OK) err = nvs_flash_secure_init_partition(WIFI_PARTITION, &security);
    mbedtls_platform_zeroize(&security, sizeof(security));
    return err;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

static esp_err_t load_credentials(credentials_t *credentials)
{
    nvs_handle_t store;
    esp_err_t err = nvs_open_from_partition(WIFI_PARTITION, WIFI_NAMESPACE, NVS_READONLY, &store);
    if (err != ESP_OK) return err;
    size_t size = sizeof(*credentials);
    err = nvs_get_blob(store, WIFI_RECORD, credentials, &size);
    nvs_close(store);
    if (err == ESP_OK && (size != sizeof(*credentials) || !credentials_valid(credentials))) {
        return ESP_ERR_INVALID_STATE;
    }
    return err;
}

static esp_err_t write_credentials(const credentials_t *credentials)
{
    nvs_handle_t store;
    esp_err_t err = nvs_open_from_partition(WIFI_PARTITION, WIFI_NAMESPACE, NVS_READWRITE, &store);
    if (err != ESP_OK) return err;
    if (credentials) {
        err = nvs_set_blob(store, WIFI_RECORD, credentials, sizeof(*credentials));
    } else {
        err = nvs_erase_key(store, WIFI_RECORD);
        if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
    }
    if (err == ESP_OK) err = nvs_commit(store);
    nvs_close(store);
    return err;
}

static void on_sta_stop(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    (void)data;
    xEventGroupSetBits(s_events, STA_STOPPED);
}

static esp_err_t set_station_config(const credentials_t *credentials)
{
    wifi_config_t config = {0};
    if (credentials) {
        memcpy(config.sta.ssid, credentials->ssid, sizeof(config.sta.ssid));
        memcpy(config.sta.password, credentials->passphrase, sizeof(config.sta.password));
        config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
        config.sta.pmf_cfg.capable = true;
    }
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &config);
    mbedtls_platform_zeroize(&config, sizeof(config));
    return err;
}

static esp_err_t switch_network(const credentials_t *credentials)
{
    if (s_fault) return ESP_ERR_INVALID_STATE;
    if (s_started) {
        // The default netif handler must take the old interface down before the next DHCP attempt.
        xEventGroupClearBits(s_events, STA_STOPPED);
        esp_err_t err = esp_wifi_stop();
        if (err != ESP_OK || !(xEventGroupWaitBits(s_events, STA_STOPPED, pdTRUE, pdTRUE,
                                                   pdMS_TO_TICKS(2000)) & STA_STOPPED)) {
            s_fault = true;
            return err != ESP_OK ? err : ESP_ERR_TIMEOUT;
        }
        s_started = false;
    }

    esp_err_t err = set_station_config(credentials);
    if (err != ESP_OK || !credentials) return err;
    err = esp_wifi_start();
    if (err != ESP_OK) return err;
    s_started = true;
    return esp_wifi_connect();
}

esp_err_t meter_wifi_standalone_start(void)
{
    if (s_netif) return ESP_ERR_INVALID_STATE;
    esp_err_t err = open_encrypted_store();
    if (err != ESP_OK) return err;
    err = esp_netif_init();
    if (err != ESP_OK) return err;
    if (esp_netif_get_handle_from_ifkey("WIFI_STA_DEF") ||
        esp_netif_get_handle_from_ifkey("WIFI_AP_DEF")) return ESP_ERR_INVALID_STATE;
    err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) return err;
    s_netif = esp_netif_create_default_wifi_sta();
    if (!s_netif) return ESP_ERR_NO_MEM;
    s_events = xEventGroupCreate();
    if (!s_events) return ESP_ERR_NO_MEM;
    err = esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_STOP, on_sta_stop, NULL);
    if (err != ESP_OK) return err;
    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    config.nvs_enable = 0;
#if CONFIG_METER_WIFI_STANDALONE
    esp_log_level_set("wifi", ESP_LOG_NONE);
#endif
    err = esp_wifi_init(&config);
    if (err != ESP_OK) return err;
    err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (err != ESP_OK) return err;
    err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err != ESP_OK) return err;
    s_ready = true;
    credentials_t saved = {0};
    err = load_credentials(&saved);
    if (err == ESP_OK) {
        err = switch_network(&saved);
        // A first connect request can fail while the initialized station is healthy.
        // Keep the worker running so its normal reconnect policy can retry.
        if (s_started && !s_fault) err = ESP_OK;
    }
    else if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
    mbedtls_platform_zeroize(&saved, sizeof(saved));
    return err;
}

static bool has_ipv4(void)
{
    esp_netif_ip_info_t ip;
    wifi_ap_record_t ap;
    return esp_wifi_sta_get_ap_info(&ap) == ESP_OK && esp_netif_is_netif_up(s_netif) &&
           esp_netif_get_ip_info(s_netif, &ip) == ESP_OK && ip.ip.addr != 0;
}

#if CONFIG_METER_WIFI_STANDALONE
#define TRIAL_IPV4 BIT1
static esp_netif_t *s_phone_ap;

esp_err_t meter_wifi_standalone_phone_random(void *bytes, size_t size)
{
    if (!s_ready || s_fault) return ESP_ERR_INVALID_STATE;
    if (!s_started) {
        esp_err_t err = esp_wifi_start();
        if (err != ESP_OK) return err;
        s_started = true;
        esp_fill_random(bytes, size);
        return switch_network(NULL);
    }
    esp_fill_random(bytes, size);
    return ESP_OK;
}

static void on_sta_ip(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)id;
    if (((ip_event_got_ip_t *)data)->esp_netif == s_netif) xEventGroupSetBits(s_events, TRIAL_IPV4);
}

bool meter_wifi_standalone_phone_end(bool saved)
{
    if (saved && esp_wifi_set_mode(WIFI_MODE_STA) == ESP_OK) return has_ipv4();
    // Do not leave the setup radio on even if the driver fails to change mode.
    if (esp_wifi_stop() != ESP_OK) esp_restart();
    if (s_started && !(xEventGroupWaitBits(s_events, STA_STOPPED, pdTRUE, pdTRUE,
                                          pdMS_TO_TICKS(2000)) & STA_STOPPED)) s_fault = true;
    s_started = false;
    if (esp_wifi_set_mode(WIFI_MODE_STA) != ESP_OK) s_fault = true;
    credentials_t previous = {0};
    esp_err_t err = load_credentials(&previous);
    if (err == ESP_OK) err = switch_network(&previous);
    else if (err == ESP_ERR_NVS_NOT_FOUND) err = switch_network(NULL);
    mbedtls_platform_zeroize(&previous, sizeof(previous));
    return err == ESP_OK && s_started && has_ipv4();
}

esp_err_t meter_wifi_standalone_phone_begin(const char *ssid, const char *key)
{
    if (!s_ready || s_fault) return ESP_ERR_INVALID_STATE;
    const size_t n = strnlen(ssid, 33), p = strnlen(key, 64);
    if (!n || n > 32 || p < 8 || p > 63) return ESP_ERR_INVALID_ARG;
    if (!s_phone_ap) {
        esp_err_t err = esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_sta_ip, NULL);
        if (err != ESP_OK) return err;
        s_phone_ap = esp_netif_create_default_wifi_ap();
        if (!s_phone_ap) {
            esp_event_handler_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, on_sta_ip);
            return ESP_ERR_NO_MEM;
        }
    }
    esp_err_t err = switch_network(NULL);
    if (err != ESP_OK) return err;
    wifi_config_t config = {0};
    config.ap.ssid_len = n;
    memcpy(config.ap.ssid, ssid, n);
    memcpy(config.ap.password, key, p);
    config.ap.authmode = WIFI_AUTH_WPA2_PSK;
    config.ap.pairwise_cipher = WIFI_CIPHER_TYPE_CCMP;
    config.ap.max_connection = 1;
    config.ap.channel = 1;
    config.ap.pmf_cfg.capable = true;
    err = esp_wifi_set_mode(WIFI_MODE_AP);
    if (err == ESP_OK) err = esp_wifi_set_config(WIFI_IF_AP, &config);
    mbedtls_platform_zeroize(&config, sizeof(config));
    xEventGroupClearBits(s_events, STA_STOPPED | TRIAL_IPV4);
    if (err == ESP_OK) err = esp_wifi_start();
    if (err != ESP_OK) (void)meter_wifi_standalone_phone_end(false);
    return err;
}

esp_err_t meter_wifi_standalone_phone_trial(const char *ssid, const char *passphrase,
                                            bool (*alive)(void), bool (*allow_save)(void))
{
    credentials_t candidate = {0};
    size_t n = strnlen(ssid, sizeof(candidate.ssid)), p = strnlen(passphrase, sizeof(candidate.passphrase));
    if (n >= sizeof(candidate.ssid) || p >= sizeof(candidate.passphrase)) return ESP_ERR_INVALID_ARG;
    memcpy(candidate.ssid, ssid, n);
    memcpy(candidate.passphrase, passphrase, p);
    esp_err_t err = ESP_ERR_INVALID_ARG;
    if (!credentials_valid(&candidate) || !alive()) goto done;
    err = esp_wifi_set_mode(WIFI_MODE_APSTA);
    if (err != ESP_OK) goto done;
    s_started = true;
    err = set_station_config(&candidate);
    xEventGroupClearBits(s_events, TRIAL_IPV4);
    if (err != ESP_OK || (err = esp_wifi_connect()) != ESP_OK) goto done;
    const TickType_t start = xTaskGetTickCount();
    err = ESP_ERR_TIMEOUT;
    while (alive() && xTaskGetTickCount() - start < pdMS_TO_TICKS(25000)) {
        if ((xEventGroupWaitBits(s_events, TRIAL_IPV4, pdTRUE, pdTRUE, pdMS_TO_TICKS(100)) & TRIAL_IPV4) && has_ipv4()) {
            if (alive() && allow_save()) err = write_credentials(&candidate);
            break;
        }
    }
done:
    mbedtls_platform_zeroize(&candidate, sizeof(candidate));
    return err;
}
#endif

bool meter_wifi_standalone_poll(void)
{
    if (!s_ready || !s_started || s_fault) return false;
    if (has_ipv4()) return true;
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) (void)esp_wifi_connect();
    return false;
}

esp_err_t meter_wifi_standalone_configure(const char *ssid, const char *passphrase)
{
    if (!s_ready || s_fault) return ESP_ERR_INVALID_STATE;
    credentials_t candidate = {0};
    if (!ssid || !passphrase) return ESP_ERR_INVALID_ARG;
    size_t ssid_len = strnlen(ssid, sizeof(candidate.ssid));
    size_t pass_len = strnlen(passphrase, sizeof(candidate.passphrase));
    if (ssid_len >= sizeof(candidate.ssid) || pass_len >= sizeof(candidate.passphrase)) {
        return ESP_ERR_INVALID_ARG;
    }
    memcpy(candidate.ssid, ssid, ssid_len);
    memcpy(candidate.passphrase, passphrase, pass_len);
    credentials_t saved = {0};
    esp_err_t err = ESP_ERR_INVALID_ARG;
    if (credentials_valid(&candidate)) {
        esp_err_t saved_result = load_credentials(&saved);
        err = saved_result;
        if (saved_result == ESP_OK || saved_result == ESP_ERR_NVS_NOT_FOUND) {
            err = switch_network(&candidate);
            if (err == ESP_OK) {
                TickType_t start = xTaskGetTickCount();
                while (!has_ipv4() && xTaskGetTickCount() - start < pdMS_TO_TICKS(25000)) {
                    vTaskDelay(pdMS_TO_TICKS(250));
                }
                err = has_ipv4() ? write_credentials(&candidate) : ESP_ERR_TIMEOUT;
            }
            if (err != ESP_OK) {
                esp_err_t restore = switch_network(saved_result == ESP_OK ? &saved : NULL);
                if (restore != ESP_OK) err = restore;
            }
        }
    }
    mbedtls_platform_zeroize(&candidate, sizeof(candidate));
    mbedtls_platform_zeroize(&saved, sizeof(saved));
    return err;
}

esp_err_t meter_wifi_standalone_forget(void)
{
    if (!s_ready || s_fault) return ESP_ERR_INVALID_STATE;
    esp_err_t err = switch_network(NULL);
    if (err != ESP_OK) return err;
    return write_credentials(NULL);
}

esp_err_t meter_wifi_standalone_clear_saved(void)
{
    if (s_netif) return ESP_ERR_INVALID_STATE;
    esp_err_t err = open_encrypted_store();
    return err == ESP_OK ? write_credentials(NULL) : err;
}
