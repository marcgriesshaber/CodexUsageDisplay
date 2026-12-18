#pragma once
#include "meter_automation.h"

#define DISPLAY_AUTOMATION "automation_v1"

meter_automation_t meter_automation_load(void);
bool meter_automation_save(meter_automation_t value);
