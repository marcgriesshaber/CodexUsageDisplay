#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "meter_motion_policy.h"

static const meter_motion_policy_config_t CONFIG = {
    .threshold_mg = 80,
    .maximum_sample_gap_ms = 150,
    .active_hold_ms = 1000,
};

static void test_first_sample_and_stationary_noise_are_quiet(void)
{
    meter_motion_policy_t policy;
    meter_motion_policy_init(&policy, &CONFIG);

    assert(!meter_motion_policy_update(&policy, 0, 0, 1000, 0));
    for (uint32_t now_ms = 50; now_ms <= 5000; now_ms += 50) {
        const int32_t jitter = (now_ms / 50U) % 2U == 0U ? 8 : -8;
        assert(!meter_motion_policy_update(
            &policy, jitter, -jitter, 1000 + jitter, now_ms));
    }
}

static void test_slow_bias_drift_is_adapted(void)
{
    meter_motion_policy_t positive;
    meter_motion_policy_init(&positive, &CONFIG);

    assert(!meter_motion_policy_update(&positive, 0, 0, 1000, 0));
    for (uint32_t index = 1; index <= 400; ++index) {
        assert(!meter_motion_policy_update(
            &positive, (int32_t)(index * 2U), 0, 1000,
            index * 50U));
    }
    assert(positive.baseline_x_mg > 600);

    meter_motion_policy_t negative;
    meter_motion_policy_init(&negative, &CONFIG);
    assert(!meter_motion_policy_update(&negative, 0, 0, 1000, 0));
    for (uint32_t index = 1; index <= 400; ++index) {
        assert(!meter_motion_policy_update(
            &negative, -(int32_t)(index * 2U), 0, 1000,
            index * 50U));
    }
    assert(negative.baseline_x_mg < -600);
}

static void test_accumulated_residual_detects_motion(void)
{
    meter_motion_policy_t policy;
    meter_motion_policy_init(&policy, &CONFIG);

    assert(!meter_motion_policy_update(&policy, 0, 0, 1000, 0));
    assert(!meter_motion_policy_update(&policy, 20, 0, 1000, 50));
    assert(!meter_motion_policy_update(&policy, 40, 0, 1000, 100));
    assert(!meter_motion_policy_update(&policy, 60, 0, 1000, 150));
    assert(!meter_motion_policy_update(&policy, 80, 0, 1000, 200));
    assert(meter_motion_policy_update(&policy, 100, 0, 1000, 250));
}

static void test_jerk_and_hold_boundary(void)
{
    meter_motion_policy_t policy;
    meter_motion_policy_init(&policy, &CONFIG);

    assert(!meter_motion_policy_update(&policy, 0, 0, 1000, 0));
    assert(meter_motion_policy_update(&policy, 100, 0, 995, 50));
    assert(meter_motion_policy_update(&policy, 0, 0, 1000, 100));
    for (uint32_t now_ms = 150; now_ms <= 1050; now_ms += 50) {
        assert(meter_motion_policy_update(&policy, 0, 0, 1000, now_ms));
    }
    assert(meter_motion_policy_update(&policy, 0, 0, 1000, 1099));
    assert(!meter_motion_policy_update(&policy, 0, 0, 1000, 1100));
}

static void test_new_motion_refreshes_hold(void)
{
    meter_motion_policy_t policy;
    meter_motion_policy_init(&policy, &CONFIG);

    assert(!meter_motion_policy_update(&policy, 0, 0, 1000, 0));
    assert(meter_motion_policy_update(&policy, 100, 0, 1000, 50));
    assert(meter_motion_policy_update(&policy, 0, 0, 1000, 100));
    for (uint32_t now_ms = 150; now_ms <= 850; now_ms += 50) {
        assert(meter_motion_policy_update(&policy, 0, 0, 1000, now_ms));
    }
    assert(meter_motion_policy_update(&policy, 100, 0, 1000, 900));
    assert(meter_motion_policy_update(&policy, 0, 0, 1000, 950));
    for (uint32_t now_ms = 1000; now_ms <= 1900; now_ms += 50) {
        assert(meter_motion_policy_update(&policy, 0, 0, 1000, now_ms));
    }
    assert(meter_motion_policy_update(&policy, 0, 0, 1000, 1949));
    assert(!meter_motion_policy_update(&policy, 0, 0, 1000, 1950));
}

static void test_periodic_motion_stays_active(void)
{
    meter_motion_policy_t policy;
    meter_motion_policy_init(&policy, &CONFIG);

    assert(!meter_motion_policy_update(&policy, 0, 0, 1000, 0));
    for (uint32_t now_ms = 50; now_ms <= 10000; now_ms += 50) {
        const int32_t x = (now_ms / 50U) % 2U == 0U ? 120 : -120;
        assert(meter_motion_policy_update(&policy, x, 0, 990, now_ms));
    }
}

static void test_new_pose_eventually_becomes_quiet(void)
{
    meter_motion_policy_t policy;
    meter_motion_policy_init(&policy, &CONFIG);

    assert(!meter_motion_policy_update(&policy, 0, 0, 1000, 0));
    uint32_t quiet_at_ms = 0;
    for (uint32_t index = 1; index <= 200; ++index) {
        const bool active = meter_motion_policy_update(
            &policy, 1000, 0, 0, index * 50U);
        if (!active && index > 1 && quiet_at_ms == 0) {
            quiet_at_ms = index * 50U;
        }
        if (quiet_at_ms != 0) {
            assert(!active);
        }
    }
    assert(quiet_at_ms != 0 && quiet_at_ms <= 8000);
    assert(!policy.active);
}

static void test_low_threshold_three_axis_pose_converges(void)
{
    const meter_motion_policy_config_t low_threshold_config = {
        .threshold_mg = 20,
        .maximum_sample_gap_ms = 150,
        .active_hold_ms = 1000,
    };
    meter_motion_policy_t policy;
    meter_motion_policy_init(&policy, &low_threshold_config);

    assert(!meter_motion_policy_update(&policy, 0, 0, 1000, 0));
    uint32_t quiet_at_ms = 0;
    for (uint32_t index = 1; index <= 300; ++index) {
        const bool active = meter_motion_policy_update(
            &policy, 577, 577, 577, index * 50U);
        if (!active && index > 1 && quiet_at_ms == 0) {
            quiet_at_ms = index * 50U;
        }
        if (quiet_at_ms != 0) {
            assert(!active);
        }
    }
    assert(quiet_at_ms != 0 && quiet_at_ms <= 10000);
    assert(!policy.active);
}

static void test_sample_gap_boundary(void)
{
    meter_motion_policy_t continuous;
    meter_motion_policy_init(&continuous, &CONFIG);
    assert(!meter_motion_policy_update(&continuous, 0, 0, 1000, 0));
    assert(meter_motion_policy_update(&continuous, 100, 0, 1000, 150));

    meter_motion_policy_t rebased;
    meter_motion_policy_init(&rebased, &CONFIG);
    assert(!meter_motion_policy_update(&rebased, 0, 0, 1000, 0));
    assert(!meter_motion_policy_update(&rebased, 100, 0, 1000, 151));
}

static void test_invalid_or_gapped_sample_cancels_active_hold(void)
{
    meter_motion_policy_t invalid;
    meter_motion_policy_init(&invalid, &CONFIG);
    assert(!meter_motion_policy_update(&invalid, 0, 0, 1000, 0));
    assert(meter_motion_policy_update(&invalid, 100, 0, 1000, 50));
    assert(!meter_motion_policy_update(&invalid, 5001, 0, 0, 100));
    assert(!invalid.active);
    assert(!meter_motion_policy_update(&invalid, 0, 0, 1000, 150));

    meter_motion_policy_t gapped;
    meter_motion_policy_init(&gapped, &CONFIG);
    assert(!meter_motion_policy_update(&gapped, 0, 0, 1000, 0));
    assert(meter_motion_policy_update(&gapped, 100, 0, 1000, 50));
    assert(!meter_motion_policy_update(&gapped, 0, 0, 1000, 201));
    assert(!gapped.active);
}

static void test_gap_and_invalid_sample_rebase_without_motion(void)
{
    meter_motion_policy_t policy;
    meter_motion_policy_init(&policy, &CONFIG);

    assert(!meter_motion_policy_update(&policy, 0, 0, 1000, 0));
    assert(!meter_motion_policy_update(&policy, 1000, 0, 0, 500));
    assert(!meter_motion_policy_update(&policy, 5001, 0, 0, 550));
    assert(!meter_motion_policy_update(&policy, 0, 1000, 0, 600));
}

static void test_dynamic_non_gravity_sample_detects_motion(void)
{
    meter_motion_policy_t policy;
    meter_motion_policy_init(&policy, &CONFIG);

    assert(!meter_motion_policy_update(&policy, 0, 0, 1000, 0));
    assert(meter_motion_policy_update(&policy, 0, 0, 500, 50));
}

static void test_exact_threshold_and_timestamp_wrap(void)
{
    meter_motion_policy_t policy;
    meter_motion_policy_init(&policy, &CONFIG);

    const uint32_t start_ms = UINT32_MAX - 100U;
    assert(!meter_motion_policy_update(&policy, 0, 0, 1000, start_ms));
    assert(meter_motion_policy_update(
        &policy, 80, 0, 1000, UINT32_MAX - 50U));
    assert(meter_motion_policy_update(&policy, 0, 0, 1000, 0));
    for (uint32_t now_ms = 50; now_ms <= 950; now_ms += 50) {
        assert(meter_motion_policy_update(&policy, 0, 0, 1000, now_ms));
    }
    assert(meter_motion_policy_update(&policy, 0, 0, 1000, 999));
    assert(!meter_motion_policy_update(&policy, 0, 0, 1000, 1000));
}

int main(void)
{
    test_first_sample_and_stationary_noise_are_quiet();
    test_slow_bias_drift_is_adapted();
    test_accumulated_residual_detects_motion();
    test_jerk_and_hold_boundary();
    test_new_motion_refreshes_hold();
    test_periodic_motion_stays_active();
    test_new_pose_eventually_becomes_quiet();
    test_low_threshold_three_axis_pose_converges();
    test_sample_gap_boundary();
    test_invalid_or_gapped_sample_cancels_active_hold();
    test_gap_and_invalid_sample_rebase_without_motion();
    test_dynamic_non_gravity_sample_detects_motion();
    test_exact_threshold_and_timestamp_wrap();
    puts("motion policy tests passed");
    return 0;
}
