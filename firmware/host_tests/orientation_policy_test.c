#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "meter_orientation_policy.h"

static const meter_orientation_policy_config_t CONFIG = {
    .threshold_mg = 650,
    .dominance_margin_mg = 120,
    .stable_ms = 600,
    .maximum_sample_gap_ms = 150,
    .ambiguity_grace_ms = 150,
    .minimum_samples = 6,
};

static unsigned feed(
    meter_orientation_policy_t *policy,
    int32_t x_mg,
    int32_t y_mg,
    int32_t z_mg,
    uint32_t start_ms,
    unsigned samples,
    meter_rotation_t expected)
{
    unsigned events = 0;
    uint32_t now_ms = start_ms;
    for (unsigned index = 0; index < samples; ++index) {
        meter_rotation_t committed = METER_ROTATION_INVALID;
        if (meter_orientation_policy_update(
                policy, x_mg, y_mg, z_mg, now_ms, &committed)) {
            assert(committed == expected);
            ++events;
        }
        now_ms += 50;
    }
    return events;
}

static void test_four_directions(void)
{
    meter_orientation_policy_t policy;

    meter_orientation_policy_init(&policy, METER_ROTATION_0, &CONFIG);
    assert(feed(&policy, -1000, 0, 0, 0, 20, METER_ROTATION_90) == 1);
    assert(feed(&policy, -1000, 0, 0, 1000, 20, METER_ROTATION_90) == 0);

    meter_orientation_policy_init(&policy, METER_ROTATION_0, &CONFIG);
    assert(feed(&policy, 0, -1000, 0, 0, 20, METER_ROTATION_180) == 1);

    meter_orientation_policy_init(&policy, METER_ROTATION_0, &CONFIG);
    assert(feed(&policy, 1000, 0, 0, 0, 20, METER_ROTATION_270) == 1);

    meter_orientation_policy_init(&policy, METER_ROTATION_180, &CONFIG);
    assert(feed(&policy, 0, 1000, 0, 0, 20, METER_ROTATION_0) == 1);
}

static void test_first_stable_direction_has_no_default(void)
{
    meter_orientation_policy_t policy;
    meter_orientation_policy_init(&policy, METER_ROTATION_INVALID, &CONFIG);
    assert(feed(&policy, 0, 1000, 0, 0, 20, METER_ROTATION_0) == 1);
}

static void test_qmi_direction_is_aligned_with_display(void)
{
    assert(meter_rotation_from_qmi(METER_ROTATION_0) == METER_ROTATION_90);
    assert(meter_rotation_from_qmi(METER_ROTATION_90) == METER_ROTATION_180);
    assert(meter_rotation_from_qmi(METER_ROTATION_180) == METER_ROTATION_270);
    assert(meter_rotation_from_qmi(METER_ROTATION_270) == METER_ROTATION_0);
    assert(meter_rotation_from_qmi(METER_ROTATION_INVALID) == METER_ROTATION_INVALID);
}

static void test_uncertain_positions_hold(void)
{
    meter_orientation_policy_t policy;
    meter_orientation_policy_init(&policy, METER_ROTATION_0, &CONFIG);

    assert(feed(&policy, 0, 0, 1000, 0, 40, METER_ROTATION_INVALID) == 0);
    assert(feed(&policy, 700, 700, 0, 2000, 40, METER_ROTATION_INVALID) == 0);
    assert(feed(&policy, 1500, 0, 0, 4000, 40, METER_ROTATION_INVALID) == 0);
    assert(feed(&policy, 200, 0, 0, 6000, 40, METER_ROTATION_INVALID) == 0);
}

static void test_candidate_must_restart_after_interruption(void)
{
    meter_orientation_policy_t policy;
    meter_orientation_policy_init(&policy, METER_ROTATION_0, &CONFIG);

    assert(feed(&policy, -1000, 0, 0, 0, 10, METER_ROTATION_90) == 0);
    assert(feed(&policy, 0, 0, 1000, 500, 5, METER_ROTATION_INVALID) == 0);
    assert(feed(&policy, -1000, 0, 0, 750, 10, METER_ROTATION_90) == 0);
    assert(feed(&policy, -1000, 0, 0, 1250, 8, METER_ROTATION_90) == 1);
}

static void test_timestamp_wrap(void)
{
    meter_orientation_policy_t policy;
    meter_orientation_policy_init(&policy, METER_ROTATION_0, &CONFIG);
    assert(feed(
               &policy, 0, -1000, 0, UINT32_MAX - 300U, 20,
               METER_ROTATION_180) == 1);
}

static void test_sparse_samples_do_not_count_as_stable(void)
{
    meter_orientation_policy_t policy;
    meter_orientation_policy_init(&policy, METER_ROTATION_0, &CONFIG);

    for (uint32_t now_ms = 0; now_ms <= 1000; now_ms += 200) {
        meter_rotation_t committed = METER_ROTATION_INVALID;
        assert(!meter_orientation_policy_update(
            &policy, -1000, 0, 0, now_ms, &committed));
    }
    assert(feed(&policy, -1000, 0, 0, 1200, 13, METER_ROTATION_90) == 1);
}

static void test_short_diagonal_jitter_is_tolerated(void)
{
    meter_orientation_policy_t policy;
    meter_orientation_policy_init(&policy, METER_ROTATION_0, &CONFIG);

    assert(feed(&policy, -700, -500, 0, 0, 5, METER_ROTATION_90) == 0);
    assert(feed(&policy, -700, -650, 0, 250, 3, METER_ROTATION_INVALID) == 0);
    assert(feed(&policy, -700, -500, 0, 400, 6, METER_ROTATION_90) == 1);
}

static void test_long_diagonal_position_restarts_candidate(void)
{
    meter_orientation_policy_t policy;
    meter_orientation_policy_init(&policy, METER_ROTATION_0, &CONFIG);

    assert(feed(&policy, -700, -500, 0, 0, 5, METER_ROTATION_90) == 0);
    assert(feed(&policy, -700, -650, 0, 250, 7, METER_ROTATION_INVALID) == 0);
    assert(feed(&policy, -700, -500, 0, 600, 10, METER_ROTATION_90) == 0);
    assert(feed(&policy, -700, -500, 0, 1100, 5, METER_ROTATION_90) == 1);
}

int main(void)
{
    test_four_directions();
    test_first_stable_direction_has_no_default();
    test_qmi_direction_is_aligned_with_display();
    test_uncertain_positions_hold();
    test_candidate_must_restart_after_interruption();
    test_timestamp_wrap();
    test_sparse_samples_do_not_count_as_stable();
    test_short_diagonal_jitter_is_tolerated();
    test_long_diagonal_position_restarts_candidate();
    puts("orientation policy tests passed");
    return 0;
}
