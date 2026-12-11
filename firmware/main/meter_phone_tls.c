#include "meter_phone_tls.h"
#include "sdkconfig.h"

#include <string.h>

#if CONFIG_METER_PHONE_SETTINGS
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "esp_random.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "mbedtls/ecp.h"
#include "mbedtls/oid.h"
#include "mbedtls/pk.h"
#include "mbedtls/platform_util.h"
#include "mbedtls/x509_crt.h"
#include "nvs.h"

#define TLS_RECORD "phone_tls_v1"
#define TLS_VERSION 1
#define LIFETIME (365LL * 86400)

/* One blob prevents mixed leaf/key/CA records after interrupted writes. The CA
 * private key is deliberately absent. No credentials enter logs or the UI. */
typedef struct {
    uint32_t version;
    int64_t not_before, not_after;
    char ip[16];
    char cert[METER_PHONE_TLS_CERT_SIZE];
    char key[METER_PHONE_TLS_KEY_SIZE];
    char ca[METER_PHONE_TLS_CERT_SIZE];
} tls_record_t;

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static bool busy;

static bool acquire(void)
{
    portENTER_CRITICAL(&lock);
    bool ok = !busy;
    if (ok) busy = true;
    portEXIT_CRITICAL(&lock);
    return ok;
}

static void release(void)
{
    portENTER_CRITICAL(&lock);
    busy = false;
    portEXIT_CRITICAL(&lock);
}

static int random_bytes(void *unused, unsigned char *out, size_t n)
{
    (void)unused;
    esp_fill_random(out, n);
    return 0;
}

static bool ipv4(const char *ip, unsigned char address[4])
{
    if (!ip) return false;
    for (int i = 0; i < 4; ++i) {
        unsigned value = 0, digits = 0;
        const char *start = ip;
        while (*ip >= '0' && *ip <= '9') {
            value = value * 10 + (unsigned)(*ip++ - '0');
            if (++digits > 3 || value > 255) return false;
        }
        if (!digits || (digits > 1 && *start == '0')) return false;
        address[i] = (unsigned char)value;
        if (i < 3) { if (*ip++ != '.') return false; }
        else if (*ip) return false;
    }
    return address[0] != 0 && address[0] < 224 &&
           !(address[0] == 255 && address[1] == 255 && address[2] == 255 && address[3] == 255);
}

static bool read_record(nvs_handle_t store, tls_record_t *r)
{
    size_t n = sizeof(*r);
    return nvs_get_blob(store, TLS_RECORD, r, &n) == ESP_OK && n == sizeof(*r) &&
        r->version == TLS_VERSION && memchr(r->ip, 0, sizeof(r->ip)) &&
        r->cert[0] && memchr(r->cert, 0, sizeof(r->cert)) &&
        r->key[0] && memchr(r->key, 0, sizeof(r->key)) &&
        r->ca[0] && memchr(r->ca, 0, sizeof(r->ca));
}

static bool date_string(int64_t seconds, char out[16])
{
    time_t t = (time_t)seconds;
    struct tm utc;
    return gmtime_r(&t, &utc) && strftime(out, 16, "%Y%m%d%H%M%S", &utc) == 14;
}

static bool write_cert(mbedtls_pk_context *subject, mbedtls_pk_context *issuer,
                       const char *subject_name, const char *issuer_name,
                       bool ca, const unsigned char address[4],
                       const char *from, const char *to, char *pem, size_t pem_n)
{
    mbedtls_x509write_cert crt;

    unsigned char serial_bytes[16];
    mbedtls_x509write_crt_init(&crt);

    random_bytes(NULL, serial_bytes, sizeof(serial_bytes));
    serial_bytes[0] = (serial_bytes[0] & 0x7f) | 1;
    mbedtls_x509write_crt_set_version(&crt, MBEDTLS_X509_CRT_VERSION_3);
    mbedtls_x509write_crt_set_md_alg(&crt, MBEDTLS_MD_SHA256);
    mbedtls_x509write_crt_set_subject_key(&crt, subject);
    mbedtls_x509write_crt_set_issuer_key(&crt, issuer);
    bool ok = mbedtls_x509write_crt_set_serial_raw(&crt, serial_bytes, sizeof(serial_bytes)) == 0 &&
        mbedtls_x509write_crt_set_subject_name(&crt, subject_name) == 0 &&
        mbedtls_x509write_crt_set_issuer_name(&crt, issuer_name) == 0 &&
        mbedtls_x509write_crt_set_validity(&crt, from, to) == 0 &&
        mbedtls_x509write_crt_set_basic_constraints(&crt, ca, ca ? 0 : -1) == 0 &&
        mbedtls_x509write_crt_set_key_usage(&crt, ca ? MBEDTLS_X509_KU_KEY_CERT_SIGN |
            MBEDTLS_X509_KU_CRL_SIGN : MBEDTLS_X509_KU_DIGITAL_SIGNATURE) == 0 &&
        mbedtls_x509write_crt_set_subject_key_identifier(&crt) == 0 &&
        mbedtls_x509write_crt_set_authority_key_identifier(&crt) == 0;
    if (ok && !ca) {
        /* DER GeneralNames: SEQUENCE { [7] OCTET STRING (four IPv4 bytes) }.
         * CN is only a label: identity validation uses this IP SAN. */
        unsigned char san[] = {0x30, 0x06, 0x87, 0x04, 0, 0, 0, 0};
        memcpy(san + 4, address, 4);
        /* DER ExtendedKeyUsage: SEQUENCE { id-kp-serverAuth }. */
        const unsigned char eku[] = {0x30, 0x0a, 0x06, 0x08,
                                    0x2b, 0x06, 0x01, 0x05, 0x05, 0x07, 0x03, 0x01};
        ok = mbedtls_x509write_crt_set_extension(&crt, MBEDTLS_OID_SUBJECT_ALT_NAME,
                 MBEDTLS_OID_SIZE(MBEDTLS_OID_SUBJECT_ALT_NAME), 0, san, sizeof(san)) == 0 &&
             mbedtls_x509write_crt_set_extension(&crt, MBEDTLS_OID_EXTENDED_KEY_USAGE,
                 MBEDTLS_OID_SIZE(MBEDTLS_OID_EXTENDED_KEY_USAGE), 0, eku, sizeof(eku)) == 0;
    }
    if (ok) ok = mbedtls_x509write_crt_pem(&crt, (unsigned char *)pem, pem_n,
                                         random_bytes, NULL) == 0;

    mbedtls_x509write_crt_free(&crt);
    return ok;
}

static bool generate(tls_record_t *r, const char *ip, const unsigned char address[4], int64_t now)
{
    mbedtls_pk_context ca, leaf;
    mbedtls_pk_init(&ca);
    mbedtls_pk_init(&leaf);
    memset(r, 0, sizeof(*r));
    r->version = TLS_VERSION;
    r->not_before = now - 300;
    r->not_after = now + LIFETIME;
    strcpy(r->ip, ip);
    char from[16], to[16], name[80];
    unsigned char id[8];
    random_bytes(NULL, id, sizeof(id));
    snprintf(name, sizeof(name), "CN=Meter local CA %02x%02x%02x%02x%02x%02x%02x%02x",
             id[0], id[1], id[2], id[3], id[4], id[5], id[6], id[7]);
    const mbedtls_pk_info_t *info = mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY);
    bool ok = date_string(r->not_before, from) && date_string(r->not_after, to) && info &&
        mbedtls_pk_setup(&ca, info) == 0 && mbedtls_pk_setup(&leaf, info) == 0 &&
        mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(ca), random_bytes, NULL) == 0 &&
        mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(leaf), random_bytes, NULL) == 0 &&
        write_cert(&ca, &ca, name, name, true, address, from, to, r->ca, sizeof(r->ca)) &&
        write_cert(&leaf, &ca, "CN=Meter phone settings", name, false, address,
                   from, to, r->cert, sizeof(r->cert)) &&
        mbedtls_pk_write_key_pem(&leaf, (unsigned char *)r->key, sizeof(r->key)) == 0;
    /* mbedTLS frees/zeroizes private key MPIs; CA key never serialized. */
    mbedtls_pk_free(&leaf);
    mbedtls_pk_free(&ca);
    return ok;
}

bool meter_phone_tls_load(const char *ip, char *cert, size_t cert_n, char *key, size_t key_n)
{
    if (cert && cert_n) memset(cert, 0, cert_n);
    if (key && key_n) mbedtls_platform_zeroize(key, key_n);
    unsigned char address[4];
    int64_t now = (int64_t)time(NULL);
    if (!cert || !key || cert_n < METER_PHONE_TLS_CERT_SIZE || key_n < METER_PHONE_TLS_KEY_SIZE ||
        !ipv4(ip, address) || now < 1704067200LL || now > 4102444800LL || !acquire()) return false;
    tls_record_t *r = calloc(1, sizeof(*r));
    nvs_handle_t store;
    bool ok = false;
    if (r && nvs_open("meter", NVS_READWRITE, &store) == ESP_OK) {
        ok = read_record(store, r) && !strcmp(r->ip, ip) &&
             now >= r->not_before && now < r->not_after;
        if (!ok) {
            /* Connected Wi-Fi supplies the hardware RNG entropy source. Do not
             * enable the bootloader entropy source while radios are running. */
            wifi_ap_record_t ap;
            ok = esp_wifi_sta_get_ap_info(&ap) == ESP_OK &&
                 generate(r, ip, address, now) &&
                 nvs_set_blob(store, TLS_RECORD, r, sizeof(*r)) == ESP_OK && nvs_commit(store) == ESP_OK;
        }
        if (ok) { strcpy(cert, r->cert); strcpy(key, r->key); }
        nvs_close(store);
    }
    if (r) { mbedtls_platform_zeroize(r, sizeof(*r)); free(r); }
    release();
    return ok;
}

bool meter_phone_tls_export_ca(char *ca, size_t ca_n)
{
    if (ca && ca_n) memset(ca, 0, ca_n);
    if (!ca || ca_n < METER_PHONE_TLS_CERT_SIZE || !acquire()) return false;
    tls_record_t *r = calloc(1, sizeof(*r));
    nvs_handle_t store;
    bool ok = false;
    if (r && nvs_open("meter", NVS_READONLY, &store) == ESP_OK) {
        ok = read_record(store, r);
        if (ok) strcpy(ca, r->ca);
        nvs_close(store);
    }
    if (r) { mbedtls_platform_zeroize(r, sizeof(*r)); free(r); }
    release();
    return ok;
}

bool meter_phone_tls_clear(void)
{
    if (!acquire()) return false;
    nvs_handle_t store;
    esp_err_t err = nvs_open("meter", NVS_READWRITE, &store);
    if (err == ESP_OK) {
        err = nvs_erase_key(store, TLS_RECORD);
        if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
        if (err == ESP_OK) err = nvs_commit(store);
        nvs_close(store);
    }
    release();
    return err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND;
}
#else
bool meter_phone_tls_load(const char *ip, char *cert, size_t cert_n, char *key, size_t key_n)
{
    (void)ip;
    if (cert && cert_n) memset(cert, 0, cert_n);
    if (key && key_n) memset(key, 0, key_n);
    return false;
}
bool meter_phone_tls_export_ca(char *ca, size_t ca_n)
{
    if (ca && ca_n) memset(ca, 0, ca_n);
    return false;
}
bool meter_phone_tls_clear(void) { return true; }
#endif
