#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define ESP_OK 0
#define ESP_ERR_NOT_SUPPORTED 1
#define ESP_ERR_INVALID_STATE 2
#define ESP_ERR_NVS_NOT_FOUND 3
#define IO_ERROR 4
#define ESP_FLASH_ENC_MODE_RELEASE 1
#define ESP_PARTITION_TYPE_DATA 1
#define ESP_PARTITION_SUBTYPE_DATA_NVS_KEYS 4

typedef int esp_err_t;
typedef struct { bool encrypted; } esp_partition_t;
typedef struct { uint8_t bytes[64]; } nvs_sec_cfg_t;
typedef int nvs_handle_t;
typedef enum { NVS_READONLY, NVS_READWRITE } nvs_open_mode_t;

#include "../../main/meter_codex_account_store.h"

typedef struct {
    uint8_t bytes[METER_CODEX_SESSION_CAP];
    size_t size;
    uint8_t marker;
    bool present;
} flash_t;

static flash_t durable, staged;
static bool release_mode = true, keys_present = true, opened, secure;
static esp_partition_t keys = {.encrypted = true};
static nvs_open_mode_t open_mode;
static unsigned opens, sec_wipes;
static enum {
    OK, BAD_KEYS, BAD_INIT, BAD_OPEN, BAD_READ, BAD_WRITE, BAD_MARKER,
    BAD_ERASE_BLOB, BAD_ERASE_MARKER, BAD_COMMIT,
} fault;

int esp_get_flash_encryption_mode(void) { return release_mode ? ESP_FLASH_ENC_MODE_RELEASE : 0; }

const esp_partition_t *esp_partition_find_first(int type, int subtype, const char *name)
{
    assert(type == ESP_PARTITION_TYPE_DATA && subtype == ESP_PARTITION_SUBTYPE_DATA_NVS_KEYS);
    assert(strcmp(name, "nvs_keys") == 0);
    return keys_present ? &keys : NULL;
}

esp_err_t nvs_flash_read_security_cfg(const esp_partition_t *partition, nvs_sec_cfg_t *cfg)
{
    assert(partition == &keys && keys.encrypted);
    memset(cfg, 0x42, sizeof(*cfg));
    return fault == BAD_KEYS ? IO_ERROR : ESP_OK;
}

esp_err_t nvs_flash_secure_init_partition(const char *part, nvs_sec_cfg_t *cfg)
{
    assert(strcmp(part, "meterwifi") == 0 && cfg->bytes[0] == 0x42);
    secure = fault != BAD_INIT;
    return secure ? ESP_OK : IO_ERROR;
}

void mbedtls_platform_zeroize(void *bytes, size_t n)
{
    memset(bytes, 0, n);
    if (n == sizeof(nvs_sec_cfg_t)) ++sec_wipes;
}

esp_err_t nvs_open_from_partition(const char *part, const char *ns, nvs_open_mode_t mode, nvs_handle_t *handle)
{
    assert(secure && !opened && strcmp(part, "meterwifi") == 0 && strcmp(ns, "codex_account") == 0);
    ++opens;
    if (fault == BAD_OPEN) return IO_ERROR;
    if (mode == NVS_READONLY && !durable.marker && !durable.present) return ESP_ERR_NVS_NOT_FOUND;
    open_mode = mode;
    staged = durable;
    opened = true;
    *handle = 7;
    return ESP_OK;
}

void nvs_close(nvs_handle_t handle)
{
    assert(opened && handle == 7);
    opened = false;
    memset(&staged, 0, sizeof(staged));
}

esp_err_t nvs_get_u8(nvs_handle_t handle, const char *key, uint8_t *value)
{
    assert(opened && handle == 7 && strcmp(key, "logged_out") == 0);
    if (!staged.marker) return ESP_ERR_NVS_NOT_FOUND;
    *value = staged.marker;
    return ESP_OK;
}

esp_err_t nvs_get_blob(nvs_handle_t handle, const char *key, void *bytes, size_t *size)
{
    assert(opened && handle == 7 && strcmp(key, "session_v1") == 0);
    assert(*size == METER_CODEX_SESSION_CAP);
    if (!staged.present) return ESP_ERR_NVS_NOT_FOUND;
    if (staged.size > *size) return IO_ERROR;
    memcpy(bytes, staged.bytes, staged.size);
    *size = staged.size;
    return fault == BAD_READ ? IO_ERROR : ESP_OK;
}

esp_err_t nvs_set_blob(nvs_handle_t handle, const char *key, const void *bytes, size_t size)
{
    assert(opened && open_mode == NVS_READWRITE && handle == 7 && strcmp(key, "session_v1") == 0);
    assert(size > 0 && size <= METER_CODEX_SESSION_CAP);
    if (fault == BAD_WRITE) return IO_ERROR;
    memcpy(staged.bytes, bytes, size);
    staged.size = size;
    staged.present = true;
    return ESP_OK;
}

esp_err_t nvs_set_u8(nvs_handle_t handle, const char *key, uint8_t value)
{
    assert(opened && open_mode == NVS_READWRITE && handle == 7 && strcmp(key, "logged_out") == 0);
    if (fault == BAD_MARKER) return IO_ERROR;
    staged.marker = value;
    return ESP_OK;
}

esp_err_t nvs_erase_key(nvs_handle_t handle, const char *key)
{
    assert(opened && open_mode == NVS_READWRITE && handle == 7);
    if (strcmp(key, "session_v1") == 0) {
        if (fault == BAD_ERASE_BLOB) return IO_ERROR;
        if (!staged.present) return ESP_ERR_NVS_NOT_FOUND;
        staged.present = false;
        return ESP_OK;
    }
    assert(strcmp(key, "logged_out") == 0 && staged.marker);
    if (fault == BAD_ERASE_MARKER) return IO_ERROR;
    staged.marker = 0;
    return ESP_OK;
}

esp_err_t nvs_commit(nvs_handle_t handle)
{
    assert(opened && open_mode == NVS_READWRITE && handle == 7);
    if (fault == BAD_COMMIT) return IO_ERROR;
    durable = staged;
    return ESP_OK;
}

#include "../../main/meter_codex_account_store.c"

static void restore(meter_codex_account_restore_t expected, const uint8_t *record, size_t size)
{
    static meter_codex_login_session_t output;
    memset(&output, 0xee, sizeof(output));
    assert(!opened);
    secure = false; /* Reboot with no initialized secure partition or open handle. */
    assert(meter_codex_account_store_load(NULL, &output) == expected);
    assert(output.size == size);
    if (size) assert(memcmp(output.bytes, record, size) == 0);
    for (size_t i = size; i < sizeof(output.bytes); ++i) assert(!output.bytes[i]);
}

int main(void)
{
    const uint8_t original[] = {0x01, 0x02};
    const uint8_t rotated[] = {0x03, 0x04, 0x05};
    const uint8_t maximum[METER_CODEX_SESSION_CAP] = {0xf0};
    assert(!meter_codex_account_store_save(NULL, NULL, 2));
    assert(!meter_codex_account_store_save(NULL, original, 0));
    assert(!meter_codex_account_store_save(NULL, original, METER_CODEX_SESSION_CAP + 1U));
    assert(!opens);

    if (!CONFIG_METER_WIFI_STANDALONE || !CONFIG_NVS_ENCRYPTION ||
        !CONFIG_NVS_SEC_KEY_PROTECT_USING_FLASH_ENC || CONFIG_ESP_COREDUMP_ENABLE) {
        restore(METER_CODEX_ACCOUNT_STORE_ERROR, NULL, 0);
        assert(!meter_codex_account_store_save(NULL, original, sizeof(original)));
        assert(!meter_codex_account_store_erase(NULL) && !opens && !sec_wipes);
        return 0;
    }

    release_mode = false;
    restore(METER_CODEX_ACCOUNT_STORE_ERROR, NULL, 0);
    release_mode = true;
    keys_present = false;
    restore(METER_CODEX_ACCOUNT_STORE_ERROR, NULL, 0);
    keys_present = true;
    keys.encrypted = false;
    restore(METER_CODEX_ACCOUNT_STORE_ERROR, NULL, 0);
    keys.encrypted = true;
    fault = BAD_KEYS;
    restore(METER_CODEX_ACCOUNT_STORE_ERROR, NULL, 0);
    fault = BAD_INIT;
    restore(METER_CODEX_ACCOUNT_STORE_ERROR, NULL, 0);
    assert(opens == 0 && sec_wipes == 2);
    fault = BAD_OPEN;
    restore(METER_CODEX_ACCOUNT_STORE_ERROR, NULL, 0);
    fault = OK;
    restore(METER_CODEX_ACCOUNT_STORE_EMPTY, NULL, 0);
    assert(meter_codex_account_store_save(NULL, original, sizeof(original)));
    restore(METER_CODEX_ACCOUNT_STORE_LOADED, original, sizeof(original));

    fault = BAD_READ;
    restore(METER_CODEX_ACCOUNT_STORE_ERROR, NULL, 0);
    fault = BAD_WRITE;
    assert(!meter_codex_account_store_save(NULL, rotated, sizeof(rotated)));
    fault = BAD_COMMIT;
    assert(!meter_codex_account_store_save(NULL, rotated, sizeof(rotated)));
    assert(!meter_codex_account_store_erase(NULL));
    fault = OK;
    restore(METER_CODEX_ACCOUNT_STORE_LOADED, original, sizeof(original));
    assert(meter_codex_account_store_save(NULL, rotated, sizeof(rotated)));
    restore(METER_CODEX_ACCOUNT_STORE_LOADED, rotated, sizeof(rotated));

    fault = BAD_MARKER;
    assert(!meter_codex_account_store_erase(NULL));
    restore(METER_CODEX_ACCOUNT_STORE_LOADED, rotated, sizeof(rotated));
    fault = BAD_ERASE_BLOB;
    assert(!meter_codex_account_store_erase(NULL) && durable.present);
    restore(METER_CODEX_ACCOUNT_STORE_EMPTY, NULL, 0);
    fault = OK;
    assert(meter_codex_account_store_erase(NULL) && !durable.present);
    fault = BAD_ERASE_MARKER;
    assert(!meter_codex_account_store_save(NULL, maximum, sizeof(maximum)));
    restore(METER_CODEX_ACCOUNT_STORE_EMPTY, NULL, 0);
    fault = OK;
    assert(meter_codex_account_store_save(NULL, maximum, sizeof(maximum)));
    restore(METER_CODEX_ACCOUNT_STORE_LOADED, maximum, sizeof(maximum));

    durable.size = METER_CODEX_SESSION_CAP + 1U;
    restore(METER_CODEX_ACCOUNT_STORE_ERROR, NULL, 0);
    durable.size = 0;
    restore(METER_CODEX_ACCOUNT_STORE_ERROR, NULL, 0);
    durable.marker = 2;
    restore(METER_CODEX_ACCOUNT_STORE_ERROR, NULL, 0);
    assert(!meter_codex_account_store_save(NULL, rotated, sizeof(rotated)));
    assert(meter_codex_account_store_clear_saved() == ESP_OK && !durable.present);
    assert(meter_codex_account_store_clear_saved() == ESP_OK);
    restore(METER_CODEX_ACCOUNT_STORE_EMPTY, NULL, 0);
    return 0;
}
