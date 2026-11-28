#ifdef NDEBUG
#undef NDEBUG
#endif

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "meter_codex_usage.h"

#define NOW UINT64_C(1900000000)
#define PARSE(s, now, out) meter_codex_usage_parse((s), strlen(s), (now), (out))

static meter_codex_usage_t fixture(const char *path)
{
    char buffer[METER_CODEX_BODY_MAX];
    FILE *file = fopen(path, "rb");
    assert(file);
    const size_t size = fread(buffer, 1, sizeof(buffer), file);
    assert(!ferror(file) && feof(file) && fclose(file) == 0);
    meter_codex_usage_t usage;
    assert(meter_codex_usage_parse(buffer, size, NOW, &usage));
    return usage;
}

static void bad(const char *s, size_t size)
{
    meter_codex_usage_t usage = {.fetched_at_utc = NOW};
    assert(!meter_codex_usage_parse(s, size, 10, &usage));
    assert(usage.fetched_at_utc == NOW && usage.limit_count == 0);
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    meter_codex_usage_t usage = fixture(argv[1]);
    assert(usage.fetched_at_utc == NOW && usage.limit_count == 2);
    assert(strcmp(usage.plan, "plus") == 0);
    assert(strcmp(usage.limits[0].id, "codex") == 0);
    assert(strcmp(usage.limits[1].id, "synthetic-model-a") == 0);
    meter_codex_window_t primary = usage.limits[0].primary;
    meter_codex_window_t secondary = usage.limits[0].secondary;
    int remaining;
    uint64_t reset;
    assert(primary.duration_s == 18000 && primary.reset_at_utc == NOW + 1000);
    assert(secondary.duration_s == 604800 && secondary.reset_at_utc == NOW + 500000);
    assert(meter_codex_remaining(&primary, NOW, &remaining) && remaining == 61);
    assert(meter_codex_reset_in(&primary, NOW, &reset) && reset == 1000);
    assert(meter_codex_reset_in(&primary, NOW + 999, &reset) && reset == 1);
    assert(!meter_codex_reset_in(&primary, NOW + 1000, &reset) && reset == 1);
    assert(!meter_codex_reset_in(&primary, 0, &reset));
    assert(!meter_codex_remaining(&primary, 0, &remaining) && remaining == 61);
    assert(!meter_codex_remaining(&primary, NOW + 1000, &remaining) && remaining == 61);
    assert(meter_codex_remaining(&secondary, NOW + 1000, &remaining) && remaining == 0);
    primary = usage.limits[1].primary;
    assert(primary.duration_s == 3700 && primary.reset_at_utc == NOW + 300);
    assert(meter_codex_remaining(&primary, NOW, &remaining) && remaining == 100);
    assert(!usage.limits[1].secondary.present);

    usage = fixture(argv[2]);
    assert(!usage.plan[0] && usage.limit_count == 2);
    assert(!usage.limits[0].primary.present);
    secondary = usage.limits[0].secondary;
    assert(meter_codex_remaining(&secondary, NOW, &remaining) && remaining == 79);
    assert(secondary.duration_s == 0 && !meter_codex_reset_in(&secondary, NOW, &reset));
    primary = usage.limits[1].primary;
    assert(primary.present && primary.reset_at_utc == NOW);
    assert(!meter_codex_remaining(&primary, NOW - 1, &remaining));

    const char relative[] = "{\"rate_limit\":{\"primary_window\":{\"used_percent\":4e1,"
                            "\"reset_after_seconds\":50}}}";
    assert(PARSE(relative, 0, &usage));
    assert(usage.fetched_at_utc == 0 && usage.limits[0].primary.reset_at_utc == 0);
    assert(PARSE(relative, UINT64_MAX, &usage));
    assert(usage.limits[0].primary.reset_at_utc == 0);

#define EXTRA(id) "{\"metered_feature\":\"" id "\",\"rate_limit\":{\"primary_window\":{\"used_percent\":1}}}"
    const char extra_only[] = "{\"rate_limit\":null,\"additional_rate_limits\":["
                              EXTRA("a.v1") "," EXTRA("b") "," EXTRA("c") ","
                              EXTRA("d") "," EXTRA("e") "]}";
    assert(PARSE(extra_only, NOW, &usage) && usage.limit_count == METER_CODEX_LIMIT_MAX);
    assert(strcmp(usage.limits[0].id, "a.v1") == 0);
    assert(strcmp(usage.limits[METER_CODEX_LIMIT_MAX - 1].id, "d") == 0);

#define BODY(v) "{\"rate_limit\":{\"primary_window\":{\"used_percent\":" v "}}}"
    const char *invalid[] = {
        "[]", "{}", "{\"rate_limit\":null}", "{\"rate_limit\":{\"primary_window\":[]}}",
        "{\"rate_limit\":{\"primary_window\":{\"reset_at\":42}}}",
        BODY("null"), BODY("101"), BODY("-1"), BODY("1.5"), BODY("1e400"), BODY("\"20\""),
        BODY("00"), BODY("1."), BODY("1e"), BODY("1e+"), BODY("true"), BODY("1e2 +1"),
        BODY("42") "garbage", BODY("42") "\v", BODY("42") " {}", BODY("42") "\t]",
        BODY("42, \"used_percent\":12"), BODY("42, \"used_percen\\u0074\":12"),
        BODY("42, \"reset_at\":9007199254740992"), BODY("42, \"reset_at\":-4"),
        BODY("42, \"reset_after_seconds\":-1"), BODY("42, \"limit_window_seconds\":0"),
        BODY("42, \"limit_window_seconds\":4294967296"),
        BODY("42, \"used_percent\\u0000junk\":43"),
        "{\"rate_limit\":null,\"rate_limit\":{\"primary_window\":{\"used_percent\":1}}}",
        "{\"rate_limit\":{\"primary_window\":{\"used_percent\":1}},\"additional_rate_limits\":{}}",
        "{\"additional_rate_limits\":[" EXTRA("a") "," EXTRA("a") "]}",
    };
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        bad(invalid[i], strlen(invalid[i]));
    }
    const char embedded_nul[] = BODY("42") "\0";
    bad(embedded_nul, sizeof(embedded_nul) - 1);
    bad(BODY("42"), strlen(BODY("42")) - 1);
    bad("", 0);
    char boundary[METER_CODEX_BODY_MAX + 1];
    memcpy(boundary, BODY("42"), strlen(BODY("42")));
    memset(boundary + strlen(BODY("42")), ' ', sizeof(boundary) - strlen(BODY("42")));
    assert(meter_codex_usage_parse(boundary, METER_CODEX_BODY_MAX, NOW, &usage));
    bad(boundary, sizeof(boundary));
    const char deep[] = "{\"nest\":[[[[[[[[[[[[[[[[[[0]]]]]]]]]]]]]]]]]],"
                        "\"rate_limit\":{\"primary_window\":{\"used_percent\":42}}}";
    bad(deep, sizeof(deep) - 1);
    puts("Codex parser fixtures and failure cases passed");
    return 0;
}
