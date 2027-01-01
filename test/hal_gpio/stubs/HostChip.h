#pragma once
// Host stand-in for what lib/hal/HalGPIO.cpp takes from Arduino, ESP-IDF and FreeRTOS. One thread, nothing wired: the
// pins read low, no USB host, no timer. Only what the class needs to compile; the tests drive it by way of
// InputManager.h beside this file.
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "../../shims/Arduino.h"

// --- FreeRTOS ---
using TickType_t = uint32_t;
using BaseType_t = int;
using UBaseType_t = unsigned;
using TaskHandle_t = void*;
using SemaphoreHandle_t = void*;
using portMUX_TYPE = int;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portMAX_DELAY 0xFFFFFFFFu
#define pdPASS 1
#define pdMS_TO_TICKS(ms) static_cast<TickType_t>(ms)
#define portENTER_CRITICAL(mux) static_cast<void>(mux)
#define portEXIT_CRITICAL(mux) static_cast<void>(mux)
#define portENTER_CRITICAL_SAFE(mux) static_cast<void>(mux)
#define portEXIT_CRITICAL_SAFE(mux) static_cast<void>(mux)
inline TickType_t xTaskGetTickCount() { return 0; }
inline void vTaskDelayUntil(TickType_t*, TickType_t) {}
inline void vTaskDelete(TaskHandle_t) {}
inline BaseType_t xTaskCreate(void (*)(void*), const char*, uint32_t, void*, int, TaskHandle_t*) { return 0; }
inline UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t) { return 0; }
inline SemaphoreHandle_t xSemaphoreCreateBinary() { return nullptr; }
inline BaseType_t xSemaphoreTake(SemaphoreHandle_t, TickType_t) { return pdPASS; }
inline BaseType_t xSemaphoreGive(SemaphoreHandle_t) { return pdPASS; }
inline void vSemaphoreDelete(SemaphoreHandle_t) {}

// --- Arduino ---
#define LOW 0
#define HIGH 1
#define INPUT 1
#define INPUT_PULLUP 5
#define INPUT_PULLDOWN 9
inline int digitalRead(int) { return LOW; }
inline int analogRead(int) { return 0; }
inline void pinMode(int, int) {}
struct HostWire {
  void beginTransmission(uint8_t) {}
  size_t write(uint8_t) { return 1; }
  uint8_t endTransmission(bool = true) { return 1; }
  uint8_t requestFrom(uint8_t, uint8_t, uint8_t) { return 0; }
  int available() { return 0; }
  int read() { return -1; }
};
using TwoWire = HostWire;
inline HostWire Wire;
inline HostWire Wire1;
struct HostSpi {
  void begin(int, int, int, int) {}
};
inline HostSpi SPI;
struct Preferences {
  bool begin(const char*, bool) { return false; }
  void end() {}
  uint8_t getUChar(const char*, uint8_t fallback) { return fallback; }
  size_t putUChar(const char*, uint8_t) { return 0; }
};

// --- ESP-IDF ---
using esp_err_t = int;
#define ESP_OK 0
enum esp_reset_reason_t { ESP_RST_UNKNOWN, ESP_RST_POWERON, ESP_RST_DEEPSLEEP };
inline esp_reset_reason_t esp_reset_reason() { return ESP_RST_UNKNOWN; }
enum esp_sleep_wakeup_cause_t { ESP_SLEEP_WAKEUP_UNDEFINED, ESP_SLEEP_WAKEUP_EXT1, ESP_SLEEP_WAKEUP_GPIO };
inline esp_sleep_wakeup_cause_t esp_sleep_get_wakeup_cause() { return ESP_SLEEP_WAKEUP_UNDEFINED; }
using esp_timer_handle_t = void*;
struct esp_timer_create_args_t {
  void (*callback)(void*);
  void* arg;
  int dispatch_method;
  const char* name;
  bool skip_unhandled_events;
};
inline esp_err_t esp_timer_create(const esp_timer_create_args_t*, esp_timer_handle_t*) { return -1; }
inline esp_err_t esp_timer_start_periodic(esp_timer_handle_t, uint64_t) { return -1; }
inline esp_err_t esp_timer_stop(esp_timer_handle_t) { return ESP_OK; }
inline esp_err_t esp_timer_delete(esp_timer_handle_t) { return ESP_OK; }
enum gpio_num_t : int {};
enum gpio_int_type_t { GPIO_INTR_DISABLE, GPIO_INTR_LOW_LEVEL, GPIO_INTR_HIGH_LEVEL };
inline esp_err_t gpio_wakeup_enable(gpio_num_t, gpio_int_type_t) { return ESP_OK; }
inline esp_err_t gpio_wakeup_disable(gpio_num_t) { return ESP_OK; }
inline esp_err_t gpio_set_intr_type(gpio_num_t, gpio_int_type_t) { return ESP_OK; }
#define USB_SERIAL_JTAG_INTR_TOKEN_REC_IN_EP1 1
struct usb_serial_jtag_pull_override_vals_t {
  bool dp_pu, dm_pu, dp_pd, dm_pd;
};
inline bool usb_serial_jtag_is_connected() { return false; }
inline uint32_t usb_serial_jtag_ll_get_intraw_mask() { return 0; }
inline void usb_serial_jtag_ll_clr_intsts_mask(uint32_t) {}
inline void usb_serial_jtag_ll_phy_enable_pull_override(const usb_serial_jtag_pull_override_vals_t*) {}
inline void usb_serial_jtag_ll_phy_disable_pull_override() {}
