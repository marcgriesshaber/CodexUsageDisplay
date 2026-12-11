#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Tokens must be cryptographically random. Only SHA-256 digests are persisted.
 * Save/valid require UTC in [2024, 2100). Lifetime is absolute, never sliding.
 * All operations serialize storage access. Clear succeeds only after commit;
 * callers must handle failure. A save ordered after clear can enroll anew.
 */
bool meter_phone_trust_save(const uint8_t token[32]);
bool meter_phone_trust_valid(const uint8_t token[32]);
bool meter_phone_trust_clear(void);
