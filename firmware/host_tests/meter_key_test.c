#include <assert.h>
#include "meter_key.h"

int main(void)
{
    assert(meter_key_valid(METER_KEY_DEFAULT));
    assert(meter_key_valid("fst") && meter_key_valid("000"));
    assert(!meter_key_valid("np") && !meter_key_valid("np00"));
    assert(!meter_key_valid("xnp") && !meter_key_valid(NULL));
    meter_key_sequence_t seq = {0};
    assert(meter_key_release(&seq, 1, false, false) == 0);
    assert(meter_key_release(&seq, 900, true, true) == 1);
    assert(meter_key_release(&seq, 1000, false, true) == -1);
    assert(!meter_key_due(&seq, 1349));
    assert(meter_key_release(&seq, 1349, false, true) == 2);
    assert(!meter_key_due(&seq, 1500));
    assert(meter_key_release(&seq, UINT32_MAX - 100, false, true) == -1);
    assert(!meter_key_due(&seq, 248));
    assert(meter_key_due(&seq, 249));
    assert(!meter_key_due(&seq, 250));
    return 0;
}