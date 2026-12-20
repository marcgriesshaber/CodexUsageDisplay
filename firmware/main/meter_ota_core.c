#include "meter_ota_core.h"
#include "meter_ota_progress.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_app_format.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include "mbedtls/ecp.h"
#include "mbedtls/pk.h"
#include "mbedtls/sha256.h"
#include "sdkconfig.h"

/* Only scalar copies and rate arithmetic are protected, never I/O or delays. */
static portMUX_TYPE progress_lock = portMUX_INITIALIZER_UNLOCKED;
static meter_ota_progress_t progress;
static int64_t rate_start_us, last_write_us;
static uint32_t rate_start_bytes;

void meter_ota_progress_reset(meter_ota_phase_t phase)
{
    portENTER_CRITICAL(&progress_lock);
    progress = (meter_ota_progress_t){ .phase = phase };
    rate_start_us = last_write_us = 0;
    rate_start_bytes = 0;
    portEXIT_CRITICAL(&progress_lock);
}

meter_ota_progress_t meter_ota_progress(void)
{
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&progress_lock);
    meter_ota_progress_t snapshot = progress;
    if (snapshot.phase != METER_OTA_WRITING || now - last_write_us >= 2000000)
        snapshot.bytes_per_sec = 0;
    portEXIT_CRITICAL(&progress_lock);
    return snapshot;
}

static void progress_phase(meter_ota_phase_t phase)
{
    portENTER_CRITICAL(&progress_lock);
    progress.phase = phase;
    progress.bytes_per_sec = 0;
    portEXIT_CRITICAL(&progress_lock);
}

static void progress_written(uint32_t written)
{
    int64_t now = esp_timer_get_time();
    portENTER_CRITICAL(&progress_lock);
    if (progress.phase != METER_OTA_WRITING || now - last_write_us >= 2000000) {
        rate_start_us = now;
        rate_start_bytes = written;
        progress.bytes_per_sec = 0;
    }
    progress.phase = METER_OTA_WRITING;
    progress.written = written;
    last_write_us = now;
    int64_t elapsed = now - rate_start_us;
    if (elapsed >= 250000) {
        uint32_t sample = (uint32_t)((uint64_t)(written - rate_start_bytes) * 1000000 / elapsed);
        progress.bytes_per_sec = progress.bytes_per_sec ?
            (uint32_t)(((uint64_t)progress.bytes_per_sec * 3 + sample) / 4) : sample;
        rate_start_us = now;
        rate_start_bytes = written;
    }
    portEXIT_CRITICAL(&progress_lock);
}

#define BOARD "waveshare-esp32-s3-touch-amoled-2.16"
#if CONFIG_METER_WIFI_STANDALONE
#define LAYOUT "protected"
#else
#define LAYOUT "ota"
#endif
#define PROJECT "codex_usage_meter"
#define IMAGE PROJECT ".bin"
#define MAX_MANIFEST 1024
#define MAX_SIGNATURE 72  // DER ECDSA with two P-256 scalars.
#define MAX_IMAGE (4U * 1024 * 1024)
#define MIN_IMAGE (sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t) + sizeof(esp_app_desc_t))
#define MAX_URL 2048
#define MAX_REDIRECTS 4
#define IO_TIMEOUT_MS 10000
#define CHECK_TIMEOUT_US (45LL * 1000000)
#define STAGE_TIMEOUT_US (180LL * 1000000)
static const char *TAG = "meter_ota_http";

static const char *const production_feeds[] = {
    "https://github.com/marcgriesshaber/CodexUsageDisplay/releases/latest/download",
    "https://github.com/marcgriesshaber/Glancivo/releases/latest/download",
};

/* Exact matches only: custom feeds retain their existing behavior. */
static unsigned production_feed(const char *base)
{
    for (unsigned i = 0; base && i < 2; ++i)
        if (strcmp(base, production_feeds[i]) == 0) return i + 1;
    return 0;
}

typedef struct {
    char url[MAX_URL];
    char location[MAX_URL];
    bool seen_location;
} http_urls_t;

// Returns the origin length, with no userinfo, explicit port, or host suffix accepted.
static size_t https_origin(const char *url)
{
    static const char *const origins[] = {
        "https://github.com", "https://release-assets.githubusercontent.com",
        "https://objects.githubusercontent.com",
    };
    if (strnlen(url, MAX_URL) == MAX_URL) {
        return 0;
    }
    for (const unsigned char *p = (const unsigned char *)url; *p; ++p) {
        if (*p <= ' ' || *p >= 0x7f || *p == '\\' || *p == '#') {
            return 0;
        }
    }
    for (size_t i = 0; i < sizeof(origins) / sizeof(origins[0]); ++i) {
        size_t n = strlen(origins[i]);
        if (strncmp(url, origins[i], n) == 0 && url[n] == '/') {
            return n;
        }
    }
    return 0;
}

static esp_err_t on_http_header(esp_http_client_event_t *event)
{
    if (event->event_id == HTTP_EVENT_ON_HEADER && strcasecmp(event->header_key, "Location") == 0) {
        http_urls_t *urls = event->user_data;
        size_t n = strnlen(event->header_value, sizeof(urls->location));
        if (urls->seen_location || n == sizeof(urls->location)) {
            urls->location[0] = '\0';
        } else {
            memcpy(urls->location, event->header_value, n + 1);
        }
        urls->seen_location = true;
    }
    return ESP_OK;
}

static bool redirect_url(http_urls_t *urls)
{
    if (urls->location[0] == '/' && urls->location[1] != '/') {
        size_t origin = https_origin(urls->url);
        size_t n = strlen(urls->location);
        if (!origin || origin + n >= sizeof(urls->url)) {
            return false;
        }
        memcpy(urls->url + origin, urls->location, n + 1);
    } else {
        strcpy(urls->url, urls->location);
    }
    return https_origin(urls->url) != 0;
}

static int remaining_ms(int64_t deadline)
{
    int64_t us = deadline - esp_timer_get_time();
    return us <= 0 ? 0 : (us >= IO_TIMEOUT_MS * 1000 ? IO_TIMEOUT_MS : (int)((us + 999) / 1000));
}

static esp_err_t http_open(const char *base, const char *asset, int64_t deadline,
                           esp_http_client_handle_t *out, int64_t *length, bool *retry_feed)
{
    size_t origin = base ? https_origin(base) : 0;
    if (!origin || base[strlen(base) - 1] == '/' || strchr(base, '?')) {
        return ESP_ERR_INVALID_ARG;
    }

    http_urls_t *urls = calloc(1, sizeof(*urls));
    if (!urls) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t err = ESP_ERR_INVALID_ARG;
    int n = snprintf(urls->url, sizeof(urls->url), "%s/%s", base, asset);
    if (n < 0 || (size_t)n >= sizeof(urls->url)) {
        goto done;
    }
    unsigned hop = 0;
    bool retried = false;
    for (;;) {
        if (retry_feed) *retry_feed = false;
        int timeout = remaining_ms(deadline);
        if (!timeout) {
            if (retry_feed) *retry_feed = true;
            err = ESP_ERR_TIMEOUT;
            break;
        }
        urls->seen_location = false;
        urls->location[0] = '\0';
        const esp_http_client_config_t config = {
            .url = urls->url,
            .method = HTTP_METHOD_GET,
            .auth_type = HTTP_AUTH_TYPE_NONE,
            .transport_type = HTTP_TRANSPORT_OVER_SSL,
            .crt_bundle_attach = esp_crt_bundle_attach,
            .disable_auto_redirect = true,
            .timeout_ms = timeout,
            // ESP-IDF writes the entire request line, including the signed CDN query, in one buffer.
            .buffer_size_tx = MAX_URL + 256,
            .event_handler = on_http_header,
            .user_data = urls,
        };
        esp_http_client_handle_t client = esp_http_client_init(&config);
        if (!client) {
            err = ESP_ERR_NO_MEM;
            break;
        }
        err = esp_http_client_open(client, 0);
        if (err != ESP_OK && retry_feed) *retry_feed = true;
        int status = -1;
        if (err == ESP_OK) {
            *length = esp_http_client_fetch_headers(client);
            status = esp_http_client_get_status_code(client);
            if (*length == -ESP_ERR_HTTP_EAGAIN || !remaining_ms(deadline)) {
                err = ESP_ERR_TIMEOUT;
            } else if (*length < 0) {
                err = ESP_ERR_HTTP_FETCH_HEADER;
            } else if (status == 200) {
                // Trailers may still invoke the handler; detach before freeing its state.
                esp_http_client_set_event_handler(client, NULL);
                esp_http_client_set_user_data(client, NULL);
                if (retry_feed) *retry_feed = false;
                *out = client;
                break;
            } else if (hop < MAX_REDIRECTS &&
                       (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) &&
                       redirect_url(urls)) {
                esp_http_client_cleanup(client);
                ++hop;
                retried = false;
                continue;
            } else {
                err = ESP_ERR_INVALID_RESPONSE;
                if (status == 404 && retry_feed) *retry_feed = true;
            }
        }
        if (retry_feed && (err == ESP_ERR_TIMEOUT || err == ESP_ERR_HTTP_FETCH_HEADER))
            *retry_feed = true;
        esp_http_client_cleanup(client);
        if (!retried && remaining_ms(deadline) &&
            (err == ESP_ERR_TIMEOUT || err == ESP_ERR_HTTP_FETCH_HEADER)) {
            retried = true;
            continue;
        }
        ESP_LOGW(TAG, "Asset %s failed at hop %u (HTTP %d): %s", asset, hop, status, esp_err_to_name(err));
        break;
    }
done:
    free(urls);
    return err;
}

static esp_err_t http_read(esp_http_client_handle_t client, void *buf, size_t capacity,
                           int64_t deadline, int *received)
{
    int timeout = remaining_ms(deadline);
    if (!timeout) {
        return ESP_ERR_TIMEOUT;
    }
    esp_http_client_set_timeout_ms(client, timeout);
    *received = esp_http_client_read(client, buf, (int)capacity);
    if (*received == -ESP_ERR_HTTP_EAGAIN || !remaining_ms(deadline)) {
        return ESP_ERR_TIMEOUT;
    }
    return *received >= 0 ? ESP_OK : ESP_ERR_INVALID_RESPONSE;
}

static esp_err_t fetch_small(const char *base, const char *asset, void *buf, size_t limit,
                             int64_t deadline, int *size, bool *retry_feed)
{
    esp_http_client_handle_t client;
    int64_t length;
    esp_err_t err = http_open(base, asset, deadline, &client, &length, retry_feed);
    if (err != ESP_OK) {
        return err;
    }
    if (length > (int64_t)limit) {
        err = ESP_ERR_INVALID_SIZE;
    } else {
        *size = 0;
        do {
            int n;
            err = http_read(client, (uint8_t *)buf + *size, limit + 1 - *size, deadline, &n);
            if (err != ESP_OK) {
                *retry_feed = true;
                break;
            }
            if (n == 0) break;
            *size += n;
        } while (*size <= (int)limit && !esp_http_client_is_complete_data_received(client));
        if (err == ESP_OK && (*size <= 0 || *size > (int)limit ||
                             (length > 0 && *size != length) ||
                             !esp_http_client_is_complete_data_received(client))) {
            err = ESP_ERR_INVALID_SIZE;
        }
    }
    esp_http_client_cleanup(client);
    return err;
}

static bool digit(char c)
{
    return c >= '0' && c <= '9';
}

// Match the signer: three decimal components, each at most six digits, no leading zero.
static bool stable_version(const char *s, uint32_t *order)
{
    for (size_t i = 0; i < 3; ++i) {
        if (!digit(*s) || (*s == '0' && digit(s[1]))) {
            return false;
        }
        size_t n = 0;
        order[i] = 0;
        while (digit(*s) && ++n <= 6) {
            order[i] = order[i] * 10 + (*s++ - '0');
        }
        if (*s != (i == 2 ? '\0' : '.')) {
            return false;
        }
        ++s;
    }
    return true;
}

static bool newer(const uint32_t *candidate, const uint32_t *current)
{
    for (size_t i = 0; i < 3; ++i) {
        if (candidate[i] != current[i]) {
            return candidate[i] > current[i];
        }
    }
    return false;
}

static bool verify_signature(const uint8_t *data, size_t size, const uint8_t *sig, size_t sig_size,
                             const char *pem)
{
    uint8_t digest[32];
    mbedtls_pk_context key;
    mbedtls_pk_init(&key);
    bool valid = false;
    if (mbedtls_pk_parse_public_key(&key, (const uint8_t *)pem, strlen(pem) + 1) == 0) {
        const mbedtls_ecp_keypair *ec = mbedtls_pk_ec(key);
        valid = ec && mbedtls_ecp_keypair_get_group_id(ec) == MBEDTLS_ECP_DP_SECP256R1 &&
                mbedtls_pk_can_do(&key, MBEDTLS_PK_ECDSA) &&
                mbedtls_sha256(data, size, digest, 0) == 0 &&
                mbedtls_pk_verify(&key, MBEDTLS_MD_SHA256, digest, sizeof(digest), sig, sig_size) == 0;
    }
    mbedtls_pk_free(&key);
    return valid;
}

// Keep cJSON on the flat ASCII grammar the signer emits; numbers must be exact integers.
static bool manifest_grammar(const char *data, size_t size)
{
    bool in_string = false;
    unsigned braces = 0;
    for (size_t i = 0; i < size; ++i) {
        unsigned char c = data[i];
        if (c == '"') {
            in_string = !in_string;
        } else if (in_string) {
            if (c < ' ' || c >= 0x7f || c == '\\') {
                return false;
            }
        } else if (digit((char)c)) {
            size_t start = i;
            while (i + 1 < size && digit(data[i + 1])) {
                ++i;
            }
            if (i - start >= 7 || (i != start && c == '0')) {
                return false;
            }
        } else if (c == '{' || c == '}') {
            if (++braces > 2) {
                return false;
            }
        } else if (!c || !strchr(" ,:\t\n\r", c)) {
            return false;
        }
    }
    return !in_string && braces == 2;
}

static bool json_string_is(const cJSON *field, const char *expected)
{
    return cJSON_IsString(field) && strcmp(field->valuestring, expected) == 0;
}

static int hex_digit(char c)
{
    return digit(c) ? c - '0' : (c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1);
}

static esp_err_t parse_manifest(const char *data, size_t size, const uint32_t *current,
                                meter_ota_offer_t *offer)
{
    if (!manifest_grammar(data, size)) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    cJSON *root = cJSON_ParseWithLengthOpts(data, size + 1, NULL, true);
    esp_err_t err = ESP_ERR_INVALID_RESPONSE;
    if (!cJSON_IsObject(root) || cJSON_GetArraySize(root) != 7) {
        goto done;
    }
    const cJSON *schema = cJSON_GetObjectItemCaseSensitive(root, "schema");
    const cJSON *board = cJSON_GetObjectItemCaseSensitive(root, "board");
    const cJSON *layout = cJSON_GetObjectItemCaseSensitive(root, "layout");
    const cJSON *version = cJSON_GetObjectItemCaseSensitive(root, "version");
    const cJSON *image = cJSON_GetObjectItemCaseSensitive(root, "image");
    const cJSON *length = cJSON_GetObjectItemCaseSensitive(root, "size");
    const cJSON *hash = cJSON_GetObjectItemCaseSensitive(root, "sha256");
    uint32_t candidate[3];
    if (!cJSON_IsNumber(schema) || schema->valueint != 2 || !json_string_is(board, BOARD) ||
        !json_string_is(layout, LAYOUT) ||
        !json_string_is(image, IMAGE) || !cJSON_IsString(version) ||
        !stable_version(version->valuestring, candidate) || !cJSON_IsNumber(length) ||
        length->valueint < (int)MIN_IMAGE || length->valueint >= (int)MAX_IMAGE ||
        !cJSON_IsString(hash) || strlen(hash->valuestring) != 2 * sizeof(offer->sha256)) {
        goto done;
    }
    for (size_t i = 0; i < sizeof(offer->sha256); ++i) {
        int hi = hex_digit(hash->valuestring[2 * i]);
        int lo = hex_digit(hash->valuestring[2 * i + 1]);
        if (hi < 0 || lo < 0) {
            goto done;
        }
        offer->sha256[i] = (uint8_t)(hi * 16 + lo);
    }
    if (!newer(candidate, current)) {
        err = ESP_ERR_NOT_FOUND;
        goto done;
    }
    strcpy(offer->version, version->valuestring);
    offer->size = (size_t)length->valueint;
    err = ESP_OK;
done:
    cJSON_Delete(root);
    return err;
}

static esp_err_t target_partition(size_t size, const esp_partition_t **target)
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    const esp_partition_t *boot = esp_ota_get_boot_partition();
    const esp_partition_t *slot = running ? esp_ota_get_next_update_partition(running) : NULL;
    if (!slot || !boot || slot->address == running->address) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    // Do not overwrite a completed update that is already selected for next boot.
    if (slot->address == boot->address) {
        return ESP_ERR_INVALID_STATE;
    }
    if (size < MIN_IMAGE || size >= MAX_IMAGE || size > slot->size) {
        return ESP_ERR_INVALID_SIZE;
    }
    *target = slot;
    return ESP_OK;
}

static esp_err_t check_feed(const char *base_url, const char *public_key_pem,
                            const char *current_version, meter_ota_offer_t *offer,
                            bool *retry_feed)
{
    if (!offer || !public_key_pem || !*public_key_pem || !current_version) {
        return ESP_ERR_INVALID_ARG;
    }
    *offer = (meter_ota_offer_t){0};
    uint32_t current[3];
    if (!stable_version(current_version, current)) {
        return ESP_ERR_NOT_SUPPORTED;
    }

    int64_t deadline = esp_timer_get_time() + CHECK_TIMEOUT_US;
    char manifest[MAX_MANIFEST + 1];
    uint8_t sig[MAX_SIGNATURE + 1];
    int manifest_size, sig_size;
    esp_err_t err = fetch_small(base_url, "ota-manifest.json", manifest, MAX_MANIFEST, deadline,
                                &manifest_size, retry_feed);
    if (err != ESP_OK) {
        return err;
    }
    err = fetch_small(base_url, "ota-manifest.sig", sig, MAX_SIGNATURE, deadline, &sig_size, retry_feed);
    if (err != ESP_OK) {
        return err;
    }
    if (!verify_signature((const uint8_t *)manifest, manifest_size, sig, sig_size, public_key_pem)) {
        return ESP_ERR_INVALID_CRC;
    }
    manifest[manifest_size] = '\0';
    meter_ota_offer_t checked = {0};
    err = parse_manifest(manifest, manifest_size, current, &checked);
    if (err == ESP_OK) {
        const esp_partition_t *slot;
        err = target_partition(checked.size, &slot);
        if (err == ESP_OK) {
            *offer = checked;
        }
    }
    return err;
}

esp_err_t meter_ota_check(const char *base_url, const char *public_key_pem,
                          const char *current_version, meter_ota_offer_t *offer)
{
    unsigned feed = production_feed(base_url);
    bool retry_feed = false;
    esp_err_t err = check_feed(base_url, public_key_pem, current_version, offer, &retry_feed);
    if (err != ESP_OK && feed && retry_feed) {
        feed = 3 - feed;
        retry_feed = false;
        err = check_feed(production_feeds[feed - 1], public_key_pem, current_version,
                         offer, &retry_feed);
    }
    if (err == ESP_OK) offer->production_feed = feed;
    return err;
}

static esp_err_t stage(const char *base_url, const meter_ota_offer_t *offer)
{
    meter_ota_progress_reset(METER_OTA_CONNECTING);
    uint32_t candidate[3], current[3];
    if (!offer || !memchr(offer->version, '\0', sizeof(offer->version)) ||
        !stable_version(offer->version, candidate)) {
        return ESP_ERR_INVALID_ARG;
    }
    const esp_app_desc_t *running = esp_app_get_description();
    if (!memchr(running->version, '\0', sizeof(running->version)) ||
        !stable_version(running->version, current)) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (!newer(candidate, current)) {
        return ESP_ERR_NOT_FOUND;
    }
    const esp_partition_t *slot;
    esp_err_t err = target_partition(offer->size, &slot);
    if (err != ESP_OK) {
        return err;
    }

    portENTER_CRITICAL(&progress_lock);
    progress.total = (uint32_t)offer->size;
    memcpy(progress.version, offer->version, sizeof(progress.version));
    portEXIT_CRITICAL(&progress_lock);

    int64_t deadline = esp_timer_get_time() + STAGE_TIMEOUT_US;
    esp_http_client_handle_t client;
    int64_t length;
    err = http_open(base_url, IMAGE, deadline, &client, &length, NULL);
    if (err != ESP_OK) {
        return err;
    }
    esp_ota_handle_t update;
    bool begun = false;
    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha);
    if (length > 0 && length != (int64_t)offer->size) {
        err = ESP_ERR_INVALID_SIZE;
        goto done;
    }
    if (mbedtls_sha256_starts(&sha, 0) != 0) {
        err = ESP_FAIL;
        goto done;
    }
    err = esp_ota_begin(slot, OTA_WITH_SEQUENTIAL_WRITES, &update);
    if (err != ESP_OK) {
        goto done;
    }
    begun = true;

    uint8_t buf[1024];
    size_t left = offer->size;
    int n;
    while (left) {
        err = http_read(client, buf, left < sizeof(buf) ? left : sizeof(buf), deadline, &n);
        if (err != ESP_OK) {
            goto done;
        }
        if (!n) {
            err = ESP_ERR_INVALID_SIZE;
            goto done;
        }
        if (mbedtls_sha256_update(&sha, buf, (size_t)n) != 0) {
            err = ESP_FAIL;
            goto done;
        }
        err = esp_ota_write(update, buf, (size_t)n);
        if (err != ESP_OK) {
            goto done;
        }
        left -= (size_t)n;
        progress_written((uint32_t)(offer->size - left));
    }
    progress_phase(METER_OTA_VERIFYING);
    err = http_read(client, buf, 1, deadline, &n);
    if (err != ESP_OK) {
        goto done;
    }
    if (n != 0 || !esp_http_client_is_complete_data_received(client)) {
        err = ESP_ERR_INVALID_SIZE;
        goto done;
    }
    // Let the LVGL timer paint the verification phase outside the network deadline.
    vTaskDelay(pdMS_TO_TICKS(180));
    uint8_t digest[sizeof(offer->sha256)];
    if (mbedtls_sha256_finish(&sha, digest) != 0 || memcmp(digest, offer->sha256, sizeof(digest)) != 0) {
        err = ESP_ERR_INVALID_CRC;
        goto done;
    }
    esp_app_desc_t desc;
    err = esp_ota_get_partition_description(slot, &desc);
    if (err != ESP_OK) {
        goto done;
    }
    if (strncmp(desc.version, offer->version, sizeof(desc.version)) != 0 ||
        strncmp(desc.project_name, PROJECT, sizeof(desc.project_name)) != 0) {
        err = ESP_ERR_OTA_VALIDATE_FAILED;
        goto done;
    }
    err = esp_ota_end(update);
    begun = false;  // esp_ota_end consumes the handle even when validation fails.
    if (err == ESP_OK) {
        err = esp_ota_set_boot_partition(slot);
        if (err == ESP_OK) progress_phase(METER_OTA_RESTARTING);
    }
done:
    if (begun) {
        esp_ota_abort(update);
    }
    mbedtls_sha256_free(&sha);
    esp_http_client_cleanup(client);
    return err;
}

esp_err_t meter_ota_stage(const char *base_url, const meter_ota_offer_t *offer)
{
    if (offer && offer->production_feed) {
        if (!production_feed(base_url) || offer->production_feed > 2)
            return ESP_ERR_INVALID_ARG;
        base_url = production_feeds[offer->production_feed - 1];
    }
    esp_err_t err = stage(base_url, offer);
    if (err != ESP_OK) meter_ota_progress_reset(METER_OTA_NONE);
    return err;
}
