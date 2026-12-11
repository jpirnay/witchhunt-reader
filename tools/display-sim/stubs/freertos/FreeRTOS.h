// Host stand-in for <freertos/FreeRTOS.h>: the names LgfxEpdDriver.cpp uses (:30, :54-57, :518, :700). One thread,
// so a delay returns at once and a mutex is always free.
#pragma once
#include <cstdint>
typedef uint32_t TickType_t;
typedef int BaseType_t;
#ifndef portMAX_DELAY
#define portMAX_DELAY 0xFFFFFFFFu
#endif
#ifndef pdTRUE
#define pdTRUE 1
#define pdFALSE 0
#endif
#ifndef pdMS_TO_TICKS
#define pdMS_TO_TICKS(ms) (ms)
#endif
#ifndef portTICK_PERIOD_MS
#define portTICK_PERIOD_MS 1
#endif
inline void vTaskDelay(TickType_t) {}
