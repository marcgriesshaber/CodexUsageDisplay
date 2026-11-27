#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "meter_activity_policy.h"

#define IDLE_MS 60000U

static void dim_and_commit(meter_activity_policy_t *policy, uint32_t now_ms)
{
    assert(meter_activity_policy_on_timer(policy, now_ms, IDLE_MS) ==
           METER_ACTIVITY_DIM);
    meter_activity_policy_commit(policy, METER_ACTIVITY_DIM);
    assert(meter_activity_policy_is_dimmed(policy));
}

static void test_active_touch_interacts(void)
{
    meter_activity_policy_t policy;
    meter_activity_policy_init(&policy, 1000);

    assert(meter_activity_policy_on_touch(&policy, 2000) ==
           METER_ACTIVITY_INTERACT);
    assert(!meter_activity_policy_is_dimmed(&policy));
}

static void test_touch_only_wake_is_consumed(void)
{
    meter_activity_policy_t policy;
    meter_activity_policy_init(&policy, 0);
    dim_and_commit(&policy, IDLE_MS);

    assert(meter_activity_policy_on_touch(&policy, IDLE_MS + 1) ==
           METER_ACTIVITY_WAKE);
    meter_activity_policy_commit(&policy, METER_ACTIVITY_WAKE);
    assert(meter_activity_policy_on_touch(&policy, IDLE_MS + 2) ==
           METER_ACTIVITY_INTERACT);
}

static void test_motion_wake_allows_next_touch(void)
{
    meter_activity_policy_t policy;
    meter_activity_policy_init(&policy, 0);
    dim_and_commit(&policy, IDLE_MS);

    assert(meter_activity_policy_on_motion(&policy, IDLE_MS + 1) ==
           METER_ACTIVITY_WAKE);
    meter_activity_policy_commit(&policy, METER_ACTIVITY_WAKE);
    assert(meter_activity_policy_on_touch(&policy, IDLE_MS + 2) ==
           METER_ACTIVITY_INTERACT);
}

static void test_continuous_motion_defers_dimming(void)
{
    meter_activity_policy_t policy;
    meter_activity_policy_init(&policy, 0);

    for (uint32_t now_ms = 50000; now_ms <= 250000; now_ms += 50000) {
        assert(meter_activity_policy_on_motion(&policy, now_ms) ==
               METER_ACTIVITY_NONE);
        if (now_ms < 250000) {
            assert(meter_activity_policy_on_timer(
                       &policy, now_ms + 49999, IDLE_MS) ==
                   METER_ACTIVITY_NONE);
        }
    }

    assert(meter_activity_policy_on_timer(&policy, 309999, IDLE_MS) ==
           METER_ACTIVITY_NONE);
    assert(meter_activity_policy_on_timer(&policy, 310000, IDLE_MS) ==
           METER_ACTIVITY_DIM);
}

static void test_active_touch_restarts_timeout(void)
{
    meter_activity_policy_t policy;
    meter_activity_policy_init(&policy, 0);

    assert(meter_activity_policy_on_touch(&policy, IDLE_MS - 1) ==
           METER_ACTIVITY_INTERACT);
    assert(meter_activity_policy_on_timer(
               &policy, (IDLE_MS * 2) - 2, IDLE_MS) == METER_ACTIVITY_NONE);
    assert(meter_activity_policy_on_timer(
               &policy, (IDLE_MS * 2) - 1, IDLE_MS) == METER_ACTIVITY_DIM);
}

static void test_motion_wake_restarts_full_timeout(void)
{
    meter_activity_policy_t policy;
    meter_activity_policy_init(&policy, 0);
    dim_and_commit(&policy, IDLE_MS);

    assert(meter_activity_policy_on_motion(&policy, 70000) ==
           METER_ACTIVITY_WAKE);
    meter_activity_policy_commit(&policy, METER_ACTIVITY_WAKE);
    assert(meter_activity_policy_on_timer(&policy, 129999, IDLE_MS) ==
           METER_ACTIVITY_NONE);
    assert(meter_activity_policy_on_timer(&policy, 130000, IDLE_MS) ==
           METER_ACTIVITY_DIM);
}

static void test_activity_near_deadline_restarts_timeout(void)
{
    meter_activity_policy_t policy;
    meter_activity_policy_init(&policy, 0);

    assert(meter_activity_policy_on_timer(&policy, IDLE_MS - 1, IDLE_MS) ==
           METER_ACTIVITY_NONE);
    assert(meter_activity_policy_on_motion(&policy, IDLE_MS - 1) ==
           METER_ACTIVITY_NONE);
    assert(meter_activity_policy_on_timer(
               &policy, (IDLE_MS * 2) - 2, IDLE_MS) == METER_ACTIVITY_NONE);
    assert(meter_activity_policy_on_timer(
               &policy, (IDLE_MS * 2) - 1, IDLE_MS) == METER_ACTIVITY_DIM);
}

static void test_disabled_timeout_never_dims(void)
{
    meter_activity_policy_t policy;
    meter_activity_policy_init(&policy, 0);
    assert(meter_activity_policy_on_timer(&policy, UINT32_MAX, 0) ==
           METER_ACTIVITY_NONE);
}

static void test_hardware_failures_require_no_commit(void)
{
    meter_activity_policy_t policy;
    meter_activity_policy_init(&policy, 0);

    assert(meter_activity_policy_on_timer(&policy, IDLE_MS, IDLE_MS) ==
           METER_ACTIVITY_DIM);
    assert(!meter_activity_policy_is_dimmed(&policy));
    assert(meter_activity_policy_on_timer(&policy, IDLE_MS + 1, IDLE_MS) ==
           METER_ACTIVITY_DIM);

    meter_activity_policy_commit(&policy, METER_ACTIVITY_DIM);
    assert(meter_activity_policy_on_motion(&policy, IDLE_MS + 2) ==
           METER_ACTIVITY_WAKE);
    assert(meter_activity_policy_is_dimmed(&policy));
    assert(meter_activity_policy_on_touch(&policy, IDLE_MS + 3) ==
           METER_ACTIVITY_WAKE);
}

static void test_timestamp_wrap(void)
{
    meter_activity_policy_t policy;
    const uint32_t start_ms = UINT32_MAX - 1000U;
    meter_activity_policy_init(&policy, start_ms);

    assert(meter_activity_policy_on_timer(&policy, 58998U, IDLE_MS) ==
           METER_ACTIVITY_NONE);
    assert(meter_activity_policy_on_timer(&policy, 58999U, IDLE_MS) ==
           METER_ACTIVITY_DIM);

    assert(meter_activity_policy_on_touch(&policy, 59000U) ==
           METER_ACTIVITY_INTERACT);
    assert(meter_activity_policy_on_timer(&policy, 118999U, IDLE_MS) ==
           METER_ACTIVITY_NONE);
    assert(meter_activity_policy_on_timer(&policy, 119000U, IDLE_MS) ==
           METER_ACTIVITY_DIM);
}

int main(void)
{
    test_active_touch_interacts();
    test_touch_only_wake_is_consumed();
    test_motion_wake_allows_next_touch();
    test_continuous_motion_defers_dimming();
    test_active_touch_restarts_timeout();
    test_motion_wake_restarts_full_timeout();
    test_activity_near_deadline_restarts_timeout();
    test_disabled_timeout_never_dims();
    test_hardware_failures_require_no_commit();
    test_timestamp_wrap();
    puts("activity policy tests passed");
    return 0;
}
