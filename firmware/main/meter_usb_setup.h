#pragma once

#include "meter_config.h"

void meter_usb_setup_init(void);
void meter_usb_setup_enable(bool enabled);
bool meter_usb_setup_copy_identity(meter_config_t *config);
