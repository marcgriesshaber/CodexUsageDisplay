#include "meter_wifi_setup.h"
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

enum { LOCKED, OFFLINE, CONNECTED, SUBMITTING, CONNECTING, REJECTED };
static atomic_int state;
static TaskHandle_t worker;
static char ssid[33], passphrase[64];

static void wifi_task(void *arg)
{
    (void)arg;
    for (;;) {
        if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(5000))) {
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
    if (xTaskCreate(wifi_task, "meter_wifi", 4096, NULL, 4, &worker) != pdPASS) return ESP_ERR_NO_MEM;
    atomic_store(&state, OFFLINE);
    return ESP_OK;
}

bool meter_wifi_setup_submit(const char *network, const char *password)
{
    const size_t n = strnlen(network, sizeof(ssid)), p = strnlen(password, sizeof(passphrase));
    if (!n || n >= sizeof(ssid) || p < 8 || p >= sizeof(passphrase)) return false;
    int previous = atomic_load(&state);
    if (previous != OFFLINE && previous != CONNECTED && previous != REJECTED) return false;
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
    };
    const int current = atomic_load(&state);
    *can_edit = current == OFFLINE || current == CONNECTED || current == REJECTED;
    return messages[current];
}
