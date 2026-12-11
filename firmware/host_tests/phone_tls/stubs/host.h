#pragma once
#include <stddef.h>
#include <stdint.h>
#include <pthread.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_NVS_NOT_FOUND 1
#define NVS_READONLY 0
#define NVS_READWRITE 1
typedef unsigned nvs_handle_t;
typedef struct { int unused; } wifi_ap_record_t;
typedef pthread_mutex_t portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED PTHREAD_MUTEX_INITIALIZER
#define portENTER_CRITICAL(p) ((void)pthread_mutex_lock(p))
#define portEXIT_CRITICAL(p) ((void)pthread_mutex_unlock(p))
void esp_fill_random(void *, size_t);
esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t *);
esp_err_t nvs_open(const char *, int, nvs_handle_t *);
esp_err_t nvs_get_blob(nvs_handle_t, const char *, void *, size_t *);
esp_err_t nvs_set_blob(nvs_handle_t, const char *, const void *, size_t);
esp_err_t nvs_commit(nvs_handle_t);
esp_err_t nvs_erase_key(nvs_handle_t, const char *);
void nvs_close(nvs_handle_t);
