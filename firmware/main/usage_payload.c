#include "usage_payload.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "freertos/task.h"

#define HOST_REFRESH_FALLBACK_SECONDS 60

static int clamp_percent(int value)
{
    if (value < 0) {
        return 0;
    }
    if (value > 100) {
        return 100;
    }
    return value;
}

static int json_int(const cJSON *object, const char *name, int fallback)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, name);
    return cJSON_IsNumber(item) ? item->valueint : fallback;
}

static void json_string_copy(const cJSON *object, const char *name, char *target, size_t size,
                             const char *fallback)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(object, name);
    const char *value = cJSON_IsString(item) && item->valuestring ? item->valuestring : fallback;
    snprintf(target, size, "%s", value ? value : "");
}

bool meter_usage_payload_parse(const char *json, usage_snapshot_t *result)
{
    if (!json || !result) {
        return false;
    }

    bool success = false;
    const char *parse_end = NULL;
    cJSON *root = cJSON_ParseWithOpts(json, &parse_end, true);
    if (!root) {
        return false;
    }

    const cJSON *version = cJSON_GetObjectItemCaseSensitive(root, "v");
    if (!cJSON_IsNumber(version) || version->valueint != 1) {
        goto cleanup;
    }

    const cJSON *preferred = cJSON_GetObjectItemCaseSensitive(root, "preferred");
    const cJSON *primary =
        cJSON_IsObject(preferred) ? cJSON_GetObjectItemCaseSensitive(preferred, "primary") : NULL;
    if (!cJSON_IsObject(primary)) {
        goto cleanup;
    }

    const cJSON *used_item = cJSON_GetObjectItemCaseSensitive(primary, "used");
    const cJSON *remaining_item = cJSON_GetObjectItemCaseSensitive(primary, "remaining");
    bool has_used = cJSON_IsNumber(used_item);
    bool has_remaining = cJSON_IsNumber(remaining_item);
    if (!has_used && !has_remaining) {
        goto cleanup;
    }

    memset(result, 0, sizeof(*result));
    result->valid = true;
    const cJSON *status = cJSON_GetObjectItemCaseSensitive(root, "status");
    result->link_state =
        cJSON_IsString(status) && status->valuestring &&
                strcmp(status->valuestring, "ok") == 0
            ? METER_LINK_LIVE
            : METER_LINK_STALE;
    result->used =
        has_used ? clamp_percent(used_item->valueint)
                 : 100 - clamp_percent(remaining_item->valueint);
    result->remaining =
        has_remaining ? clamp_percent(remaining_item->valueint) : 100 - result->used;
    result->window_mins = json_int(primary, "windowMins", 0);
    result->resets_in = json_int(primary, "resetsIn", -1);
    result->next_poll_in = json_int(root, "nextPollIn", HOST_REFRESH_FALLBACK_SECONDS);
    result->extra_remaining = -1;
    result->extra_resets_in = -1;
    const cJSON *captured_at = cJSON_GetObjectItemCaseSensitive(root, "capturedAt");
    result->captured_at = cJSON_IsNumber(captured_at) ? (int64_t)captured_at->valuedouble : 0;
    result->received_tick = xTaskGetTickCount();
    result->freshness_tick = result->received_tick;

    const cJSON *plan_label = cJSON_GetObjectItemCaseSensitive(root, "planLabel");
    if (cJSON_IsString(plan_label) && plan_label->valuestring && plan_label->valuestring[0]) {
        snprintf(result->plan, sizeof(result->plan), "%s", plan_label->valuestring);
    } else {
        json_string_copy(root, "plan", result->plan, sizeof(result->plan), "");
    }
    snprintf(result->extra_name, sizeof(result->extra_name), "ADDITIONAL LIMIT");

    const cJSON *extras = cJSON_GetObjectItemCaseSensitive(root, "extras");
    const cJSON *extra = cJSON_IsArray(extras) ? cJSON_GetArrayItem(extras, 0) : NULL;
    if (cJSON_IsObject(extra)) {
        json_string_copy(extra, "name", result->extra_name, sizeof(result->extra_name), "EXTRA");
        const cJSON *extra_primary = cJSON_GetObjectItemCaseSensitive(extra, "primary");
        if (cJSON_IsObject(extra_primary)) {
            const cJSON *extra_remaining =
                cJSON_GetObjectItemCaseSensitive(extra_primary, "remaining");
            const cJSON *extra_used = cJSON_GetObjectItemCaseSensitive(extra_primary, "used");
            if (cJSON_IsNumber(extra_remaining)) {
                result->extra_remaining = clamp_percent(extra_remaining->valueint);
                result->extra_resets_in = json_int(extra_primary, "resetsIn", -1);
            } else if (cJSON_IsNumber(extra_used)) {
                result->extra_remaining = 100 - clamp_percent(extra_used->valueint);
                result->extra_resets_in = json_int(extra_primary, "resetsIn", -1);
            }
        }
    }

    success = true;

cleanup:
    cJSON_Delete(root);
    return success;
}
