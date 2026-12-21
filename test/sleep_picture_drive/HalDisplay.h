#pragma once
// The part of the display SleepPictureDrive asks: a driver that packs a state and takes one back.
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

class HalDisplay {
 public:
  static constexpr bool kMayOweGray16Drive = true;

  size_t gray16StateSize() const { return stateSize; }
  size_t exportGray16State(uint8_t* out, const size_t len) const {
    if (owed.empty() || len < owed.size()) return 0;
    memcpy(out, owed.data(), owed.size());
    return owed.size();
  }
  bool importGray16State(const uint8_t* in, const size_t len) {
    ++imports;
    if (refuses) return false;
    imported.assign(reinterpret_cast<const char*>(in), len);
    return true;
  }

  size_t stateSize = 0;
  std::string owed;      // what the picture on the panel owes
  std::string imported;  // what was handed back
  int imports = 0;
  bool refuses = false;
};

extern HalDisplay display;
