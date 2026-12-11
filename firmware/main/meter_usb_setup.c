#include "meter_usb_setup.h"

#include <string.h>

#include "sdkconfig.h"
#if CONFIG_METER_PHONE_SETTINGS
#include "meter_phone_tls.h"
#endif

#include "driver/usb_serial_jtag.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static bool active;
static char host_id[65], token[65];
static TaskHandle_t reader;

static bool identity_part(const char *text, size_t minimum)
{
    size_t length = strspn(text, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-");
    return length >= minimum && length <= 64 && text[length] == '\0';
}

#if CONFIG_METER_PHONE_SETTINGS
static bool write_public(const char *text)
{
    size_t left = strlen(text);
    while (left) {
        int sent = usb_serial_jtag_write_bytes(text, left, pdMS_TO_TICKS(1000));
        if (sent <= 0) return false;
        text += sent;
        left -= (size_t)sent;
    }
    return true;
}
#endif

static void handle_line(char *line)
{
    const char *reply = NULL;
#if CONFIG_METER_PHONE_SETTINGS
    if (strcmp(line, "METER_PHONE_CA?") == 0) {
        char ca[METER_PHONE_TLS_CERT_SIZE];
        /* Public trust anchor only; independent of legacy pairing mode.
         * Export never generates/rotates credentials or changes NVS. */
        if (meter_phone_tls_export_ca(ca, sizeof(ca))) {
            const char *begin = "METER_PHONE_CA_V1\n";
            const char *end = "METER_PHONE_CA_END\n";
            if (write_public(begin) && write_public(ca)) write_public(end);
        } else {
            const char *error = "METER_PHONE_CA_UNAVAILABLE\n";
            usb_serial_jtag_write_bytes(error, strlen(error), pdMS_TO_TICKS(200));
        }
        return;
    }
#endif
    if (strcmp(line, "METER_SETUP?") == 0) {
        portENTER_CRITICAL(&lock);
        if (active) reply = "METER_SETUP_V1\n";
        portEXIT_CRITICAL(&lock);
    } else if (strncmp(line, "METER_SETUP ", 12) == 0) {
        char *id = line + 12;
        char *key = strchr(id, ' ');
        if (key) {
            *key++ = '\0';
            if (identity_part(id, METER_HOST_ID_MIN_LENGTH) &&
                identity_part(key, METER_PAIRING_TOKEN_MIN_LENGTH)) {
                portENTER_CRITICAL(&lock);
                if (active) {
                    strcpy(host_id, id);
                    strcpy(token, key);
                    reply = "METER_SETUP_OK\n";
                }
                portEXIT_CRITICAL(&lock);
            }
        }
    }
    if (reply) usb_serial_jtag_write_bytes(reply, strlen(reply), pdMS_TO_TICKS(200));
}

static void read_setup(void *unused)
{
    (void)unused;
    char line[144];
    size_t length = 0;
    bool discard = false;
    for (;;) {
        uint8_t bytes[64];
        int count = usb_serial_jtag_read_bytes(bytes, sizeof(bytes), portMAX_DELAY);
        for (int i = 0; i < count; ++i) {
            if (bytes[i] == '\n') {
                line[length] = '\0';
                if (!discard) handle_line(line);
                memset(line, 0, sizeof(line));
                length = 0;
                discard = false;
            } else if (bytes[i] != '\r') {
                if (length == sizeof(line) - 1 || bytes[i] == 0) discard = true;
                if (!discard) line[length++] = (char)bytes[i];
            }
        }
    }
}

void meter_usb_setup_init(void)
{
    usb_serial_jtag_driver_config_t config = { .rx_buffer_size = 192, .tx_buffer_size = 128 };
    esp_err_t result = usb_serial_jtag_driver_install(&config);
    if (result != ESP_OK) {
        ESP_LOGW("usb_setup", "Unable to initialize USB reader: %s", esp_err_to_name(result));
        return;
    }
#if CONFIG_METER_PHONE_SETTINGS
    const uint32_t stack_size = 4096; /* Public PEM and NVS read stack. */
#else
    const uint32_t stack_size = 2048;
#endif
    if (xTaskCreateWithCaps(read_setup, "usb_setup", stack_size, NULL, 4, &reader,
                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGW("usb_setup", "Unable to allocate USB reader task");
        usb_serial_jtag_driver_uninstall();
        return;
    }
    ESP_LOGI("usb_setup", "USB pairing receiver ready");
}

void meter_usb_setup_enable(bool enabled)
{
    portENTER_CRITICAL(&lock);
    active = enabled && reader;
    if (!active) {
        memset(host_id, 0, sizeof(host_id));
        memset(token, 0, sizeof(token));
    }
    portEXIT_CRITICAL(&lock);
}

bool meter_usb_setup_copy_identity(meter_config_t *config)
{
    portENTER_CRITICAL(&lock);
    bool ready = active && token[0];
    if (ready) {
        strcpy(config->host_id, host_id);
        strcpy(config->pairing_token, token);
        config->manual_host[0] = '\0';
    }
    portEXIT_CRITICAL(&lock);
    return ready;
}
