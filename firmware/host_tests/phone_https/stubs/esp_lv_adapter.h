#pragma once
#include "host.h"
#include <assert.h>

static bool display_busy, display_locked;
static inline esp_err_t esp_lv_adapter_lock(int32_t timeout_ms)
{
    (void)timeout_ms;
    if (display_busy || display_locked) return ESP_FAIL;
    display_locked = true;
    return ESP_OK;
}

static inline void esp_lv_adapter_unlock(void)
{
    assert(display_locked);
    display_locked = false;
}
