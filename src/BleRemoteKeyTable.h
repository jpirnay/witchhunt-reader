#pragma once

// The keys a Bluetooth LE remote has been taught (Settings > Controls > Bluetooth Remote > Remote Keys): for each of
// the device's buttons a remote key can stand in for, the remote's raw code for it. src/BleRemoteKeys.h routes by it,
// src/BleRemoteKeyFile.h keeps one table per remote on the card. No SDK types, so BleRadio.h can name it on every
// board.
//
// CrossPoint Reader teaches its remotes the same way (BleSettingsActivity's Map Buttons, #3785, Tuan Q. Nguyen with
// Justin Mitchell). Here a taught key stands in for a device button rather than a reader action, so the user's
// remapping, press types and button actions apply to it as they do to the remote's built-in keys.

#include <cstdint>

namespace BleRemoteKeys {

// Stored by number in the card file: append only.
enum class Slot : uint8_t {
  PageForward,
  PageBack,
  PageForwardHold,  // the remote key always presses Page Forward long (by default the next chapter)
  PageBackHold,
  Confirm,
  Back,
};
inline constexpr uint8_t kSlotCount = 6;

struct LearnedKey {
  // freeink::RawButtonEvent::code(): report id, byte index and value, 24 bits. An edge's code is never 0, so 0 here
  // means nothing learned.
  uint32_t code = 0;
  uint8_t keycode = 0;  // the key the SDK's decoder read from the same press, 0 when none: what the screen shows
};

struct KeyTable {
  LearnedKey slots[kSlotCount] = {};
  // The remote reports presses and never a release (BleKeyboardHost::reportsPressesOnly()): told to the SDK at the next
  // link, so the first press ends like the others. Seen, not taught: BleRadio.cpp keeps it, any() leaves it out.
  bool pressesOnly = false;

  [[nodiscard]] bool learned(const Slot slot) const { return slots[static_cast<uint8_t>(slot)].code != 0; }
  [[nodiscard]] const LearnedKey& at(const Slot slot) const { return slots[static_cast<uint8_t>(slot)]; }

  [[nodiscard]] bool any() const {
    for (const LearnedKey& key : slots) {
      if (key.code != 0) return true;
    }
    return false;
  }

  // The slot a code was taught to, -1 when none.
  [[nodiscard]] int slotOf(const uint32_t code) const {
    if (code == 0) return -1;
    for (uint8_t i = 0; i < kSlotCount; ++i) {
      if (slots[i].code == code) return i;
    }
    return -1;
  }

  // A key stands in for one button: teaching it to another slot moves it there.
  void learn(const Slot slot, const uint32_t code, const uint8_t keycode) {
    for (LearnedKey& key : slots) {
      if (key.code == code) key = LearnedKey{};
    }
    slots[static_cast<uint8_t>(slot)] = LearnedKey{code, keycode};
  }

  void clear(const Slot slot) { slots[static_cast<uint8_t>(slot)] = LearnedKey{}; }
};

// The next whole press of a remote key, caught for the Remote Keys screen instead of pressing a button.
struct CaughtKey {
  uint32_t code = 0;
  uint8_t keycode = 0;
};

}  // namespace BleRemoteKeys
