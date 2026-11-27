#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "meter_battery_policy.h"

static const meter_battery_policy_config_t CONFIG = {
    .critical_percent = 10,
    .low_percent = 20,
    .stale_after_ms = 30000,
};

static meter_battery_snapshot_t battery_at(int percent)
{
    const meter_battery_snapshot_t snapshot = {
        .valid = true,
        .battery_present = true,
        .charging = false,
        .vbus_present = false,
        .percent = percent,
        .voltage_mv = 3900,
        .sampled_at_ms = 1000,
    };
    return snapshot;
}

static meter_battery_presentation_t present(
    const meter_battery_snapshot_t *snapshot,
    uint32_t now_ms)
{
    return meter_battery_policy_present(snapshot, now_ms, &CONFIG);
}

static void test_level_boundaries(void)
{
    meter_battery_snapshot_t snapshot = battery_at(0);
    assert(present(&snapshot, 1000).state == METER_BATTERY_DISPLAY_CRITICAL);

    snapshot.percent = 10;
    assert(present(&snapshot, 1000).state == METER_BATTERY_DISPLAY_CRITICAL);

    snapshot.percent = 11;
    assert(present(&snapshot, 1000).state == METER_BATTERY_DISPLAY_LOW);

    snapshot.percent = 20;
    assert(present(&snapshot, 1000).state == METER_BATTERY_DISPLAY_LOW);

    snapshot.percent = 21;
    assert(present(&snapshot, 1000).state == METER_BATTERY_DISPLAY_NORMAL);
}

static void test_icon_boundaries(void)
{
    const struct {
        int percent;
        meter_battery_icon_t icon;
    } cases[] = {
        {0, METER_BATTERY_ICON_EMPTY},
        {10, METER_BATTERY_ICON_EMPTY},
        {11, METER_BATTERY_ICON_QUARTER},
        {25, METER_BATTERY_ICON_QUARTER},
        {26, METER_BATTERY_ICON_HALF},
        {50, METER_BATTERY_ICON_HALF},
        {51, METER_BATTERY_ICON_THREE_QUARTERS},
        {75, METER_BATTERY_ICON_THREE_QUARTERS},
        {76, METER_BATTERY_ICON_FULL},
        {100, METER_BATTERY_ICON_FULL},
    };

    for (size_t index = 0; index < sizeof(cases) / sizeof(cases[0]); ++index) {
        meter_battery_snapshot_t snapshot = battery_at(cases[index].percent);
        assert(present(&snapshot, 1000).icon == cases[index].icon);
    }
}

static void test_external_power_and_charge_states(void)
{
    meter_battery_snapshot_t snapshot = battery_at(45);
    snapshot.battery_present = false;
    snapshot.vbus_present = true;
    assert(
        present(&snapshot, 1000).state ==
        METER_BATTERY_DISPLAY_EXTERNAL_POWER);

    snapshot.vbus_present = false;
    assert(present(&snapshot, 1000).state == METER_BATTERY_DISPLAY_UNKNOWN);

    snapshot = battery_at(45);
    snapshot.charging = true;
    snapshot.vbus_present = true;
    assert(present(&snapshot, 1000).state == METER_BATTERY_DISPLAY_CHARGING);

    snapshot = battery_at(100);
    snapshot.vbus_present = true;
    assert(present(&snapshot, 1000).state == METER_BATTERY_DISPLAY_FULL);
}

static void test_invalid_and_stale_samples(void)
{
    meter_battery_snapshot_t snapshot = battery_at(-1);
    assert(present(&snapshot, 1000).state == METER_BATTERY_DISPLAY_UNKNOWN);

    snapshot.percent = 101;
    assert(present(&snapshot, 1000).state == METER_BATTERY_DISPLAY_UNKNOWN);

    snapshot = battery_at(50);
    snapshot.valid = false;
    assert(present(&snapshot, 1000).state == METER_BATTERY_DISPLAY_UNKNOWN);

    snapshot = battery_at(50);
    assert(
        present(&snapshot, 31000).state == METER_BATTERY_DISPLAY_NORMAL);
    assert(
        present(&snapshot, 31001).state == METER_BATTERY_DISPLAY_UNKNOWN);
}

static void test_timestamp_wrap(void)
{
    meter_battery_snapshot_t snapshot = battery_at(50);
    snapshot.sampled_at_ms = UINT32_MAX - 10U;
    assert(present(&snapshot, 10).state == METER_BATTERY_DISPLAY_NORMAL);
}

int main(void)
{
    test_level_boundaries();
    test_icon_boundaries();
    test_external_power_and_charge_states();
    test_invalid_and_stale_samples();
    test_timestamp_wrap();
    puts("battery policy tests passed");
    return 0;
}
