"""Build Arduino 4.0.0's USB serial driver (HWCDC.cpp) with two fixes of arduino-esp32's master and one of our own.

The two are ported from espressif/arduino-esp32 #13138 and #13236 (Matthew / m-mcgowan, with Sugar Glider / SuGlider), unchanged.

- begin() cleared every USB Serial/JTAG interrupt, also that of a packet the host had sent before it. Nothing read the
  packet then, and the peripheral refused every later one: the reader wrote its log and took no command any more. A
  restart did not help, because the peripheral keeps the packet over it. Seen on the X3: a command sent while the reader
  boots was enough.
- flush() dropped the output of the first 100 ms after a program had opened the port.

Our own (IN_TOKEN_TICK_HOOK below): the driver took an interrupt for every IN token, to know whether a program has the
port open. The host sends them without a pause then, and the core that called begin(), the one that lays out and draws,
lost 10 to 19 % of its time to them: a chapter of 212 pages took 7.2 s instead of 6.4 s (EEGO A4, 2026-12-31). Nothing
was lost with the port closed, so it is every measurement over the cable that came out slow. arduino-esp32's master
still has it.

The patched copy goes to .pio/build/<env>/patched/, the framework stays as it is. Listed before git_branch.py and
lto.py, whose middleware then works on that copy. An Arduino release with all three makes this script superfluous.
"""

import json
from pathlib import Path


HOST_TAKING_DATA = """// Whether queued output can still reach the host: the port is open, or the host polled the IN
// endpoint within HWCDC_TOKEN_RECENT_US (the ISR stamps each IN token) without an unplug,
// bus reset, or newer DTR/line-coding event invalidating it.
static bool hw_cdc_host_taking_data(void) {
  if (HWCDC::isConnected()) {
    return true;
  }
  if (!HWCDC::isPlugged()) {
    return false;
  }
#ifdef HWCDC_BUS_RESET_ST_REG
  if ((REG_READ(HWCDC_BUS_RESET_ST_REG) & USB_SERIAL_JTAG_USB_BUS_RESET_ST) == 0) {
    return false;
  }
#endif
  portENTER_CRITICAL_SAFE(&hw_cdc_tx_mux);
  const int64_t token_us = last_in_token_us;
#ifdef USB_SERIAL_JTAG_DTR_CHG_INT_ENA
  const int64_t line_us = line_event_us;
#endif
  portEXIT_CRITICAL_SAFE(&hw_cdc_tx_mux);
#ifdef USB_SERIAL_JTAG_DTR_CHG_INT_ENA
  if (line_us != 0 && (token_us == 0 || token_us <= line_us)) {
    return false;
  }
#endif
  return token_us != 0 && (esp_timer_get_time() - token_us) <= HWCDC_TOKEN_RECENT_US;
}

"""

IN_TOKEN_TICK_HOOK = """// Whether the host polled the IN endpoint since the last tick. The peripheral keeps that in its raw interrupt
// status, so once a tick is enough for HWCDC_TOKEN_RECENT_US; the IDF's connection monitor watches the SOF the same way.
// In IRAM with all it calls: the tick interrupt also runs while the flash cache is off.
static void IRAM_ATTR hw_cdc_in_token_tick_hook(void) {
  if (usb_serial_jtag_ll_get_intraw_mask() & USB_SERIAL_JTAG_INTR_TOKEN_REC_IN_EP1) {
    usb_serial_jtag_ll_clr_intsts_mask(USB_SERIAL_JTAG_INTR_TOKEN_REC_IN_EP1);
    portENTER_CRITICAL_ISR(&hw_cdc_tx_mux);
    last_in_token_us = esp_timer_get_time();
    portEXIT_CRITICAL_ISR(&hw_cdc_tx_mux);
  }
}

"""

ISR_HANDLER = "static void hw_cdc_isr_handler(void *arg) {\n"

FLUSH_TX_BUFFER = "static void flushTXBuffer(const uint8_t *buffer, size_t size) {\n"

REPLACEMENTS = (
    (
        """#include "esp_timer.h"
""",
        """#include "esp_timer.h"
#include "esp_freertos_hooks.h"
""",
    ),
    (ISR_HANDLER, IN_TOKEN_TICK_HOOK + ISR_HANDLER),
    (
        """  // Record the poll first. A DTR edge in this same ISR must stay newer than
  // this token so a closing edge is not immediately treated as open.
  if (usbjtag_intr_status & USB_SERIAL_JTAG_INTR_TOKEN_REC_IN_EP1) {
    portENTER_CRITICAL_ISR(&hw_cdc_tx_mux);
    last_in_token_us = esp_timer_get_time();
    portEXIT_CRITICAL_ISR(&hw_cdc_tx_mux);
    usb_serial_jtag_ll_clr_intsts_mask(USB_SERIAL_JTAG_INTR_TOKEN_REC_IN_EP1);
  }

""",
        "",
    ),
    (
        """    // an IN token newer than the stamp below.
    last_in_token_us = 0;
""",
        """    // an IN token newer than the stamp below.
    usb_serial_jtag_ll_clr_intsts_mask(USB_SERIAL_JTAG_INTR_TOKEN_REC_IN_EP1);  // one the tick hook has not seen yet
    last_in_token_us = 0;
""",
    ),
    (
        """USB_SERIAL_JTAG_INTR_BUS_RESET | USB_SERIAL_JTAG_INTR_TOKEN_REC_IN_EP1;
""",
        """USB_SERIAL_JTAG_INTR_BUS_RESET;
""",
    ),
    (
        """  if (!intr_handle && esp_intr_alloc(ETS_USB_SERIAL_JTAG_INTR_SOURCE, 0, hw_cdc_isr_handler, NULL, &intr_handle) != ESP_OK) {
    isr_log_e("HW USB CDC failed to init interrupts");
    end();
    return;
  }
""",
        """  if (!intr_handle && esp_intr_alloc(ETS_USB_SERIAL_JTAG_INTR_SOURCE, 0, hw_cdc_isr_handler, NULL, &intr_handle) != ESP_OK) {
    isr_log_e("HW USB CDC failed to init interrupts");
    end();
    return;
  }
  esp_deregister_freertos_tick_hook(hw_cdc_in_token_tick_hook);  // a second begin() must not add it twice
  if (esp_register_freertos_tick_hook(hw_cdc_in_token_tick_hook) != ESP_OK) {
    isr_log_e("HW USB CDC failed to watch the IN tokens");
    end();
    return;
  }
""",
    ),
    (
        """  //Disable/clear/free tx/rx interrupt.
""",
        """  esp_deregister_freertos_tick_hook(hw_cdc_in_token_tick_hook);
  //Disable/clear/free tx/rx interrupt.
""",
    ),
    (FLUSH_TX_BUFFER, HOST_TAKING_DATA + FLUSH_TX_BUFFER),
    (
        """  usb_serial_jtag_ll_clr_intsts_mask(USB_SERIAL_JTAG_LL_INTR_MASK);
  hw_cdc_set_connected(false);
""",
        """  // Keep a pending OUT_RECV_PKT: data the host sent before begin() is still in the RX FIFO,
  // and if its flag is cleared nothing reads it, so the peripheral NAKs every later OUT packet.
  usb_serial_jtag_ll_clr_intsts_mask(USB_SERIAL_JTAG_LL_INTR_MASK & ~USB_SERIAL_JTAG_INTR_SERIAL_OUT_RECV_PKT);
  hw_cdc_set_connected(false);
""",
    ),
    (
        """  if (!isCDC_Connected()) {
    flushTXBuffer(NULL, 0);
  } else {
    UBaseType_t uxItemsWaiting = 0;
""",
        """  // A host that is polling the IN endpoint is taking data, even while isCDC_Connected() still
  // waits out HWCDC_TOKEN_STABLE_US before calling the port open. Drop the queue only when
  // nobody is polling; otherwise output written just after the host opened the port is lost.
  if (!hw_cdc_host_taking_data()) {
    flushTXBuffer(NULL, 0);
  } else {
    UBaseType_t uxItemsWaiting = 0;
""",
    ),
    (
        """      hw_cdc_prime_tx();
      open = isCDC_Connected();
""",
        """      hw_cdc_prime_tx();
      open = hw_cdc_host_taking_data();
""",
    ),
)


def patch_hwcdc(env, node):
    framework = Path(env.PioPlatform().get_package_dir("framework-arduinoespressif32"))
    upstream = framework / "cores/esp32/HWCDC.cpp"
    if Path(node.srcnode().get_abspath()).resolve() != upstream.resolve():
        return node
    source = upstream.read_text(encoding="utf-8")
    version = json.loads((framework / "package.json").read_text(encoding="utf-8"))["version"]
    if version != "4.0.0" or any(source.count(before) != 1 for before, _ in REPLACEMENTS):
        raise RuntimeError(f"Review scripts/patch_arduino_hwcdc.py for Arduino {version}")

    for before, after in REPLACEMENTS:
        source = source.replace(before, after)
    target = Path(env.subst("$BUILD_DIR")) / "patched/HWCDC.cpp"
    if not target.is_file() or target.read_text(encoding="utf-8") != source:
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(source, encoding="utf-8")
    return env.File(str(target))


Import("env")  # noqa: F821 -- provided by PlatformIO
env.AddBuildMiddleware(patch_hwcdc, "*HWCDC.cpp")  # noqa: F821
