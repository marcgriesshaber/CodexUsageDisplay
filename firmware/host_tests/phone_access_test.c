#include <assert.h>
#include "meter_phone_access.h"

int main(void)
{
    meter_phone_access_t state = {0};
    const uint8_t qr[32] = {1}, phone[32] = {2}, other[32] = {3}, empty[32] = {0};
    assert(!meter_phone_allowed(&state, 0, empty));
    assert(!meter_phone_open(&state, 0, empty));
    assert(meter_phone_open(&state, 0, qr));
    assert(!meter_phone_claim(&state, 10, other, phone));
    assert(!meter_phone_claim(&state, 10, qr, qr));
    assert(meter_phone_claim(&state, 89, qr, phone));
    assert(!meter_phone_claim(&state, 89, qr, other));
    assert(!meter_phone_allowed(&state, 90, phone));
    assert(!meter_phone_confirm(&state, 90, other));
    assert(meter_phone_confirm(&state, 90, phone));
    assert(!meter_phone_allowed(&state, 100, qr));
    assert(!meter_phone_allowed(&state, 100, other));
    assert(meter_phone_allowed(&state, 689, phone));
    assert(!meter_phone_allowed(&state, 690, phone));
    assert(meter_phone_open(&state, 700, qr));
    assert(!meter_phone_claim(&state, 790, qr, phone));
    assert(meter_phone_open(&state, 800, qr));
    assert(meter_phone_claim(&state, 801, qr, phone));
    assert(!meter_phone_confirm(&state, 861, phone));
    assert(meter_phone_open(&state, 900, qr));
    assert(meter_phone_claim(&state, 900, qr, phone));
    assert(meter_phone_open(&state, 901, other));
    assert(!meter_phone_confirm(&state, 901, phone));
    meter_phone_close(&state);
    assert(!meter_phone_claim(&state, 902, other, phone));
}
