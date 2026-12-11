#pragma once
#include <openssl/sha.h>
static inline int mbedtls_sha256(const unsigned char *p, size_t n, unsigned char *out, int is224)
{ return !is224 && SHA256(p, n, out) ? 0 : -1; }
