#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "meter_account_selection.h"

static void set_account(usage_snapshot_t *snapshot, uint8_t index,
                        const char *id, const char *label, int remaining,
                        int64_t captured_at)
{
    usage_account_t *account = &snapshot->accounts[index];
    memset(account, 0, sizeof(*account));
    account->valid = true;
    account->link_state = METER_LINK_LIVE;
    account->used = 100 - remaining;
    account->remaining = remaining;
    account->window_mins = 10080;
    account->resets_in = 3600;
    account->extra_remaining = -1;
    account->extra_resets_in = -1;
    account->captured_at = captured_at;
    snprintf(account->id, sizeof(account->id), "%s", id);
    snprintf(account->label, sizeof(account->label), "%s", label);
    snprintf(account->plan, sizeof(account->plan), "PRO");
    snprintf(account->extra_name, sizeof(account->extra_name), "MODEL LIMIT");
}

static usage_snapshot_t two_accounts(void)
{
    usage_snapshot_t snapshot = {0};
    snapshot.account_count = 2;
    snapshot.source = METER_SOURCE_BLE;
    snapshot.next_poll_in = 60;
    set_account(&snapshot, 0, "primary", "personal.owner@example.com", 72, 100);
    set_account(&snapshot, 1, "work", "work.account@example.org", 41, 101);
    return snapshot;
}

static void test_selects_and_wraps(void)
{
    meter_account_selection_t selection;
    meter_account_selection_init(&selection);
    usage_snapshot_t snapshot = two_accounts();

    meter_account_selection_reconcile(&selection, &snapshot);
    assert(snapshot.selected_account == 0);
    assert(snapshot.remaining == 72);
    assert(strcmp(selection.selected_id, "primary") == 0);

    assert(meter_account_selection_step(&selection, &snapshot, 1));
    assert(snapshot.selected_account == 1);
    assert(snapshot.remaining == 41);
    assert(strcmp(selection.selected_id, "work") == 0);

    assert(meter_account_selection_step(&selection, &snapshot, 1));
    assert(snapshot.selected_account == 0);
    assert(meter_account_selection_step(&selection, &snapshot, -1));
    assert(snapshot.selected_account == 1);
}

static void test_stable_id_survives_refresh_and_reorder(void)
{
    meter_account_selection_t selection;
    meter_account_selection_init(&selection);
    usage_snapshot_t snapshot = two_accounts();
    meter_account_selection_reconcile(&selection, &snapshot);
    assert(meter_account_selection_step(&selection, &snapshot, 1));

    usage_snapshot_t refreshed = {0};
    refreshed.account_count = 2;
    refreshed.source = METER_SOURCE_WIFI;
    set_account(&refreshed, 0, "work", "work.account@example.org", 38, 200);
    set_account(&refreshed, 1, "primary", "personal.owner@example.com", 70, 201);
    meter_account_selection_reconcile(&selection, &refreshed);

    assert(refreshed.selected_account == 0);
    assert(refreshed.remaining == 38);
    assert(refreshed.source == METER_SOURCE_WIFI);
    assert(strcmp(selection.selected_id, "work") == 0);
}

static void test_missing_selection_falls_back_and_single_account_ignores_buttons(void)
{
    meter_account_selection_t selection;
    meter_account_selection_init(&selection);
    usage_snapshot_t snapshot = two_accounts();
    meter_account_selection_reconcile(&selection, &snapshot);
    assert(meter_account_selection_step(&selection, &snapshot, 1));

    usage_snapshot_t single = {0};
    single.account_count = 1;
    set_account(&single, 0, "primary", "personal.owner@example.com", 67, 300);
    meter_account_selection_reconcile(&selection, &single);
    assert(single.selected_account == 0);
    assert(strcmp(selection.selected_id, "primary") == 0);
    assert(!meter_account_selection_step(&selection, &single, 1));
    assert(!meter_account_selection_step(&selection, &single, -1));
    assert(single.remaining == 67);
}

static void test_legacy_payload_is_unchanged(void)
{
    meter_account_selection_t selection;
    meter_account_selection_init(&selection);
    usage_snapshot_t legacy = {
        .valid = true,
        .link_state = METER_LINK_LIVE,
        .remaining = 55,
        .account_count = 0,
    };
    meter_account_selection_reconcile(&selection, &legacy);
    assert(legacy.valid);
    assert(legacy.remaining == 55);
    assert(!meter_account_selection_step(&selection, &legacy, 1));
}

static void test_transport_failure_cannot_be_hidden_by_account_switch(void)
{
    meter_account_selection_t selection;
    meter_account_selection_init(&selection);
    usage_snapshot_t snapshot = two_accounts();
    meter_account_selection_reconcile(&selection, &snapshot);

    meter_account_selection_apply_transport_link(&snapshot, METER_LINK_OFFLINE);
    assert(snapshot.link_state == METER_LINK_OFFLINE);
    assert(meter_account_selection_step(&selection, &snapshot, 1));
    meter_account_selection_apply_transport_link(&snapshot, METER_LINK_OFFLINE);
    assert(snapshot.link_state == METER_LINK_OFFLINE);

    snapshot.accounts[1].link_state = METER_LINK_AUTH_REQUIRED;
    meter_account_selection_apply_transport_link(&snapshot, METER_LINK_LIVE);
    assert(snapshot.link_state == METER_LINK_AUTH_REQUIRED);
}

static void test_selected_account_keeps_its_own_freshness_age(void)
{
    meter_account_selection_t selection;
    meter_account_selection_init(&selection);
    usage_snapshot_t snapshot = two_accounts();
    snapshot.captured_at = 101;
    snapshot.freshness_tick = 200000;

    meter_account_selection_reconcile(&selection, &snapshot);

    assert(snapshot.captured_at == 100);
    assert(snapshot.freshness_tick == 199000);
    assert(meter_account_selection_step(&selection, &snapshot, 1));
    assert(snapshot.captured_at == 101);
    assert(snapshot.freshness_tick == 200000);
}

int main(void)
{
    test_selects_and_wraps();
    test_stable_id_survives_refresh_and_reorder();
    test_missing_selection_falls_back_and_single_account_ignores_buttons();
    test_legacy_payload_is_unchanged();
    test_transport_failure_cannot_be_hidden_by_account_switch();
    test_selected_account_keeps_its_own_freshness_age();
    puts("account selection tests passed");
    return 0;
}
