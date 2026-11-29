#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "mbedtls/bignum.h"
#include "mbedtls/dhm.h"
#include "mbedtls/platform_util.h"
#include "mbedtls/sha512.h"

#include "meter_wifi_phone.h"

// IDF 5.5.5's salt generator drops leading zero bytes without returning the
// shorter length. Derive the verifier with an explicit, fixed-width salt.
static inline bool meter_wifi_phone_verifier(const uint8_t salt[16], const char proof[25], uint8_t verifier[384])
{
    static const uint8_t group[] = MBEDTLS_DHM_RFC3526_MODP_3072_P_BIN;
    char identity[] = METER_WIFI_PHONE_USERNAME ":000000000000000000000000";
    uint8_t salted[16 + 64], exponent[64];
    mbedtls_mpi n, g, x, v;
    memcpy(identity + sizeof(METER_WIFI_PHONE_USERNAME), proof, 24);
    memcpy(salted, salt, 16);
    mbedtls_mpi_init(&n);
    mbedtls_mpi_init(&g);
    mbedtls_mpi_init(&x);
    mbedtls_mpi_init(&v);
    const bool ok = mbedtls_sha512((const uint8_t *)identity, sizeof(identity) - 1, salted + 16, 0) == 0 &&
        mbedtls_sha512(salted, sizeof(salted), exponent, 0) == 0 &&
        mbedtls_mpi_read_binary(&n, group, sizeof(group)) == 0 && mbedtls_mpi_lset(&g, 5) == 0 &&
        mbedtls_mpi_read_binary(&x, exponent, sizeof(exponent)) == 0 &&
        mbedtls_mpi_exp_mod(&v, &g, &x, &n, NULL) == 0 &&
        mbedtls_mpi_write_binary(&v, verifier, sizeof(group)) == 0;
    mbedtls_mpi_free(&v);
    mbedtls_mpi_free(&x);
    mbedtls_mpi_free(&g);
    mbedtls_mpi_free(&n);
    mbedtls_platform_zeroize(exponent, sizeof(exponent));
    mbedtls_platform_zeroize(salted, sizeof(salted));
    mbedtls_platform_zeroize(identity, sizeof(identity));
    return ok;
}