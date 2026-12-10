#pragma once

// Ported from crosspoint-reader PR #4575 (gkaindl, Co-authored-by: Uri Tauber).

#if defined(ARDUINO) || defined(ESP_PLATFORM)
#include <sdkconfig.h>
#endif

#ifndef USE_SIMD_S3_PIE
#if defined(CONFIG_IDF_TARGET_ESP32S3) && CONFIG_IDF_TARGET_ESP32S3
#define USE_SIMD_S3_PIE 1
#else
#define USE_SIMD_S3_PIE 0
#endif
#endif
