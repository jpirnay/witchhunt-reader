"""Build Arduino 4.0.0's USB serial driver (HWCDC.cpp) with two fixes that are in arduino-esp32's master only.

Ported from espressif/arduino-esp32 #13138 and #13236 (Matthew / m-mcgowan, with Sugar Glider / SuGlider), unchanged.

- begin() cleared every USB Serial/JTAG interrupt, also that of a packet the host had sent before it. Nothing read the
  packet then, and the peripheral refused every later one: the reader wrote its log and took no command any more. A
  restart did not help, because the peripheral keeps the packet over it. Seen on the X3: a command sent while the reader
  boots was enough.
- flush() dropped the output of the first 100 ms after a program had opened the port.

The patched copy goes to .pio/build/<env>/patched/, the framework stays as it is. Listed before git_branch.py and
lto.py, whose middleware then works on that copy. An Arduino release with both fixes makes this script superfluous.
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

FLUSH_TX_BUFFER = "static void flushTXBuffer(const uint8_t *buffer, size_t size) {\n"

REPLACEMENTS = (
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
