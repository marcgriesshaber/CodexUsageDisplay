#include "meter_phone_trust.h"
#include <string.h>
#include <time.h>
#include <sys/lock.h>
#include "nvs.h"
#include "mbedtls/sha256.h"

#define TTL UINT64_C(2592000)
#define UTC_MIN UINT64_C(1704067200)
#define UTC_MAX UINT64_C(4102444800)
#define SIZE (8 + 4 * 48)
static _lock_t storage_lock;
static const char *space = "phone_trust";
static const char *key = "registry";

static uint64_t get64(const uint8_t *p)
{
    uint64_t v = 0;
    for (unsigned i = 0; i < 8; ++i) v |= (uint64_t)p[i] << (8 * i);
    return v;
}
static void put64(uint8_t *p, uint64_t v)
{
    for (unsigned i = 0; i < 8; ++i) p[i] = (uint8_t)(v >> (8 * i));
}
static bool equal(const uint8_t *a, const uint8_t *b)
{
    volatile uint8_t diff = 0;
    for (unsigned i = 0; i < 32; ++i) diff |= a[i] ^ b[i];
    return diff == 0;
}
static bool clock_now(uint64_t *now)
{
    time_t t = time(NULL);
    if (t < 0 || (uint64_t)t < UTC_MIN || (uint64_t)t >= UTC_MAX) return false;
    *now = (uint64_t)t;
    return true;
}
static bool digest(const uint8_t *token, uint8_t out[32])
{
    static const uint8_t zero[32];
    return token && !equal(token, zero) && mbedtls_sha256(token, 32, out, 0) == 0;
}
static void empty(uint8_t blob[SIZE])
{
    memset(blob, 0, SIZE);
    memcpy(blob, "MPT1", 4);
}
/* Exact wire format, including zero unused slots; no ABI padding on flash. */
static bool load(nvs_handle_t h, uint8_t blob[SIZE], uint64_t now)
{
    size_t size = SIZE;
    esp_err_t err = nvs_get_blob(h, key, blob, &size);
    if (err == ESP_ERR_NVS_NOT_FOUND) { empty(blob); return true; }
    if (err != ESP_OK || size != SIZE || memcmp(blob, "MPT1", 4) ||
        blob[4] > 4 || blob[5] || blob[6] || blob[7]) return false;
    uint64_t previous = 0;
    for (unsigned i = 0; i < 4; ++i) {
        uint8_t *p = blob + 8 + i * 48;
        if (i >= blob[4]) {
            for (unsigned j = 0; j < 48; ++j) if (p[j]) return false;
            continue;
        }
        static const uint8_t zero[32];
        if (equal(p, zero)) return false;
        uint64_t issued = get64(p + 32), expires = get64(p + 40);
        if (issued < UTC_MIN || issued > now || issued < previous ||
            issued >= UTC_MAX - TTL || expires != issued + TTL) return false;
        previous = issued;
        for (unsigned j = 0; j < i; ++j)
            if (equal(p, blob + 8 + j * 48)) return false;
    }
    return true;
}
static bool operate(const uint8_t *token, bool save)
{
    uint8_t hash[32], blob[SIZE];
    if (!digest(token, hash)) return false;
    bool ok = false;
    _lock_acquire(&storage_lock);
    uint64_t now;
    nvs_handle_t h;
    if (!clock_now(&now) || (save && now >= UTC_MAX - TTL)) goto done;
    esp_err_t err = nvs_open(space, save ? NVS_READWRITE : NVS_READONLY, &h);
    if (err != ESP_OK) goto done;
    if (!load(h, blob, now)) goto close;
    for (unsigned i = 0; i < blob[4]; ++i) {
        uint8_t *p = blob + 8 + i * 48;
        if (equal(p, hash) && now < get64(p + 40)) { ok = true; goto close; }
    }
    if (!save) goto close;
    unsigned count = 0;
    for (unsigned i = 0; i < blob[4]; ++i) {
        uint8_t *p = blob + 8 + i * 48;
        if (now < get64(p + 40)) memmove(blob + 8 + count++ * 48, p, 48);
    }
    if (count == 4) { memmove(blob + 8, blob + 56, 3 * 48); count--; }
    uint8_t *p = blob + 8 + count++ * 48;
    memcpy(p, hash, 32);
    put64(p + 32, now);
    put64(p + 40, now + TTL);
    blob[4] = (uint8_t)count;
    memset(blob + 8 + count * 48, 0, (4 - count) * 48);
    ok = nvs_set_blob(h, key, blob, SIZE) == ESP_OK && nvs_commit(h) == ESP_OK;
close:
    nvs_close(h);
done:
    _lock_release(&storage_lock);
    return ok;
}
bool meter_phone_trust_save(const uint8_t token[32]) { return operate(token, true); }
bool meter_phone_trust_valid(const uint8_t token[32]) { return operate(token, false); }
bool meter_phone_trust_clear(void)
{
    bool ok = false;
    _lock_acquire(&storage_lock);
    nvs_handle_t h;
    esp_err_t err = nvs_open(space, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_erase_key(h, key);
        ok = (err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND) && nvs_commit(h) == ESP_OK;
        nvs_close(h);
    }
    _lock_release(&storage_lock);
    return ok;
}
