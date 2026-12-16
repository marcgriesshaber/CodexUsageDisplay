#pragma once
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "mbedtls/base64.h"
#include "mbedtls/gcm.h"
#include "mbedtls/md.h"
#include "mbedtls/platform_util.h"

// Authenticated companion snapshots: !base64(random IV || ciphertext || tag).
// The poll nonce and header name bind each derived key to one purpose.
static inline bool meter_private_open(char *text, const char *pairing, const char *nonce, const char *kind)
{
    if (*text != '!') return true; // Public data still requires the regular settings MAC.
    unsigned char bytes[768], key[32];
    size_t size = 0;
    if (mbedtls_base64_decode(bytes, sizeof(bytes), &size, (unsigned char *)text + 1, strlen(text + 1)) || size <= 28) return false;
    char context[96];
    int n = snprintf(context, sizeof(context), "codex-meter-v2\nprivate-%s\n%s", kind, nonce);
    const mbedtls_md_info_t *md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (!md || n <= 0 || (size_t)n >= sizeof(context)) return false;
    mbedtls_gcm_context gcm;
    mbedtls_gcm_init(&gcm);
    bool ok = !mbedtls_md_hmac(md, (const unsigned char *)pairing, strlen(pairing), (const unsigned char *)context, n, key) &&
              !mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, key, 256) &&
              !mbedtls_gcm_auth_decrypt(&gcm, size - 28, bytes, 12, NULL, 0, bytes + size - 16, 16, bytes + 12, (unsigned char *)text);
    mbedtls_gcm_free(&gcm);
    mbedtls_platform_zeroize(key, sizeof(key));
    text[ok ? size - 28 : 0] = 0;
    return ok;
}
