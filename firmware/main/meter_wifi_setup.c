#include "meter_wifi_setup.h"
#include "meter_wifi_phone.h"
#include "meter_wifi_standalone.h"
#include "sdkconfig.h"
#if CONFIG_METER_OTA_ENABLED
#include "meter_ota.h"
#endif

#include <stdatomic.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "mbedtls/platform_util.h"

enum { LOCKED, OFFLINE, CONNECTED, SUBMITTING, CONNECTING, REJECTED, PHONE, PHONE_CANCELLED, PHONE_SAVING, PHONE_REJECTED };
static atomic_int state;
static TaskHandle_t worker;
static char ssid[33], passphrase[64];
static portMUX_TYPE phone_text_lock = portMUX_INITIALIZER_UNLOCKED;
static char phone_text[METER_WIFI_PHONE_TEXT_CAPACITY];

bool meter_wifi_phone_run(bool (*allowed)(void), bool (*allow_save)(void), void (*display)(const char *));

static void phone_display(const char *text)
{
    portENTER_CRITICAL(&phone_text_lock);
    mbedtls_platform_zeroize(phone_text, sizeof(phone_text));
    memcpy(phone_text, text, strnlen(text, sizeof(phone_text) - 1));
    portEXIT_CRITICAL(&phone_text_lock);
}

static bool editable(int current)
{
    return current == OFFLINE || current == CONNECTED || current == REJECTED || current == PHONE_REJECTED;
}

bool meter_wifi_phone_request(void)
{
    int previous = atomic_load(&state);
    if (!editable(previous) || !atomic_compare_exchange_strong(&state, &previous, PHONE)) return false;
    xTaskNotifyGive(worker);
    return true;
}

void meter_wifi_phone_cancel(void)
{
    int previous = PHONE;
    if (!atomic_compare_exchange_strong(&state, &previous, PHONE_CANCELLED) && previous == PHONE_SAVING) {
        atomic_compare_exchange_strong(&state, &previous, PHONE_CANCELLED);
    }
}

bool meter_wifi_phone_info(char *text, size_t capacity)
{
    portENTER_CRITICAL(&phone_text_lock);
    const int current = atomic_load(&state);
    const bool active = current == PHONE || current == PHONE_SAVING;
    if (text && capacity) {
        const char *msg = active ? (phone_text[0] ? phone_text : "Starting phone setup...") : "";
        size_t n = strnlen(msg, capacity - 1);
        memcpy(text, msg, n);
        text[n] = 0;
    }
    portEXIT_CRITICAL(&phone_text_lock);
    return active;
}

static bool phone_allowed(void)
{
    const int current = atomic_load(&state);
    return current == PHONE || current == PHONE_SAVING;
}

static bool phone_allow_save(void)
{
    int previous = PHONE;
    return atomic_compare_exchange_strong(&state, &previous, PHONE_SAVING);
}

static void wifi_task(void *arg)
{
    (void)arg;
    for (;;) {
        if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(5000))) {
            const int pending = atomic_load(&state);
            if (pending == PHONE || pending == PHONE_CANCELLED) {
                const bool saved = pending == PHONE && meter_wifi_phone_run(phone_allowed, phone_allow_save, phone_display);
                const bool cancelled = atomic_load(&state) == PHONE_CANCELLED;
                const bool online = meter_wifi_standalone_poll();
                phone_display("");
                atomic_store(&state, saved || cancelled ? (online ? CONNECTED : OFFLINE) : PHONE_REJECTED);
                continue;
            }
            atomic_store(&state, CONNECTING);
            const esp_err_t result = meter_wifi_standalone_configure(ssid, passphrase);
            mbedtls_platform_zeroize(ssid, sizeof(ssid));
            mbedtls_platform_zeroize(passphrase, sizeof(passphrase));
            atomic_store(&state, result == ESP_OK ? CONNECTED : REJECTED);
        } else {
            int previous = atomic_load(&state);
            const bool online = meter_wifi_standalone_poll();
#if CONFIG_METER_OTA_ENABLED
            if (online) meter_ota_on_network_ready();
#endif
            if (previous == OFFLINE || previous == CONNECTED || (previous == REJECTED && online)) {
                atomic_compare_exchange_strong(&state, &previous, online ? CONNECTED : OFFLINE);
            }
        }
    }
}

esp_err_t meter_wifi_setup_start(void)
{
    esp_err_t result = meter_wifi_standalone_start();
    if (result != ESP_OK) return result;
    if (xTaskCreate(wifi_task, "meter_wifi", 8192, NULL, 4, &worker) != pdPASS) return ESP_ERR_NO_MEM;
    atomic_store(&state, OFFLINE);
    return ESP_OK;
}

bool meter_wifi_setup_submit(const char *network, const char *password)
{
    const size_t n = strnlen(network, sizeof(ssid)), p = strnlen(password, sizeof(passphrase));
    if (!n || n >= sizeof(ssid) || p < 8 || p >= sizeof(passphrase)) return false;
    int previous = atomic_load(&state);
    if (!editable(previous)) return false;
    if (!atomic_compare_exchange_strong(&state, &previous, SUBMITTING)) return false;
    memcpy(ssid, network, n + 1);
    memcpy(passphrase, password, p + 1);
    xTaskNotifyGive(worker);
    return true;
}

const char *meter_wifi_setup_status(bool *can_edit)
{
    static const char *const messages[] = {
        "Setup locked: protected Wi-Fi storage is not ready.", "Not connected. Enter your 2.4 GHz Wi-Fi details.",
        "Connected to Wi-Fi.", "Connecting...", "Connecting...", "Connection failed. Check the network name and password.",
        "Phone setup in progress.", "Closing phone setup...", "Saving home Wi-Fi...",
        "Phone setup ended without saving new Wi-Fi details.",
    };
    const int current = atomic_load(&state);
    *can_edit = editable(current);
    return messages[current];
}
