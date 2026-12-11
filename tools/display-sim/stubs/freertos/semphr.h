// Host stand-in for <freertos/semphr.h>: the recursive mutex of LgfxEpdDriver.cpp's PowerLock (:30, :51-59, :700).
#pragma once
#include "FreeRTOS.h"
typedef void* SemaphoreHandle_t;
inline SemaphoreHandle_t xSemaphoreCreateRecursiveMutex() {
  static int theMutex = 0;
  return &theMutex;
}
inline BaseType_t xSemaphoreTakeRecursive(SemaphoreHandle_t, TickType_t) { return pdTRUE; }
inline BaseType_t xSemaphoreGiveRecursive(SemaphoreHandle_t) { return pdTRUE; }
