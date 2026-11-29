#include "meter_codex_account_store.h"

#include "esp_flash_encrypt.h"
#include "esp_partition.h"
#include "mbedtls/platform_util.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

#define PARTITION "meterwifi"
#define NAMESPACE "codex_account"
#define SESSION_KEY "session_v1"
#define LOGOUT_KEY "logged_out"

static esp_err_t open_store(nvs_open_mode_t mode, nvs_handle_t *store)
{
#if CONFIG_METER_WIFI_STANDALONE && CONFIG_NVS_ENCRYPTION && \
    CONFIG_NVS_SEC_KEY_PROTECT_USING_FLASH_ENC && !CONFIG_ESP_COREDUMP_ENABLE
    if (esp_get_flash_encryption_mode() != ESP_FLASH_ENC_MODE_RELEASE) return ESP_ERR_NOT_SUPPORTED;
    const esp_partition_t *keys = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                                           ESP_PARTITION_SUBTYPE_DATA_NVS_KEYS,
                                                           "nvs_keys");
    if (!keys || !keys->encrypted) return ESP_ERR_NOT_SUPPORTED;
    nvs_sec_cfg_t security = {0};
    esp_err_t err = nvs_flash_read_security_cfg(keys, &security);
    // Wi-Fi can already have initialized this partition with the same protected key.
    if (err == ESP_OK) err = nvs_flash_secure_init_partition(PARTITION, &security);
    mbedtls_platform_zeroize(&security, sizeof(security));
    if (err != ESP_OK) return err;
    return nvs_open_from_partition(PARTITION, NAMESPACE, mode, store);
#else
    (void)mode;
    (void)store;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

meter_codex_account_restore_t meter_codex_account_store_load(void *ctx, meter_codex_login_session_t *session)
{
    (void)ctx;
    if (!session) return METER_CODEX_ACCOUNT_STORE_ERROR;
    mbedtls_platform_zeroize(session, sizeof(*session));
    nvs_handle_t store;
    esp_err_t err = open_store(NVS_READONLY, &store);
    if (err == ESP_ERR_NVS_NOT_FOUND) return METER_CODEX_ACCOUNT_STORE_EMPTY;
    if (err != ESP_OK) return METER_CODEX_ACCOUNT_STORE_ERROR;

    uint8_t logged_out;
    err = nvs_get_u8(store, LOGOUT_KEY, &logged_out);
    size_t size = sizeof(session->bytes);
    if (err == ESP_ERR_NVS_NOT_FOUND) err = nvs_get_blob(store, SESSION_KEY, session->bytes, &size);
    else if (err == ESP_OK) err = logged_out == 1 ? ESP_ERR_NVS_NOT_FOUND : ESP_ERR_INVALID_STATE;
    nvs_close(store);
    if (err == ESP_OK && size > 0 && size <= sizeof(session->bytes)) {
        session->size = size;
        return METER_CODEX_ACCOUNT_STORE_LOADED;
    }
    mbedtls_platform_zeroize(session, sizeof(*session));
    return err == ESP_ERR_NVS_NOT_FOUND ? METER_CODEX_ACCOUNT_STORE_EMPTY : METER_CODEX_ACCOUNT_STORE_ERROR;
}

bool meter_codex_account_store_save(void *ctx, const uint8_t *record, size_t size)
{
    (void)ctx;
    if (!record || !size || size > METER_CODEX_SESSION_CAP) return false;
    nvs_handle_t store;
    if (open_store(NVS_READWRITE, &store) != ESP_OK) return false;

    uint8_t logged_out;
    esp_err_t err = nvs_get_u8(store, LOGOUT_KEY, &logged_out);
    const bool blocked = err == ESP_OK && logged_out == 1;
    if (err == ESP_ERR_NVS_NOT_FOUND || blocked) {
        err = nvs_set_blob(store, SESSION_KEY, record, size);
        if (err == ESP_OK) err = nvs_commit(store);
        if (err == ESP_OK && blocked) {
            err = nvs_erase_key(store, LOGOUT_KEY);
            if (err == ESP_OK) err = nvs_commit(store);
        }
    } else if (err == ESP_OK) {
        err = ESP_ERR_INVALID_STATE;
    }
    nvs_close(store);
    return err == ESP_OK;
}

esp_err_t meter_codex_account_store_clear_saved(void)
{
    nvs_handle_t store;
    esp_err_t err = open_store(NVS_READWRITE, &store);
    if (err != ESP_OK) return err;

    // Publish durable absence first so interrupted blob cleanup cannot restore it.
    err = nvs_set_u8(store, LOGOUT_KEY, 1);
    if (err == ESP_OK) err = nvs_commit(store);
    if (err == ESP_OK) {
        err = nvs_erase_key(store, SESSION_KEY);
        if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
        if (err == ESP_OK) err = nvs_commit(store);
    }
    nvs_close(store);
    return err;
}

bool meter_codex_account_store_erase(void *ctx)
{
    (void)ctx;
    return meter_codex_account_store_clear_saved() == ESP_OK;
}
