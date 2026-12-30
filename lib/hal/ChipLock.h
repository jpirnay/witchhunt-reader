#pragma once

#include <string>

// What is switched off or locked for good in the chip's fuses. A maker does that before a reader is sold; a fuse
// cannot be reset, and the board profile is the same for a locked reader and an open one. One X4 with its USB off was
// seen (2026-12-30): it charges, but no computer ever sees it, so it can only be updated from the card or over Wi-Fi.
struct ChipLock {
  bool usbSerial = false;        // the chip's USB serial port: no log, no USB Transfer
  bool usbOtg = false;           // USB OTG, which USB Drive needs; the C3 has none
  bool usbFlashing = false;      // the boot ROM takes no firmware over USB serial
  bool flashing = false;         // nor over anything else
  bool secureDownload = false;   // the boot ROM answers only a few commands
  bool secureBoot = false;       // only a signed bootloader and firmware start
  bool flashEncryption = false;  // the flash can only be read by this chip

  static ChipLock read();

  // "USB serial, USB flashing": codes for a report, not translated. Empty on an open chip.
  std::string list() const {
    std::string out;
    const struct {
      bool set;
      const char* name;
    } locks[] = {{usbSerial, "USB serial"},
                 {usbOtg, "USB Drive"},
                 {usbFlashing, "USB flashing"},
                 {flashing, "all flashing"},
                 {secureDownload, "secure download"},
                 {secureBoot, "Secure Boot"},
                 {flashEncryption, "flash encryption"}};
    for (const auto& lock : locks) {
      if (!lock.set) continue;
      if (!out.empty()) out += ", ";
      out += lock.name;
    }
    return out;
  }
};
