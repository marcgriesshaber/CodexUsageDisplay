#include <assert.h>
#include <stdio.h>

#include "transport_manager_policy.h"

static meter_transport_policy_t dual_transport_policy(void)
{
    meter_transport_policy_t policy = {0};
    policy.source_enabled[METER_SOURCE_WIFI] = true;
    policy.source_enabled[METER_SOURCE_BLE] = true;
    policy.source_state[METER_SOURCE_WIFI] = METER_LINK_OFFLINE;
    policy.source_state[METER_SOURCE_BLE] = METER_LINK_OFFLINE;
    return policy;
}

static void test_setup_outranks_cached_snapshot(void)
{
    meter_transport_policy_t policy = dual_transport_policy();
    policy.has_snapshot = true;
    policy.setup_active = true;
    policy.source_state[METER_SOURCE_WIFI] = METER_LINK_CONNECTING;
    assert(meter_transport_policy_aggregate(&policy) == METER_LINK_SETUP);
}

static void test_live_temporarily_outranks_setup(void)
{
    meter_transport_policy_t policy = dual_transport_policy();
    policy.has_snapshot = true;
    policy.setup_active = true;
    policy.source_state[METER_SOURCE_BLE] = METER_LINK_LIVE;
    assert(meter_transport_policy_aggregate(&policy) == METER_LINK_LIVE);

    /* Saved setup state becomes visible as soon as the other source drops. */
    policy.source_state[METER_SOURCE_BLE] = METER_LINK_OFFLINE;
    assert(meter_transport_policy_aggregate(&policy) == METER_LINK_SETUP);
}

static void test_stale_returns_after_setup_closes(void)
{
    meter_transport_policy_t policy = dual_transport_policy();
    policy.has_snapshot = true;
    policy.setup_active = true;
    assert(meter_transport_policy_aggregate(&policy) == METER_LINK_SETUP);

    policy.setup_active = false;
    assert(meter_transport_policy_aggregate(&policy) == METER_LINK_STALE);
}

int main(void)
{
    test_setup_outranks_cached_snapshot();
    test_live_temporarily_outranks_setup();
    test_stale_returns_after_setup_closes();
    puts("transport manager policy tests passed");
    return 0;
}
