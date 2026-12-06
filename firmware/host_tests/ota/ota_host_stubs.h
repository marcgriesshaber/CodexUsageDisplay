#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"
#define OTA_WITH_SEQUENTIAL_WRITES ((size_t)-2)
#define ESP_ERR_OTA_VALIDATE_FAILED 0x1503
#define ESP_ERR_HTTP_FETCH_HEADER 0x7004
#define ESP_ERR_HTTP_EAGAIN 0x7007
#define HTTP_METHOD_GET 0
#define HTTP_AUTH_TYPE_NONE 0
#define HTTP_TRANSPORT_OVER_SSL 2
#define HTTP_EVENT_ON_HEADER 3

typedef struct { char bytes[24]; } esp_image_header_t;
typedef struct { char bytes[8]; } esp_image_segment_header_t;
typedef struct { uint32_t magic_word; char reserved[12]; char version[32]; char project_name[32]; char remaining[176]; } esp_app_desc_t;
typedef struct { uint32_t address, size; } esp_partition_t;
typedef unsigned esp_ota_handle_t;
const esp_app_desc_t *esp_app_get_description(void);
const esp_partition_t *esp_ota_get_running_partition(void);
const esp_partition_t *esp_ota_get_boot_partition(void);
const esp_partition_t *esp_ota_get_next_update_partition(const esp_partition_t *);
esp_err_t esp_ota_begin(const esp_partition_t *, size_t, esp_ota_handle_t *);
esp_err_t esp_ota_write(esp_ota_handle_t, const void *, size_t);
esp_err_t esp_ota_get_partition_description(const esp_partition_t *, esp_app_desc_t *);
esp_err_t esp_ota_abort(esp_ota_handle_t);
esp_err_t esp_ota_end(esp_ota_handle_t);
esp_err_t esp_ota_set_boot_partition(const esp_partition_t *);

typedef struct http *esp_http_client_handle_t;
typedef struct { int event_id; char *header_key; char *header_value; void *user_data; } esp_http_client_event_t;
typedef esp_err_t (*http_event_handle_cb)(esp_http_client_event_t *);
typedef struct {
    const char *url;
    int method, auth_type, transport_type, timeout_ms, buffer_size_tx;
    bool disable_auto_redirect;
    esp_err_t (*crt_bundle_attach)(void *);
    http_event_handle_cb event_handler;
    void *user_data;
} esp_http_client_config_t;
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *);
esp_err_t esp_http_client_open(esp_http_client_handle_t, int);
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t);
int64_t esp_http_client_fetch_headers(esp_http_client_handle_t);
int esp_http_client_get_status_code(esp_http_client_handle_t);
esp_err_t esp_http_client_set_event_handler(esp_http_client_handle_t, http_event_handle_cb);
esp_err_t esp_http_client_set_user_data(esp_http_client_handle_t, void *);
esp_err_t esp_http_client_set_timeout_ms(esp_http_client_handle_t, int);
int esp_http_client_read(esp_http_client_handle_t, char *, int);
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t);
esp_err_t esp_crt_bundle_attach(void *);
int64_t esp_timer_get_time(void);
