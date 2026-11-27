#include <assert.h>
#include <stdio.h>

#include "meter_config_requirements.h"

int main(void)
{
    const char *token = "01234567890123456789012345678901";

    assert(meter_config_required_fields_present("", token, "", "", true));
    assert(!meter_config_required_fields_present("", "", "", "", true));

    assert(!meter_config_required_fields_present("", token, "host-id1", "", false));
    assert(!meter_config_required_fields_present("WiFi", token, "", "", false));
    assert(meter_config_required_fields_present("WiFi", token, "host-id1", "", false));
    assert(meter_config_required_fields_present("WiFi", token, "", "192.168.1.2", false));

    puts("meter config requirement tests passed");
    return 0;
}
