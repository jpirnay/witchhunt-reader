// Ported from crosspoint-reader PR #3203 "feat: add usb mass storage mode for
// x4 pro" (Julia <julia@uxj.io>, with Justin Mitchell and Uri Tauber).
// This reproduces the sequence of Arduino's own usb_switch_to_cdc_jtag(), which is
// static there, and every line of it is load-bearing. Holding USB-OTG in reset is
// done as the Arduino 4 core does it; the rest is as in upstream's.

#include "UsbSerialJtagHandoff.h"

// BoardConfig defines FREEINK_CAP_USB_MSC to 0 when a board has not opted in.
// It must be included BEFORE the guard below: without it the capability would
// read as undefined on any build that sets it through BoardConfig rather than a
// -D flag, and this file would quietly compile to the no-op stub — leaving the
// host enumerating a dead USB device after every USB Drive session.
#include <BoardConfig.h>

#if defined(ARDUINO_ARCH_ESP32)
#include <sdkconfig.h>
#endif

#if defined(ARDUINO_ARCH_ESP32) && CONFIG_IDF_TARGET_ESP32S3 && FREEINK_CAP_USB_MSC

#include <Arduino.h>
#include <esp_err.h>
#include <esp_intr_alloc.h>
#include <esp_private/periph_ctrl.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <hal/usb_serial_jtag_ll.h>
#include <hal/usb_wrap_ll.h>
#include <soc/io_mux_reg.h>
#include <soc/periph_defs.h>
#include <soc/rtc_cntl_reg.h>
#include <soc/soc.h>
#include <soc/system_reg.h>
#include <soc/usb_serial_jtag_reg.h>
#include <soc/usb_serial_jtag_struct.h>

extern "C" esp_err_t deinit_usb_hal();

namespace {
void IRAM_ATTR onUsbSerialJtagReset(void* context) {
  BaseType_t higherPriorityTaskWoken = pdFALSE;
  const uint32_t interruptStatus = usb_serial_jtag_ll_get_intsts_mask();
  usb_serial_jtag_ll_clr_intsts_mask(interruptStatus);
  if (interruptStatus & USB_SERIAL_JTAG_INTR_BUS_RESET) {
    xSemaphoreGiveFromISR(static_cast<SemaphoreHandle_t>(context), &higherPriorityTaskWoken);
  }
  if (higherPriorityTaskWoken == pdTRUE) portYIELD_FROM_ISR();
}
}  // namespace

void handoffUsbOtgToSerialJtag() {
  // Serial/JTAG was active before USB Drive claimed the shared PHY. Release
  // its old ISR first so the temporary BUS_RESET listener below can own it.
  Serial.end();

  // Match Arduino's usb_switch_to_cdc_jtag(): stop USB-OTG, select the
  // hardware Serial/JTAG PHY, and force a host-visible disconnect/reconnect.
  (void)deinit_usb_hal();
  PERIPH_RCC_ATOMIC() {
    usb_wrap_ll_enable_bus_clock(false);
    REG_SET_BIT(SYSTEM_PERIP_RST_EN0_REG, SYSTEM_USB_RST);
  }
  CLEAR_PERI_REG_MASK(RTC_CNTL_USB_CONF_REG,
                      RTC_CNTL_SW_HW_USB_PHY_SEL | RTC_CNTL_SW_USB_PHY_SEL | RTC_CNTL_USB_PAD_ENABLE);
  CLEAR_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG, USB_SERIAL_JTAG_PHY_SEL | USB_SERIAL_JTAG_USB_PAD_ENABLE);

  pinMode(USB_INT_PHY0_DM_GPIO_NUM, OUTPUT_OPEN_DRAIN);
  pinMode(USB_INT_PHY0_DP_GPIO_NUM, OUTPUT_OPEN_DRAIN);
  digitalWrite(USB_INT_PHY0_DM_GPIO_NUM, LOW);
  digitalWrite(USB_INT_PHY0_DP_GPIO_NUM, LOW);

  const usb_serial_jtag_pull_override_vals_t pullConfig = {
      .dp_pu = 1,
      .dm_pu = 0,
      .dp_pd = 0,
      .dm_pd = 0,
  };
  usb_serial_jtag_ll_phy_enable_pull_override(&pullConfig);
  usb_serial_jtag_ll_phy_disable_pull_override();
  usb_serial_jtag_ll_disable_intr_mask(USB_SERIAL_JTAG_LL_INTR_MASK);
  usb_serial_jtag_ll_clr_intsts_mask(USB_SERIAL_JTAG_LL_INTR_MASK);
  usb_serial_jtag_ll_ena_intr_mask(USB_SERIAL_JTAG_INTR_BUS_RESET);

  SemaphoreHandle_t resetSemaphore = xSemaphoreCreateBinary();
  intr_handle_t resetInterrupt = nullptr;
  if (!resetSemaphore || esp_intr_alloc(ETS_USB_SERIAL_JTAG_INTR_SOURCE, 0, onUsbSerialJtagReset, resetSemaphore,
                                        &resetInterrupt) != ESP_OK) {
    if (resetSemaphore) vSemaphoreDelete(resetSemaphore);
    resetSemaphore = nullptr;
  }

  SET_PERI_REG_MASK(USB_SERIAL_JTAG_CONF0_REG, USB_SERIAL_JTAG_USB_PAD_ENABLE);
  if (resetSemaphore) {
    (void)xSemaphoreTake(resetSemaphore, pdMS_TO_TICKS(1000));
    usb_serial_jtag_ll_disable_intr_mask(USB_SERIAL_JTAG_LL_INTR_MASK);
    esp_intr_free(resetInterrupt);
    vSemaphoreDelete(resetSemaphore);
  } else {
    // Preserve a visible disconnect even if the temporary listener could not
    // be allocated; the subsequent normal reboot initializes Serial/JTAG.
    usb_serial_jtag_ll_disable_intr_mask(USB_SERIAL_JTAG_LL_INTR_MASK);
    delay(20);
  }
}

#else

void handoffUsbOtgToSerialJtag() {}

#endif
