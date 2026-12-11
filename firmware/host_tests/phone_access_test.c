#include <assert.h>
#include <string.h>
#include "meter_phone_access.h"

int main(void)
{
    meter_phone_access_t state = {0};
    const uint8_t phone[32] = {2}, other[32] = {3}, empty[32] = {0};
    assert(!meter_phone_allowed(&state, 0, empty));
    assert(!meter_phone_open(&state, 0, NULL));
    const char blank[5] = "", short_pin[5] = "123";
    assert(!meter_phone_open(&state, 0, blank));
    assert(!meter_phone_open(&state, 0, short_pin));
    assert(!meter_phone_open(&state, 0, "12345"));
    assert(!meter_phone_open(&state, 0, "12x4"));
    assert(!meter_phone_open(&state, -1, "0042"));
    assert(!meter_phone_open(&state, INT64_MAX, "0042"));
    assert(meter_phone_open(&state, 0, "0042"));
    assert(!strcmp(state.pin, "0042"));
    assert(!meter_phone_claim(&state, 1, "0042", empty));
    assert(!meter_phone_claim(&state, 1, "0042", NULL));
    assert(!meter_phone_claim(&state, 10, "0043", phone));
    assert(!meter_phone_claim(&state, 11, "0044", phone));
    assert(meter_phone_claim(&state, 89, "0042", phone));
    assert(!meter_phone_claim(&state, 89, "0042", other));
    assert(meter_phone_allowed(&state, 89, phone));
    assert(!meter_phone_allowed(&state, 100, other));
    assert(meter_phone_allowed(&state, 688, phone));
    assert(!meter_phone_allowed(&state, 689, phone));
    assert(meter_phone_open(&state, 700, "0000"));
    assert(!meter_phone_claim(&state, 790, "0000", phone));
    assert(meter_phone_open(&state, 800, "0042"));
    for (int i = 0; i < 3; i++)
        assert(!meter_phone_claim(&state, 801, "0043", phone));
    assert(!meter_phone_claim(&state, 802, "0042", phone));
    assert(!meter_phone_claim(&state, 900, "0042", phone));
    assert(meter_phone_open(&state, 901, "0042"));
    assert(meter_phone_claim(&state, 901, "0042", phone));
    assert(meter_phone_open(&state, 902, "0000"));
    assert(!meter_phone_allowed(&state, 902, phone));
    assert(meter_phone_claim(&state, 902, "0000", other));
    meter_phone_close(&state);
    assert(!meter_phone_allowed(&state, 903, other));
    assert(!meter_phone_claim(&state, 903, "0000", phone));
}
