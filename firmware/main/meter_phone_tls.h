#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define METER_PHONE_TLS_CERT_SIZE 1200
#define METER_PHONE_TLS_KEY_SIZE 300

/* Worker-only: Wi-Fi entropy and synchronized UTC must be available. IPv4 only.
 * Call after stopping the previous HTTPS server; retain output buffers for its
 * lifetime and zeroize key afterward. False clears valid output buffers.
 * Concurrent calls fail instead of blocking. Never call from the LVGL task. */
bool meter_phone_tls_load(const char *ip, char *cert, size_t cert_n,
                          char *key, size_t key_n);
/* Read-only; never creates credentials or exports a private key. */
bool meter_phone_tls_export_ca(char *ca, size_t ca_n);
/* Required factory-reset hook, before network/USB workers start. */
bool meter_phone_tls_clear(void);

#ifdef __cplusplus
}
#endif
