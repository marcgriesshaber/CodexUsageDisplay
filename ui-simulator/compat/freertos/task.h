#pragma once

#include "freertos/FreeRTOS.h"

#include <SDL2/SDL.h>

static inline TickType_t xTaskGetTickCount(void)
{
    return (TickType_t)SDL_GetTicks();
}
