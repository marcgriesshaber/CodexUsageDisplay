/* Device controller, with deterministic time and task dispatch instead of RTOS. */
#include <assert.h>
#include <stdio.h>
#include "ota_host_stubs.h"
#define ESP_NETIF_SNTP_DEFAULT_CONFIG(host) 0
#define CONFIG_METER_OTA_RELEASE_URL "https://example.invalid"
#define pdMS_TO_TICKS(x) (x)
#define pdPASS 1
#define portMAX_DELAY 0xffffffffU
typedef int StaticSemaphore_t, *SemaphoreHandle_t;
static SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t *s) { *s = 0; return s; }
static void xSemaphoreTake(SemaphoreHandle_t s, unsigned wait) {
    assert(s && !*s && wait == portMAX_DELAY);
    *s = 1;
}
static void xSemaphoreGive(SemaphoreHandle_t s) { assert(*s); *s = 0; }
#define ESP_OTA_IMG_PENDING_VERIFY 1
typedef int esp_sntp_config_t, esp_ota_img_states_t;
static unsigned calls, checks, installs;
static bool fail_create;
static int64_t clock_us;
static void (*pending)(void *);
static int xTaskCreate(void (*fn)(void *),const char *name,int stack,void *arg,int priority,void *handle) {
    (void)name;(void)stack;(void)arg;(void)priority;(void)handle;
    if (fail_create) return 0;
    assert(!pending); pending=fn; ++calls; return pdPASS;
}
static void vTaskDelete(void *p) {(void)p;}
static int esp_netif_sntp_init(esp_sntp_config_t *p) {(void)p;return ESP_OK;}
static int esp_netif_sntp_sync_wait(int t) {(void)t;return ESP_OK;}
static const esp_partition_t running = {.address = 0x420000};
static int image_state, valid_calls, invalid_calls, restarts;
static esp_err_t image_state_result = ESP_ERR_NOT_SUPPORTED, valid_result = ESP_OK;
static int esp_ota_get_state_partition(const esp_partition_t *p,int *s) {
    assert(p == &running);
    if (image_state_result == ESP_OK) *s = image_state;
    return image_state_result;
}
static int esp_ota_mark_app_valid_cancel_rollback(void) {++valid_calls;return valid_result;}
static int esp_ota_mark_app_invalid_rollback_and_reboot(void) {++invalid_calls;return ESP_FAIL;}
static void esp_restart(void) {++restarts;}
typedef void (*esp_timer_handle_t)(void *);
typedef struct { esp_timer_handle_t callback; const char *name; } esp_timer_create_args_t;
static int esp_timer_create(const esp_timer_create_args_t *args, esp_timer_handle_t *timer) {
    *timer = args->callback; return ESP_OK;
}
static int esp_timer_start_once(esp_timer_handle_t timer, uint64_t delay) {
    assert(timer && delay == 30000000); return ESP_OK;
}
static int esp_timer_stop(esp_timer_handle_t timer) {assert(timer); return ESP_OK;}
static int esp_timer_delete(esp_timer_handle_t timer) {assert(timer); return ESP_OK;}
#include "meter_ota.c"
static meter_ota_progress_t test_progress;
void meter_ota_progress_reset(meter_ota_phase_t phase) {
    test_progress = (meter_ota_progress_t){ .phase = phase };
}
const char _binary_meter_ota_public_pem_start[]="fixture";
const esp_partition_t *esp_ota_get_running_partition(void) {return &running;}
const esp_app_desc_t *esp_app_get_description(void) {static esp_app_desc_t app;return &app;}
int64_t esp_timer_get_time(void) {return clock_us;}
esp_err_t meter_ota_check(const char *u,const char *k,const char *v,meter_ota_offer_t *o) {
    (void)u;(void)k;(void)v;(void)o;
    assert(*network_mutex);
    return ++checks == 1 ? ESP_ERR_NOT_FOUND : ESP_OK;
}
esp_err_t meter_ota_stage(const char *u,const meter_ota_offer_t *o) {
    (void)u;(void)o;
    assert(*network_mutex);
    ++installs;
    return ESP_FAIL;
}
static void run(void) {assert(pending);void (*fn)(void *)=pending;pending=NULL;fn(NULL);assert(!*network_mutex);}
int main(void) {
    assert(!meter_ota_take_success());
    meter_ota_begin_boot();
    fail_create=true;
    meter_ota_request(false);
    assert(!pending && atomic_load(&state)==FAILED && !installs);
    fail_create=false;
    meter_ota_on_network_ready();meter_ota_on_network_ready();assert(calls==1);run();
    clock_us=CONFIG_METER_OTA_CHECK_INTERVAL_HOURS * INT64_C(3600000000) - 1;
    meter_ota_on_network_ready();assert(!pending);
    ++clock_us;meter_ota_on_network_ready();run();assert(checks==2 && !installs);
    clock_us*=2;meter_ota_on_network_ready();assert(!pending && calls==2);
    meter_ota_request(true);run();assert(installs==1);
    printf("PASS: first connection, %d-hour limit, retain offer, install only after confirmation\n", CONFIG_METER_OTA_CHECK_INTERVAL_HOURS);
    meter_ota_begin_boot(); meter_ota_confirm_boot(false); assert(!boot_timer && !valid_calls && !invalid_calls && !restarts);
    image_state_result=ESP_OK;
    meter_ota_begin_boot(); meter_ota_confirm_boot(false); assert(!boot_timer && !valid_calls && !invalid_calls && !restarts);
    assert(!meter_ota_release_reportable());
    meter_ota_confirm_boot(true); assert(meter_ota_release_reportable());
    assert(!meter_ota_take_success());
    image_state=ESP_OTA_IMG_PENDING_VERIFY;
    meter_ota_begin_boot(); assert(!meter_ota_release_reportable());
    meter_ota_confirm_boot(true); assert(!boot_timer && valid_calls==1 && !invalid_calls && !restarts);
    assert(meter_ota_release_reportable());
    assert(meter_ota_take_success());
    assert(!meter_ota_take_success());
    meter_ota_confirm_boot(true);
    assert(!meter_ota_take_success());
    meter_ota_begin_boot(); meter_ota_confirm_boot(false); assert(valid_calls==1 && invalid_calls==1 && restarts==1);
    assert(!meter_ota_release_reportable());
    puts("PASS: existing image retained; pending boot accepted if healthy, rollback requested if unhealthy");
    valid_result=ESP_FAIL;
    meter_ota_begin_boot(); meter_ota_confirm_boot(true); assert(valid_calls==2 && invalid_calls==2 && restarts==2);
    assert(!meter_ota_take_success());
    puts("PASS: failed boot confirmation requests rollback and restarts when rollback call returns");
    meter_ota_begin_boot(); boot_timer(NULL); meter_ota_confirm_boot(true);
    assert(valid_calls==2 && invalid_calls==2 && restarts==3);
    assert(!meter_ota_release_reportable() && !meter_ota_take_success());
    puts("PASS: stalled first boot restarts while its slot is still pending and prevents late acceptance");
}
