#pragma once

#include <stdint.h>

/* Normalize one NUL-terminated Retry-After field value to whole delay seconds.
 * Dates require trusted Unix UTC seconds (0 means unavailable). Missing, invalid
 * or expired values return 0; an overflowing decimal delay returns UINT64_MAX. */
uint64_t meter_codex_retry_after(const char *value, uint64_t received_at_utc);
