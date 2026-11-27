#pragma once

#include <stddef.h>

static inline void mbedtls_platform_zeroize(void *buffer, size_t size)
{
    volatile unsigned char *byte = buffer;
    while (size--) *byte++ = 0;
}