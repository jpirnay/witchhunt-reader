#include "HalCapabilities.h"

#include "ChipLock.h"

namespace HalCapabilities {

bool usbTransferWorks() {
#if FREEINK_CAP_USB_MSC
  return !ChipLock::read().usbOtg;
#elif FREEINK_LOG_TRANSPORT == FREEINK_LOG_TRANSPORT_ROM_PRINTF
  // The socket goes to a serial bridge on UART0 (the Sticky), and the transfer reads the chip's own USB port.
  return false;
#else
  return !ChipLock::read().usbSerial;
#endif
}

}  // namespace HalCapabilities
