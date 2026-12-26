#pragma once

#include <cstdint>

#include "util/PressGesture.h"

// Keeps the presses a release build takes over serial (CMD:BTN) apart. They reach the loop as a press and its release
// at one moment, so two sent one after the other would lie inside the double-press window and count as a double press,
// which a release build does not offer. A press of the same key is therefore refused until that window has closed. Each
// key has its own, as each has its own classifier (PressGesture) and lists compare a key only with itself
// (ListGrammar::completesDoubleTap).
class PressSpacing {
 public:
  static constexpr uint8_t KEYS = 7;  // HalGPIO::BTN_BACK to BTN_POWER

  // Whether `key` (below KEYS) may be pressed at nowMs. A press that may counts as made; a refused one leaves no trace.
  bool take(const uint8_t key, const uint32_t nowMs) {
    const auto bit = static_cast<uint8_t>(1u << key);
    if ((pressed_ & bit) != 0 && nowMs - lastMs_[key] < PressGesture::DOUBLE_WINDOW_MS) return false;
    pressed_ |= bit;
    lastMs_[key] = nowMs;
    return true;
  }

 private:
  uint32_t lastMs_[KEYS] = {};
  uint8_t pressed_ = 0;  // the keys pressed since boot: 0 in lastMs_ is a time like any other
};
