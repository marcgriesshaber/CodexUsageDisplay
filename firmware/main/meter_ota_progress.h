#pragma once
#include "meter_ota.h"
/* Internal publication API. No network/flash calls while holding its lock. */
void meter_ota_progress_reset(meter_ota_phase_t phase);
