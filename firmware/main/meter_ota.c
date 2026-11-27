#include "meter_ota.h"
#include "meter_ota_core.h"

#include <stdatomic.h>
#include <time.h>

#include "esp_app_desc.h"
#include "esp_netif_sntp.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

extern const char release_key[] asm("_binary_meter_ota_public_pem_start");

enum { IDLE, CHECKING, OFFERED, INSTALLING, FAILED, NO_UPDATE, NO_TIME, RESTARTING };
static atomic_int state;
static meter_ota_offer_t offer;

static bool ensure_time(void)
{
    static bool initialized;
    if (time(NULL) >= 1735689600) return true; /* Reject an unset clock before TLS. */
    if (!initialized) {
        esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
        if (esp_netif_sntp_init(&config) != ESP_OK) return false;
        initialized = true;
    }
    return esp_netif_sntp_sync_wait(pdMS_TO_TICKS(12000)) == ESP_OK && time(NULL) >= 1735689600;
}

static void update_task(void *arg)
{
    (void)arg;
    const int active = atomic_load(&state);
    int result = FAILED;
    if (!ensure_time()) {
        result = NO_TIME;
    } else if (active == CHECKING) {
        const esp_err_t error = meter_ota_check(CONFIG_METER_OTA_RELEASE_URL, release_key,
                                               esp_app_get_description()->version, &offer);
        result = error == ESP_OK ? OFFERED : error == ESP_ERR_NOT_FOUND ? NO_UPDATE : FAILED;
    } else if (meter_ota_stage(CONFIG_METER_OTA_RELEASE_URL, &offer) == ESP_OK) {
        atomic_store(&state, RESTARTING);
        esp_restart();
    }
    atomic_store(&state, result);
    vTaskDelete(NULL);
}

static void request(bool install, bool automatic)
{
    int previous = atomic_load(&state);
    if (previous == CHECKING || previous == INSTALLING || previous == RESTARTING ||
        (automatic && previous == OFFERED) || (install && previous != OFFERED)) return;
    if (!atomic_compare_exchange_strong(&state, &previous, install ? INSTALLING : CHECKING)) return;
    if (xTaskCreate(update_task, "meter_ota", 9216, NULL, 4, NULL) != pdPASS) {
        atomic_store(&state, FAILED);
    }
}

void meter_ota_request(bool install)
{
    request(install, false);
}

void meter_ota_on_network_ready(void)
{
    static int64_t next_check_us;
    const int64_t now = esp_timer_get_time();
    if (now < next_check_us) return;
    next_check_us = now + INT64_C(86400000000);
    request(false, true);
}

const char *meter_ota_status(bool *can_install)
{
    static const char *const messages[] = {
        "Check for a signed stable release.", "Checking for an update...",
        "Verified update available. Install and restart?", "Downloading and verifying...",
        "Update failed. Current firmware was kept.", "No newer stable version found.",
        "Time synchronization failed. Check Wi-Fi and retry.", "Restarting...",
    };
    int current = atomic_load(&state);
    *can_install = current == OFFERED;
    return messages[current];
}

void meter_ota_confirm_boot(bool healthy)
{
    esp_ota_img_states_t image_state;
    const esp_partition_t *current = esp_ota_get_running_partition();
    if (esp_ota_get_state_partition(current, &image_state) != ESP_OK ||
        image_state != ESP_OTA_IMG_PENDING_VERIFY) return;
    if (healthy && esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) return;
    (void)esp_ota_mark_app_invalid_rollback_and_reboot();
    esp_restart();
}
