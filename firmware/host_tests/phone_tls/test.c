#define _GNU_SOURCE
#include "host.h"
#include "meter_phone_tls.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include "mbedtls/platform_util.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
/* Independent stores model two physical boards; no crypto or time stubs. */
static unsigned board;
static struct { unsigned char data[8192]; size_t size; } stores[2];
static unsigned writes, commits;
void esp_fill_random(void *out, size_t n)
{
    unsigned char *p = out;
    while (n) {
        ssize_t got = getrandom(p, n, 0);
        if (got < 0 && errno == EINTR) continue;
        CHECK(got > 0);
        p += got; n -= (size_t)got;
    }
}
esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t *ap) { (void)ap; return ESP_OK; }
esp_err_t nvs_open(const char *ns, int mode, nvs_handle_t *h)
{ CHECK(!strcmp(ns, "meter")); (void)mode; *h = board; return ESP_OK; }
static void record_key(const char *key) { CHECK(!strcmp(key, "phone_tls_v1")); }
esp_err_t nvs_get_blob(nvs_handle_t h, const char *key, void *out, size_t *n)
{
    record_key(key); CHECK(h < 2);
    if (!stores[h].size) return ESP_ERR_NVS_NOT_FOUND;
    CHECK(*n >= stores[h].size);
    *n = stores[h].size; memcpy(out, stores[h].data, *n); return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t h, const char *key, const void *in, size_t n)
{
    record_key(key); CHECK(h < 2 && n <= sizeof(stores[h].data));
    memcpy(stores[h].data, in, n); stores[h].size = n; ++writes; return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t h) { CHECK(h < 2); ++commits; return ESP_OK; }
esp_err_t nvs_erase_key(nvs_handle_t h, const char *key)
{
    record_key(key); CHECK(h < 2);
    if (!stores[h].size) return ESP_ERR_NVS_NOT_FOUND;
    mbedtls_platform_zeroize(stores[h].data, sizeof(stores[h].data));
    stores[h].size = 0; return ESP_OK;
}
void nvs_close(nvs_handle_t h) { CHECK(h < 2); }

typedef struct { char cert[METER_PHONE_TLS_CERT_SIZE], key[METER_PHONE_TLS_KEY_SIZE], ca[METER_PHONE_TLS_CERT_SIZE]; } identity;
static void load(identity *id, const char *ip)
{
    CHECK(meter_phone_tls_load(ip, id->cert, sizeof(id->cert), id->key, sizeof(id->key)));
    CHECK(meter_phone_tls_export_ca(id->ca, sizeof(id->ca)));
}
static void save(const char *prefix, const identity *id)
{
    const char *values[] = {id->cert, id->key, id->ca};
    const char *suffix[] = {"leaf", "key", "ca"};
    for (unsigned i = 0; i < 3; ++i) {
        char path[80]; CHECK(snprintf(path, sizeof(path), "%s-%s.pem", prefix, suffix[i]) > 0);
        FILE *f = fopen(path, "wx"); CHECK(f);
        CHECK(fwrite(values[i], 1, strlen(values[i]), f) == strlen(values[i])); CHECK(!fclose(f));
    }
}
static void different(const identity *a, const identity *b)
{ CHECK(strcmp(a->cert, b->cert)); CHECK(strcmp(a->key, b->key)); CHECK(strcmp(a->ca, b->ca)); }
int main(void)
{
    identity first, again, moved, other, reset;
    CHECK(!meter_phone_tls_export_ca(first.ca, sizeof(first.ca)));
    load(&first, "192.0.2.10"); CHECK(writes == 1 && commits == 1); save("first", &first);
    load(&again, "192.0.2.10"); CHECK(!memcmp(&first, &again, sizeof(first)));
    CHECK(writes == 1 && commits == 1);
    load(&moved, "192.0.2.11"); different(&first, &moved); save("moved", &moved);
    CHECK(writes == 2 && commits == 2);
    board = 1; load(&other, "192.0.2.10"); different(&first, &other); save("other", &other);
    board = 0; load(&again, "192.0.2.11"); CHECK(!memcmp(&moved, &again, sizeof(moved)));
    CHECK(meter_phone_tls_clear()); CHECK(stores[0].size == 0);
    memset(again.ca, 'x', sizeof(again.ca));
    CHECK(!meter_phone_tls_export_ca(again.ca, sizeof(again.ca)));
    for (size_t i = 0; i < sizeof(again.ca); ++i) CHECK(again.ca[i] == 0);
    CHECK(meter_phone_tls_clear()); /* idempotent reset */
    load(&reset, "192.0.2.11"); different(&moved, &reset); save("reset", &reset);
    board = 1; load(&again, "192.0.2.10"); CHECK(!memcmp(&other, &again, sizeof(other)));
    mbedtls_platform_zeroize(&first, sizeof(first)); mbedtls_platform_zeroize(&again, sizeof(again));
    mbedtls_platform_zeroize(&moved, sizeof(moved)); mbedtls_platform_zeroize(&other, sizeof(other));
    mbedtls_platform_zeroize(&reset, sizeof(reset)); mbedtls_platform_zeroize(stores, sizeof(stores));
    puts("PASS issuance, USB CA export, reuse, IP turnover, distinct boards, factory reset");
}
