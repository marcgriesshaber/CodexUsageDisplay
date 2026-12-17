#include "meter_ota.h"
#include "meter_ota_core.h"
#include "meter_ota_progress.h"

#include <stdatomic.h>
#include <time.h>

#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"

extern const char release_key[] asm("_binary_meter_ota_public_pem_start");
static const char *TAG = "meter_ota";

enum { IDLE, CHECKING, OFFERED, INSTALLING, FAILED, NO_UPDATE, NO_TIME, RESTARTING };
static atomic_int state;
static meter_ota_offer_t offer;
static atomic_bool boot_check_pending;
static atomic_bool release_reportable;
static atomic_bool boot_needs_confirmation;
static atomic_bool success_pending;
static esp_timer_handle_t boot_timer;
static SemaphoreHandle_t network_mutex;

void meter_ota_lock_network(void)
{
    xSemaphoreTake(network_mutex, portMAX_DELAY);
}

void meter_ota_unlock_network(void)
{
    xSemaphoreGive(network_mutex);
}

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
    meter_ota_lock_network();
    if (!ensure_time()) {
        result = NO_TIME;
        ESP_LOGW(TAG, "Time synchronization failed");
    } else if (active == CHECKING) {
        const esp_err_t error = meter_ota_check(CONFIG_METER_OTA_RELEASE_URL, release_key,
                                               esp_app_get_description()->version, &offer);
        result = error == ESP_OK ? OFFERED : error == ESP_ERR_NOT_FOUND ? NO_UPDATE : FAILED;
        if (result == OFFERED) ESP_LOGI(TAG, "Verified update available: %s", offer.version);
        else if (result == FAILED) ESP_LOGW(TAG, "Update check failed: %s", esp_err_to_name(error));
        else ESP_LOGI(TAG, "No newer signed update available");
    } else {
        const esp_err_t error = meter_ota_stage(CONFIG_METER_OTA_RELEASE_URL, &offer);
        if (error == ESP_OK) {
            atomic_store(&state, RESTARTING);
            ESP_LOGI(TAG, "Verified update staged: %s", offer.version);
            vTaskDelay(pdMS_TO_TICKS(180));
            esp_restart();
        }
        ESP_LOGW(TAG, "Update installation failed: %s", esp_err_to_name(error));
    }
    meter_ota_unlock_network();
    meter_ota_progress_reset(METER_OTA_NONE);
    atomic_store(&state, result);
    vTaskDelete(NULL);
}

static void request(bool install, bool automatic)
{
    int previous = atomic_load(&state);
    if (previous == CHECKING || previous == INSTALLING || previous == RESTARTING ||
        (automatic && previous == OFFERED) || (install && previous != OFFERED)) return;
    if (!atomic_compare_exchange_strong(&state, &previous, install ? INSTALLING : CHECKING)) return;
    meter_ota_progress_reset(install ? METER_OTA_CONNECTING : METER_OTA_NONE);
    if (xTaskCreate(update_task, "meter_ota", 9216, NULL, 4, NULL) != pdPASS) {
        ESP_LOGW(TAG, "OTA task creation failed, largest internal block: %u bytes",
                 (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
        meter_ota_progress_reset(METER_OTA_NONE);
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
    next_check_us = now + (int64_t)CONFIG_METER_OTA_CHECK_INTERVAL_HOURS * 3600 * 1000000;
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

static void boot_timed_out(void *arg)
{
    (void)arg;
    if (!atomic_exchange(&boot_check_pending, false)) return;
    ESP_LOGW(TAG, "OTA boot did not finish; restarting for rollback");
    esp_restart();
}

void meter_ota_begin_boot(void)
{
    static StaticSemaphore_t storage;
    network_mutex = xSemaphoreCreateMutexStatic(&storage);
    esp_ota_img_states_t image_state;
    const esp_partition_t *current = esp_ota_get_running_partition();
    atomic_store(&release_reportable, false);
    atomic_store(&success_pending, false);
    boot_needs_confirmation = esp_ota_get_state_partition(current, &image_state) == ESP_OK &&
                              image_state == ESP_OTA_IMG_PENDING_VERIFY;
    if (!boot_needs_confirmation) return;
    atomic_store(&boot_check_pending, true);
    const esp_timer_create_args_t timeout = { .callback = boot_timed_out, .name = "ota_boot" };
    if (esp_timer_create(&timeout, &boot_timer) != ESP_OK ||
        esp_timer_start_once(boot_timer, INT64_C(30000000)) != ESP_OK) boot_timed_out(NULL);
}

void meter_ota_confirm_boot(bool healthy)
{
    if (!atomic_exchange(&boot_check_pending, false)) {
        if (!boot_needs_confirmation) atomic_store(&release_reportable, healthy);
        return;
    }
    esp_timer_stop(boot_timer);
    esp_timer_delete(boot_timer);
    boot_timer = NULL;
    if (healthy && esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
        atomic_store(&release_reportable, true);
        atomic_store(&success_pending, true);
        ESP_LOGI(TAG, "OTA boot confirmed: %s (%s)", esp_app_get_description()->version,
                 esp_ota_get_running_partition()->label);
        return;
    }
    ESP_LOGW(TAG, "OTA boot failed local checks; rolling back");
    (void)esp_ota_mark_app_invalid_rollback_and_reboot();
    esp_restart();
}

bool meter_ota_release_reportable(void)
{
    return atomic_load(&release_reportable);
}

bool meter_ota_take_success(void)
{
    return atomic_exchange(&success_pending, false);
}
