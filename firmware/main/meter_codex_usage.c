#include "meter_codex_usage.h"

#include <string.h>

#include "cJSON.h"

#define MAX_JSON_DEPTH 16
#define MAX_JSON_INTEGER UINT64_C(9007199254740991)

static bool whitespace(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static bool digit(char c)
{
    return c >= '0' && c <= '9';
}

/* cJSON uses strtod; check JSON number syntax before it can accept extensions. */
static bool skip_number(const char *body, size_t size, size_t *offset)
{
    size_t i = *offset;
    if (body[i] == '-') {
        ++i;
    }
    if (i == size || !digit(body[i])) {
        return false;
    }
    if (body[i++] != '0') {
        while (i < size && digit(body[i])) {
            ++i;
        }
    }
    if (i < size && body[i] == '.') {
        if (++i == size || !digit(body[i])) {
            return false;
        }
        while (++i < size && digit(body[i])) {
        }
    }
    if (i < size && (body[i] == 'e' || body[i] == 'E')) {
        ++i;
        if (i < size && (body[i] == '+' || body[i] == '-')) {
            ++i;
        }
        if (i == size || !digit(body[i])) {
            return false;
        }
        while (++i < size && digit(body[i])) {
        }
    }
    if (i < size && !whitespace(body[i]) && !strchr(",}]", body[i])) {
        return false;
    }
    *offset = i - 1;
    return true;
}

/* Cap cJSON recursion on the device stack; NULs cannot be represented in its strings. */
static bool body_is_bounded(const char *body, size_t size)
{
    unsigned depth = 0;
    bool quoted = false;
    for (size_t i = 0; i < size; ++i) {
        const unsigned char c = (unsigned char)body[i];
        if (c < 0x20 && (quoted || !whitespace((char)c))) {
            return false;
        }
        if (quoted && c == '\\') {
            if (++i == size || (unsigned char)body[i] < 0x20 ||
                (size - i >= 5 && memcmp(body + i, "u0000", 5) == 0)) {
                return false;
            }
        } else if (c == '"') {
            quoted = !quoted;
        } else if (!quoted) {
            if ((c == '[' || c == '{') && ++depth > MAX_JSON_DEPTH) {
                return false;
            }
            if (c == ']' || c == '}') {
                if (depth == 0) {
                    return false;
                }
                --depth;
            }
            if ((c == '-' || digit((char)c)) && !skip_number(body, size, &i)) {
                return false;
            }
        }
    }
    return !quoted && depth == 0;
}

static const cJSON *field(const cJSON *object, const char *key, bool *valid)
{
    const cJSON *found = NULL;
    for (const cJSON *item = object->child; item; item = item->next) {
        if (strcmp(item->string, key) == 0) {
            if (found) {
                *valid = false;
                break;
            }
            found = item;
        }
    }
    return cJSON_IsNull(found) ? NULL : found;
}

static bool copy_identifier(const cJSON *item, char out[METER_CODEX_NAME_MAX])
{
    if (!cJSON_IsString(item)) {
        return false;
    }
    const char *name = item->valuestring;
    const size_t length = strspn(name,
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-");
    if (length == 0 || length >= METER_CODEX_NAME_MAX || name[length] != '\0') {
        return false;
    }
    memcpy(out, name, length + 1);
    return true;
}

static uint64_t integer(const cJSON *item, uint64_t min, uint64_t max,
                        uint64_t missing, bool *valid)
{
    if (!item) {
        return missing;
    }
    const double n = item->valuedouble;
    if (cJSON_IsNumber(item) && n >= (double)min && n <= (double)max &&
        (double)(uint64_t)n == n) {
        return (uint64_t)n;
    }
    *valid = false;
    return missing;
}

static bool parse_window(const cJSON *item, uint64_t fetched_at, meter_codex_window_t *out)
{
    *out = (meter_codex_window_t){.used_percent = -1};
    if (!item) {
        return true;
    }
    if (!cJSON_IsObject(item)) {
        return false;
    }
    bool valid = true;
    const uint64_t used = integer(field(item, "used_percent", &valid), 0, 100, UINT64_MAX, &valid);
    const uint64_t duration = integer(field(item, "limit_window_seconds", &valid),
                                      1, UINT32_MAX, 0, &valid);
    const uint64_t reset_at = integer(field(item, "reset_at", &valid),
                                      1, MAX_JSON_INTEGER, 0, &valid);
    const uint64_t reset_after = integer(field(item, "reset_after_seconds", &valid),
                                         0, UINT32_MAX, UINT64_MAX, &valid);
    out->present = true;
    out->used_percent = used == UINT64_MAX ? -1 : (int)used;
    out->duration_s = (uint32_t)duration;
    out->reset_at_utc = reset_at;
    if (!reset_at && fetched_at && reset_after <= UINT32_MAX &&
        reset_after <= UINT64_MAX - fetched_at) {
        out->reset_at_utc = fetched_at + reset_after;
    }
    return valid;
}

static bool parse_limit(const cJSON *item, const char *id, meter_codex_usage_t *out,
                        bool *has_percent)
{
    if (!item) {
        return true;
    }
    if (!cJSON_IsObject(item)) {
        return false;
    }
    bool valid = true;
    const cJSON *primary = field(item, "primary_window", &valid);
    const cJSON *secondary = field(item, "secondary_window", &valid);
    meter_codex_limit_t limit = {0};
    if (!valid || !parse_window(primary, out->fetched_at_utc, &limit.primary) ||
        !parse_window(secondary, out->fetched_at_utc, &limit.secondary)) {
        return false;
    }
    if (!primary && !secondary) {
        return true;
    }
    for (size_t i = 0; i < out->limit_count; ++i) {
        if (strcmp(out->limits[i].id, id) == 0) {
            return false;
        }
    }
    strcpy(limit.id, id);
    *has_percent |= limit.primary.used_percent >= 0 || limit.secondary.used_percent >= 0;
    out->limits[out->limit_count++] = limit;
    return true;
}

static bool parse_snapshot(const cJSON *root, meter_codex_usage_t *out)
{
    bool valid = true;
    bool has_percent = false;
    const cJSON *plan = field(root, "plan_type", &valid);
    const cJSON *main = field(root, "rate_limit", &valid);
    const cJSON *extras = field(root, "additional_rate_limits", &valid);
    (void)copy_identifier(plan, out->plan);
    if (!valid || !parse_limit(main, "codex", out, &has_percent) ||
        (extras && !cJSON_IsArray(extras))) {
        return false;
    }
    const cJSON *extra;
    cJSON_ArrayForEach(extra, extras) {
        // shortcut: retain the first buckets that fit, expand after measuring larger replies.
        if (out->limit_count == METER_CODEX_LIMIT_MAX) {
            break;
        }
        if (!cJSON_IsObject(extra)) {
            return false;
        }
        const cJSON *limit = field(extra, "rate_limit", &valid);
        const cJSON *feature = field(extra, "metered_feature", &valid);
        char id[METER_CODEX_NAME_MAX];
        if (!valid || (limit && (!cJSON_IsObject(limit) || !cJSON_IsString(feature)))) {
            return false;
        }
        if (limit && copy_identifier(feature, id) && strcmp(id, "codex") != 0 &&
            !parse_limit(limit, id, out, &has_percent)) {
            return false;
        }
    }
    return has_percent;
}

bool meter_codex_usage_parse(const char *body, size_t size, uint64_t fetched_at_utc,
                            meter_codex_usage_t *out)
{
    if (!body || !out || !size || size > METER_CODEX_BODY_MAX || !body_is_bounded(body, size)) {
        return false;
    }
    const char *end = NULL;
    cJSON *root = cJSON_ParseWithLengthOpts(body, size, &end, false);
    if (!root) {
        return false;
    }
    while (end < body + size && whitespace(*end)) {
        ++end;
    }
    meter_codex_usage_t parsed = {.fetched_at_utc = fetched_at_utc};
    const bool success = end == body + size && cJSON_IsObject(root) && parse_snapshot(root, &parsed);
    cJSON_Delete(root);
    if (success) {
        *out = parsed;
    }
    return success;
}

bool meter_codex_remaining(const meter_codex_window_t *window, uint64_t now_utc, int *out)
{
    if (!window->present || window->used_percent < 0 ||
        (window->reset_at_utc && (!now_utc || now_utc >= window->reset_at_utc))) {
        return false;
    }
    *out = 100 - window->used_percent;
    return true;
}

bool meter_codex_reset_in(const meter_codex_window_t *window, uint64_t now_utc, uint64_t *out)
{
    if (!window->present || !now_utc || window->reset_at_utc <= now_utc) {
        return false;
    }
    *out = window->reset_at_utc - now_utc;
    return true;
}
