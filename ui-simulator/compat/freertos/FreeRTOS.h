#pragma once

#include <stdint.h>

typedef uint32_t TickType_t;

#define configTICK_RATE_HZ 1000
#define portTICK_PERIOD_MS 1

#ifndef pdMS_TO_TICKS
#define pdMS_TO_TICKS(milliseconds) ((TickType_t)(milliseconds))
#endif
