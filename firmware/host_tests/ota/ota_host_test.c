#include <assert.h>
#include "meter_ota_core.c"

static char manifest_fixture[1025], signature_fixture[73], pem_fixture[256], image_fixture[4096];
static char flash_fixture[4096];
static size_t manifest_n, signature_n, image_n, written;
static unsigned gets, begins, aborts, ends, selects;
static int mode, redirects;
static bool boot_selected;
static const char *failed_base, *failed_asset;
static int feed_failure; /* 404/403/500, -1 open failure, or -2 read failure. */
static unsigned old_gets, new_gets;
static char last_url[2048];
static const char *base = "https://github.com/owner/repo/releases/latest/download";
static esp_app_desc_t running = {.version = "1.9.9"};
static esp_partition_t running_slot = {.address = 1, .size = MAX_IMAGE};
static esp_partition_t target_slot = {.address = 2, .size = MAX_IMAGE};
struct http { const char *data; size_t size, offset; bool unknown_length; int status; const char *location; esp_http_client_config_t cfg; };

static int64_t clock_us;
int64_t esp_timer_get_time(void) { return clock_us; }
esp_err_t esp_crt_bundle_attach(void *p) { (void)p; return ESP_OK; }
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *cfg)
{
    assert(cfg->disable_auto_redirect && cfg->crt_bundle_attach == esp_crt_bundle_attach &&
           cfg->transport_type == HTTP_TRANSPORT_OVER_SSL && cfg->auth_type == HTTP_AUTH_TYPE_NONE);
    assert((size_t)cfg->buffer_size_tx > strlen(cfg->url) + sizeof("GET  HTTP/1.1\r\n"));
    struct http *h = calloc(1, sizeof(*h));
    assert(h);
    h->cfg = *cfg;
    ++gets;
    snprintf(last_url, sizeof(last_url), "%s", cfg->url);
    if (strstr(cfg->url, "/CodexUsageDisplay/")) ++old_gets;
    if (strstr(cfg->url, "/Glancivo/")) ++new_gets;
    h->status = 200;
    const char *url = cfg->url;
    const char *name = strrchr(url, '/') + 1;
    char asset[64];
    assert(snprintf(asset, sizeof(asset), "%.*s", (int)strcspn(name, "?"), name) < (int)sizeof(asset));
    if (mode == 1 || mode == 2 || (mode == 3 && strstr(url, "/latest/")) ||
        (mode == 3 && strstr(url, "/download/v1/"))) {
        h->status = 302;
        ++redirects;
        if (mode == 1) h->location = "http://github.com/asset";
        if (mode == 2) h->location = "https://github.com/loop";
        if (mode == 3) {
            static char location[1024];
            if (strstr(url, "/latest/")) snprintf(location, sizeof(location), "/owner/repo/releases/download/v1/%s", asset);
            else snprintf(location, sizeof(location), "https://release-assets.githubusercontent.com/asset/%s?sig=%0900d", asset, 0);
            h->location = location;
        }
    } else if (!strcmp(asset, "ota-manifest.json")) {
        h->data = manifest_fixture;
        h->size = mode == 4 ? MAX_MANIFEST + 1 : manifest_n;
    } else if (!strcmp(asset, "ota-manifest.sig")) {
        h->data = signature_fixture;
        h->size = signature_n;
    } else {
        assert(!strcmp(asset, IMAGE));
        h->data = image_fixture;
        h->size = mode == 6 ? image_n - 1 : (mode == 7 ? image_n + 1 : image_n);
        h->unknown_length = mode == 6 || mode == 7;
    }
    if (failed_base && strncmp(url, failed_base, strlen(failed_base)) == 0 &&
        (!failed_asset || !strcmp(asset, failed_asset)))
        h->status = feed_failure;
    return h;
}
esp_err_t esp_http_client_open(esp_http_client_handle_t h, int n) { assert(n == 0); return h->status == -1 ? ESP_FAIL : ESP_OK; }
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t h) { free(h); return ESP_OK; }
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t h)
{
    if (mode == 15 || (mode == 14 && gets == 1)) return -ESP_ERR_HTTP_EAGAIN;
    if (h->location) {
        esp_http_client_event_t evt = {HTTP_EVENT_ON_HEADER, "Location", (char *)h->location, h->cfg.user_data};
        h->cfg.event_handler(&evt);
    }
    return h->unknown_length ? 0 : (int64_t)h->size;
}
int esp_http_client_get_status_code(esp_http_client_handle_t h) { return h->status == -2 ? 200 : h->status; }
esp_err_t esp_http_client_set_event_handler(esp_http_client_handle_t h, http_event_handle_cb cb) { h->cfg.event_handler = cb; return ESP_OK; }
esp_err_t esp_http_client_set_user_data(esp_http_client_handle_t h, void *p) { h->cfg.user_data = p; return ESP_OK; }
esp_err_t esp_http_client_set_timeout_ms(esp_http_client_handle_t h, int ms) { (void)h; assert(ms > 0); return ESP_OK; }
int esp_http_client_read(esp_http_client_handle_t h, char *buf, int len)
{
    if (h->status == -2) return -1;
    if (mode == 8 && h->offset >= 1024) return -ESP_ERR_HTTP_EAGAIN;
    size_t n = h->size - h->offset;
    if (mode == 12 && n > 7) n = 7;
    if (mode == 13 && h->offset > 0) return 0;
    if (mode == 13 && n > 7) n = 7;
    if (n > (size_t)len) n = (size_t)len;
    memcpy(buf, h->data + h->offset, n);
    h->offset += n;
    return (int)n;
}
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t h) { return h->offset == h->size; }
const esp_app_desc_t *esp_app_get_description(void) { return &running; }
const esp_partition_t *esp_ota_get_running_partition(void) { return &running_slot; }
const esp_partition_t *esp_ota_get_boot_partition(void) { return boot_selected ? &target_slot : &running_slot; }
const esp_partition_t *esp_ota_get_next_update_partition(const esp_partition_t *p) { assert(p == &running_slot); return &target_slot; }
esp_err_t esp_ota_begin(const esp_partition_t *p, size_t size, esp_ota_handle_t *h) { assert(p == &target_slot && size == OTA_WITH_SEQUENTIAL_WRITES); ++begins; written = 0; *h = 1; return ESP_OK; }
esp_err_t esp_ota_write(esp_ota_handle_t h, const void *p, size_t n) {
    meter_ota_progress_t snapshot = meter_ota_progress();
    assert(snapshot.written == written && snapshot.total == image_n);
    assert(snapshot.phase == (written ? METER_OTA_WRITING : METER_OTA_CONNECTING));
    assert(!strcmp(snapshot.version, "1.10.0"));
    assert(h == 1 && written + n <= sizeof(flash_fixture));
    if (mode == 16) return ESP_FAIL;
    memcpy(flash_fixture + written, p, n); written += n;
    clock_us += 300000;
    return ESP_OK;
}
esp_err_t esp_ota_get_partition_description(const esp_partition_t *p, esp_app_desc_t *d)
{
    assert(p == &target_slot && written >= MIN_IMAGE && sizeof(*d) == 256);
    memcpy(d, flash_fixture + 32, sizeof(*d));
    if (mode == 9) strcpy(d->project_name, "unexpected");
    if (mode == 10) strcpy(d->version, "3.0.2");
    return ESP_OK;
}
esp_err_t esp_ota_abort(esp_ota_handle_t h) { assert(h == 1); ++aborts; return ESP_OK; }
esp_err_t esp_ota_end(esp_ota_handle_t h) { assert(h == 1); assert(meter_ota_progress().phase == METER_OTA_VERIFYING); ++ends; return mode == 11 ? ESP_ERR_OTA_VALIDATE_FAILED : ESP_OK; }
esp_err_t esp_ota_set_boot_partition(const esp_partition_t *p) { assert(p == &target_slot && !boot_selected); assert(meter_ota_progress().phase == METER_OTA_VERIFYING);
    if (mode == 17) return ESP_FAIL;
    ++selects; boot_selected = true; return ESP_OK; }

static size_t load(const char *file, char *buf, size_t max) { FILE *f = fopen(file, "rb"); assert(f); size_t n = fread(buf, 1, max, f); assert(n > 0 && n < max); fclose(f); return n; }
#define TEST(expr) do { assert(expr); printf("PASS: %s\n", #expr); } while (0)
int main(void)
{
    meter_ota_progress_reset(METER_OTA_NONE);
    assert(meter_ota_progress().phase == METER_OTA_NONE);
    progress_written(1024);
    assert(!meter_ota_progress().bytes_per_sec);
    clock_us += 100000;
    progress_written(2048);
    assert(!meter_ota_progress().bytes_per_sec);
    clock_us += 400000;
    progress_written(4096);
    assert(meter_ota_progress().bytes_per_sec == 6144);
    clock_us += 2000000;
    assert(!meter_ota_progress().bytes_per_sec);
    progress_written(5120);
    assert(!meter_ota_progress().bytes_per_sec);
    meter_ota_progress_reset(METER_OTA_CONNECTING);
    assert(!meter_ota_progress().written && !meter_ota_progress().total);
    manifest_n = load("fixtures/ota-manifest.json", manifest_fixture, sizeof(manifest_fixture));
    signature_n = load("fixtures/ota-manifest.sig", signature_fixture, sizeof(signature_fixture));
    image_n = load("fixtures/" IMAGE, image_fixture, sizeof(image_fixture));
    load("public.pem", pem_fixture, sizeof(pem_fixture));
    meter_ota_offer_t offer;
    TEST(meter_ota_check(base, pem_fixture, "1.9.9-preview", &offer) == ESP_ERR_NOT_SUPPORTED && gets == 0);
    TEST(meter_ota_check("https://github.com.evil.invalid/asset", pem_fixture, "1.9.9", &offer) == ESP_ERR_INVALID_ARG && gets == 0);
    TEST(meter_ota_check("https://github.com@evil.invalid/asset", pem_fixture, "1.9.9", &offer) == ESP_ERR_INVALID_ARG && gets == 0);
    mode = 1;
    TEST(meter_ota_check(base, pem_fixture, "1.9.9", &offer) == ESP_ERR_INVALID_RESPONSE && gets == 1);
    mode = 2; gets = 0;
    TEST(meter_ota_check(base, pem_fixture, "1.9.9", &offer) == ESP_ERR_INVALID_RESPONSE && gets == MAX_REDIRECTS + 1);
    mode = 4;
    TEST(meter_ota_check(base, pem_fixture, "1.9.9", &offer) == ESP_ERR_INVALID_SIZE);
    mode = 12;
    TEST(meter_ota_check(base, pem_fixture, "1.9.9", &offer) == ESP_OK);
    mode = 13;
    TEST(meter_ota_check(base, pem_fixture, "1.9.9", &offer) == ESP_ERR_INVALID_SIZE);
    mode = 14; gets = 0;
    TEST(meter_ota_check(base, pem_fixture, "1.9.9", &offer) == ESP_OK && gets == 3);
    mode = 15; gets = 0;
    TEST(meter_ota_check(base, pem_fixture, "1.9.9", &offer) == ESP_ERR_TIMEOUT && gets == 2);
    mode = 0;
    manifest_fixture[0] ^= 1;
    TEST(meter_ota_check(base, pem_fixture, "1.9.9", &offer) == ESP_ERR_INVALID_CRC);
    manifest_fixture[0] ^= 1;
    TEST(meter_ota_check(base, pem_fixture, "1.10.0", &offer) == ESP_ERR_NOT_FOUND);
    TEST(meter_ota_check(base, pem_fixture, "1.11.0", &offer) == ESP_ERR_NOT_FOUND);
    char *condition = strstr(manifest_fixture, BOARD);
    uint32_t cur[] = {1, 9, 9};
    assert(condition);
    *condition ^= 1;
    TEST(parse_manifest(manifest_fixture, manifest_n, cur, &offer) == ESP_ERR_INVALID_RESPONSE);
    *condition ^= 1;
    mode = 3; gets = redirects = 0;
    TEST(meter_ota_check(base, pem_fixture, "1.9.9", &offer) == ESP_OK && gets == 6 && redirects == 4 && !strcmp(offer.version, "1.10.0") && offer.size == image_n);
    mode = 6;
    TEST(meter_ota_stage(base, &offer) == ESP_ERR_INVALID_SIZE && begins == 1 && aborts == 1 && ends == 0 && selects == 0);
    mode = 7;
    TEST(meter_ota_stage(base, &offer) == ESP_ERR_INVALID_SIZE && begins == 2 && aborts == 2 && ends == 0 && selects == 0);
    mode = 8;
    TEST(meter_ota_stage(base, &offer) == ESP_ERR_TIMEOUT && begins == 3 && aborts == 3 && ends == 0 && selects == 0);
    mode = 0; image_fixture[1024] ^= 1;
    TEST(meter_ota_stage(base, &offer) == ESP_ERR_INVALID_CRC && begins == 4 && aborts == 4 && ends == 0 && selects == 0);
    image_fixture[1024] ^= 1;
    mode = 9;
    TEST(meter_ota_stage(base, &offer) == ESP_ERR_OTA_VALIDATE_FAILED && begins == 5 && aborts == 5 && ends == 0 && selects == 0);
    mode = 10;
    TEST(meter_ota_stage(base, &offer) == ESP_ERR_OTA_VALIDATE_FAILED && begins == 6 && aborts == 6 && ends == 0 && selects == 0);
    mode = 11;
    TEST(meter_ota_stage(base, &offer) == ESP_ERR_OTA_VALIDATE_FAILED && begins == 7 && aborts == 6 && ends == 1 && selects == 0);
    mode = 16;
    TEST(meter_ota_stage(base, &offer) == ESP_FAIL);
    assert(meter_ota_progress().phase == METER_OTA_NONE && !meter_ota_progress().written);
    mode = 17;
    TEST(meter_ota_stage(base, &offer) == ESP_FAIL && !boot_selected);
    assert(meter_ota_progress().phase == METER_OTA_NONE);
    mode = 3;
    TEST(meter_ota_stage(base, &offer) == ESP_OK && begins == 10 && aborts == 7 && ends == 3 && selects == 1 && written == image_n);
    assert(meter_ota_progress().phase == METER_OTA_RESTARTING);
    assert(meter_ota_progress().written == image_n && !meter_ota_progress().bytes_per_sec);
    TEST(meter_ota_stage(base, &offer) == ESP_ERR_INVALID_STATE && begins == 10 && selects == 1);
    /* Exercise real signed checks and staging in both migration directions. */
    boot_selected = false;
    mode = 0;
    for (unsigned first = 0; first < 2; ++first) {
        const char *configured = production_feeds[first];
        const char *alternate = production_feeds[1 - first];
        for (unsigned failure = 0; failure < 4; ++failure) {
            failed_base = configured;
            failed_asset = failure == 2 ? "ota-manifest.sig" : NULL;
            feed_failure = failure == 1 ? -1 : (failure == 3 ? -2 : 404);
            old_gets = new_gets = 0;
            TEST(meter_ota_check(configured, pem_fixture, "1.9.9", &offer) == ESP_OK);
            assert(old_gets && new_gets && offer.production_feed == 2 - first);
            meter_ota_offer_t cached = offer;
            /* Even after the configured feed recovers, use the cached selection. */
            failed_base = NULL;
            old_gets = new_gets = 0;
            TEST(meter_ota_stage(configured, &cached) == ESP_OK);
            assert(strncmp(last_url, alternate, strlen(alternate)) == 0);
            assert(old_gets + new_gets == 1);
            boot_selected = false;
            /* Staging never switches feeds, even for an HTTP 404. */
            failed_base = alternate;
            feed_failure = 404;
            failed_asset = NULL;
            old_gets = new_gets = 0;
            TEST(meter_ota_stage(configured, &cached) == ESP_ERR_INVALID_RESPONSE);
            assert(old_gets + new_gets == 1 && !boot_selected);
        }
        failed_base = NULL;
        old_gets = new_gets = 0;
        TEST(meter_ota_check(configured, pem_fixture, "1.9.9", &offer) == ESP_OK);
        assert(offer.production_feed == first + 1 && old_gets + new_gets == 2);
        for (int status = 403; status <= 500; status += 97) {
            failed_base = configured;
            feed_failure = status;
            old_gets = new_gets = 0;
            TEST(meter_ota_check(configured, pem_fixture, "1.9.9", &offer) == ESP_ERR_INVALID_RESPONSE);
            assert(old_gets + new_gets == 1 && !offer.size);
        }
        failed_base = NULL;
        manifest_fixture[0] ^= 1;
        old_gets = new_gets = 0;
        TEST(meter_ota_check(configured, pem_fixture, "1.9.9", &offer) == ESP_ERR_INVALID_CRC);
        assert(old_gets + new_gets == 2 && !offer.size);
        /* A fallback response still has to pass the same signature trust. */
        failed_base = configured;
        feed_failure = 404;
        old_gets = new_gets = 0;
        TEST(meter_ota_check(configured, pem_fixture, "1.9.9", &offer) == ESP_ERR_INVALID_CRC);
        assert(old_gets + new_gets == 3 && !offer.size && !offer.production_feed);
        failed_base = NULL;
        manifest_fixture[0] ^= 1;
        old_gets = new_gets = 0;
        TEST(meter_ota_check(configured, pem_fixture, "1.10.0", &offer) == ESP_ERR_NOT_FOUND);
        assert(old_gets + new_gets == 2 && !offer.size);
        mode = 4;
        old_gets = new_gets = 0;
        TEST(meter_ota_check(configured, pem_fixture, "1.9.9", &offer) == ESP_ERR_INVALID_SIZE);
        assert(old_gets + new_gets == 1 && !offer.size);
        mode = 0;
    }
    /* Both feeds failing cannot leave a previous offer installable. */
    mode = 15; gets = old_gets = new_gets = 0;
    TEST(meter_ota_check(production_feeds[0], pem_fixture, "1.9.9", &offer) == ESP_ERR_TIMEOUT);
    assert(old_gets == 2 && new_gets == 2 && !offer.size && !offer.production_feed);
    mode = 0; failed_base = base; feed_failure = 404;
    gets = old_gets = new_gets = 0;
    TEST(meter_ota_check(base, pem_fixture, "1.9.9", &offer) == ESP_ERR_INVALID_RESPONSE);
    assert(gets == 1 && !old_gets && !new_gets);
    /* Similar-looking production URLs remain custom feeds. */
    const char *custom = "https://github.com/marcgriesshaber/Glancivo/releases/download/v1";
    failed_base = custom; gets = old_gets = new_gets = 0;
    TEST(meter_ota_check(custom, pem_fixture, "1.9.9", &offer) == ESP_ERR_INVALID_RESPONSE);
    assert(gets == 1 && !old_gets && new_gets == 1);
    failed_base = NULL;
    manifest_n = load("protected/ota-manifest.json", manifest_fixture, sizeof(manifest_fixture));
    signature_n = load("protected/ota-manifest.sig", signature_fixture, sizeof(signature_fixture));
    mode = 0;
    TEST(meter_ota_check(base, pem_fixture, "1.9.9", &offer) == ESP_ERR_INVALID_RESPONSE);
    for (unsigned first = 0; first < 2; ++first) {
        old_gets = new_gets = 0;
        TEST(meter_ota_check(production_feeds[first], pem_fixture, "1.9.9", &offer) == ESP_ERR_INVALID_RESPONSE);
        assert(old_gets + new_gets == 2 && !offer.size && !offer.production_feed);
    }
    return 0;
}
