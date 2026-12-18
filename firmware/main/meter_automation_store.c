#include "meter_automation_store.h"
#include "nvs.h"

/* One versioned, canonical record: NVS replaces a blob atomically, then commits. */
bool meter_automation_save(meter_automation_t value)
{
    if (!meter_automation_valid(value)) return false;
    char record[64];
    int len = snprintf(record, sizeof(record), "1:%u-%u-%u-%u-%u-%u", value.enabled,
        value.start, value.end, value.cap, value.zone, value.seconds);
    nvs_handle_t handle;
    if (len <= 0 || (size_t)len >= sizeof(record)) return false;
    if (nvs_open("display", NVS_READWRITE, &handle) != ESP_OK) return false;
    esp_err_t err = nvs_set_blob(handle, DISPLAY_AUTOMATION, record, (size_t)len + 1);
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    return err == ESP_OK;
}

meter_automation_t meter_automation_load(void)
{
    meter_automation_t a = METER_AUTOMATION_DEFAULT, parsed;
    nvs_handle_t handle;
    if (nvs_open("display", NVS_READONLY, &handle) != ESP_OK) return a;
    char record[64] = {0};
    size_t size = sizeof(record);
    esp_err_t err = nvs_get_blob(handle, DISPLAY_AUTOMATION, record, &size);
    nvs_close(handle);
    if (err != ESP_OK || size < 3 || size > sizeof(record) || record[size-1] ||
        strlen(record) + 1 != size || strncmp(record, "1:", 2)) return a;
    const char *p = record + 2;
    if (!meter_automation_number(&p, &parsed.enabled, false) ||
        !meter_automation_number(&p, &parsed.start, false) ||
        !meter_automation_number(&p, &parsed.end, false) ||
        !meter_automation_number(&p, &parsed.cap, false) ||
        !meter_automation_number(&p, &parsed.zone, false) ||
        !meter_automation_number(&p, &parsed.seconds, true) || !meter_automation_valid(parsed)) return a;
    return parsed;
}
