// Host stand-in for FreeRTOS.h: the types the HAL's lock headers name, and critical sections for one thread.
#pragma once
#include <cstdint>

using TickType_t = uint32_t;
using BaseType_t = int;
#define portMAX_DELAY 0xFFFFFFFFu

using portMUX_TYPE = int;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(mux) static_cast<void>(mux)
#define portEXIT_CRITICAL(mux) static_cast<void>(mux)
