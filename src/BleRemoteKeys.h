#pragma once

// A Bluetooth LE remote's keys as the reader's own buttons. src/BleRadio.cpp feeds the SDK's raw button edges
// (freeink::RawButtonEvent) through a Router and injects each press it returns as a press of the physical button the
// user's mapping gives Page Forward, Page Back, Confirm or Back (MappedInputManager::rawIndex), so remapping, press
// types, button actions, the reading statistics and the sleep timer all treat it as that button. Pure, for the host
// tests (test/ble_remote_keys/).

#include <BleRemoteProfiles.h>  // the SDK's raw codes of remotes it knows by name

#include <cstdint>

#include "BleRemoteKeyTable.h"

namespace BleRemoteKeys {

// Confirm and Back only for a key taught to them (BleRemoteKeyTable.h): no built-in key presses them.
enum class Target : uint8_t { None, PageForward, PageBack, Confirm, Back };

// Held this long or longer, a press is a hold: ButtonEventManager::LONG_PRESS_MS (BleRadio.cpp pins the two together).
// A remote that sends its release a fixed time after the press (the Free3 does, 60-100 ms) only ever taps.
inline constexpr uint32_t kHoldMs = 1000;

// A key the SDK's decoder read (its HID usage, or the low byte of a consumer usage). Page turners in a keyboard mode
// send arrows, Page Up/Down, Space or Enter; others send consumer keys. The set and the directions are CrossPoint's
// (lib/BlePageTurner, pageActionFor), so a remote turns the same way in both firmwares: Volume Up forward.
constexpr Target targetForUsage(const uint8_t usage) {
  switch (usage) {
    case 0x4F:  // Right Arrow
    case 0x51:  // Down Arrow (the Kobo Remote's big button)
    case 0x4E:  // Page Down
    case 0x2C:  // Space
    case 0x28:  // Enter
    case 0xE9:  // Volume Up (consumer)
    case 0xB5:  // Scan Next Track (consumer)
      return Target::PageForward;
    case 0x50:  // Left Arrow
    case 0x52:  // Up Arrow
    case 0x4B:  // Page Up
    case 0x2A:  // Backspace
    case 0xEA:  // Volume Down (consumer)
    case 0xB6:  // Scan Previous Track (consumer)
      return Target::PageBack;
    default:
      return Target::None;
  }
}

// What a key the SDK knows by its raw code (BleRemoteProfiles.h) turns. Right and Left turn a page. PageDown and PageUp
// are a remote's chapter keys (the Free3's third button: PageDown on a tap, PageUp on its hold, which sends a code of
// its own), and arrive as a hold of Page Forward / Page Back: the next or previous chapter unless the user bound that
// long press to something else.
struct Mapped {
  Target target = Target::None;
  bool hold = false;
};

constexpr Mapped mappedForRemoteKey(const freeink::RemoteKey key) {
  switch (key) {
    case freeink::RemoteKey::Right:
      return {Target::PageForward, false};
    case freeink::RemoteKey::Left:
      return {Target::PageBack, false};
    case freeink::RemoteKey::PageDown:
      return {Target::PageForward, true};
    case freeink::RemoteKey::PageUp:
      return {Target::PageBack, true};
    case freeink::RemoteKey::Count:
      break;
  }
  return {};
}

// A remote the SDK has a profile for (freeink::remoteButtonProfileIndex(), by its name): its raw codes decide. A
// binding marked anyReport matches the value and byte index under any report id.
inline Mapped mappedForProfile(const int profile, const uint32_t code) {
  if (profile < 0) return {};
  const freeink::RemoteButtonProfile& remote = freeink::kRemoteButtonProfiles[profile];
  for (uint8_t i = 0; i < remote.count; ++i) {
    const freeink::RemoteButtonBinding& binding = remote.buttons[i];
    const uint32_t mask = binding.anyReport ? 0x00FFFFu : 0xFFFFFFu;
    if ((code & mask) == (binding.code & mask)) return mappedForRemoteKey(binding.key);
  }
  return {};
}

// What a key taught to a slot presses.
constexpr Mapped mappedForSlot(const Slot slot) {
  switch (slot) {
    case Slot::PageForward:
      return {Target::PageForward, false};
    case Slot::PageBack:
      return {Target::PageBack, false};
    case Slot::PageForwardHold:
      return {Target::PageForward, true};
    case Slot::PageBackHold:
      return {Target::PageBack, true};
    case Slot::Confirm:
      return {Target::Confirm, false};
    case Slot::Back:
      return {Target::Back, false};
  }
  return {};
}

// The slot whose press a built-in key makes, -1 for none: a key taught to that slot takes the built-in ones' place.
constexpr int slotForMapped(const Mapped mapped) {
  switch (mapped.target) {
    case Target::PageForward:
      return static_cast<int>(mapped.hold ? Slot::PageForwardHold : Slot::PageForward);
    case Target::PageBack:
      return static_cast<int>(mapped.hold ? Slot::PageBackHold : Slot::PageBack);
    case Target::Confirm:
      return static_cast<int>(Slot::Confirm);
    case Target::Back:
      return static_cast<int>(Slot::Back);
    case Target::None:
      break;
  }
  return -1;
}

// One raw edge, the fields of freeink::RawButtonEvent the router reads.
struct Edge {
  uint32_t code;
  bool pressed;
  bool wasRest;     // a release whose "press" was the remote idling on a non-zero status byte
  uint32_t atMs;    // when the frame arrived
  uint8_t keycode;  // on a press: the key the decoder read from the same frame, 0 when none
};

struct Press {
  Target target;
  bool hold;
  uint32_t atMs;  // the release, which dates the injected press
};

// The Remote Keys screen's catch: the next whole press of any key, whatever it would press. A release whose "press" was
// the remote idling on a status byte (wasRest) does not count, and the catch waits on.
class Catcher {
 public:
  void reset() { held_ = Held{}; }

  // True when `out` holds the key caught.
  bool feed(const Edge& edge, CaughtKey& out) {
    if (edge.pressed) {
      held_ = Held{edge.code, edge.keycode, true};
      return false;
    }
    if (!held_.active || edge.code != held_.code) return false;
    held_.active = false;
    if (edge.wasRest) return false;
    out = CaughtKey{held_.code, held_.keycode};
    return true;
  }

 private:
  struct Held {
    uint32_t code = 0;
    uint8_t keycode = 0;
    bool active = false;
  };
  Held held_;
};

// Pairs a press with its release and classifies it then, by how long it was held. One button at a time: a press while
// another is held takes over, and the earlier one's release is ignored.
//
// A key decides in this order: a key the remote was taught (KeyTable), the SDK's profile for the remote, the key the
// decoder read. A taught key takes the place of the built-in keys that press the same button the same way, so teaching
// one of two reversed keys never leaves both turning forward. Swap Remote Keys turns the built-in Page Forward and Page
// Back round, before that check; a taught key needs no swap.
class Router {
 public:
  // The remote now linked (its advertised name picks the SDK profile), or nullptr; forgets a press in flight.
  void setRemote(const char* name) {
    profile_ = freeink::remoteButtonProfileIndex(name);
    held_ = Held{};
  }
  // The linked remote's taught keys (empty for none); forgets a press in flight.
  void setKeys(const KeyTable& keys) {
    keys_ = keys;
    held_ = Held{};
  }
  [[nodiscard]] const KeyTable& keys() const { return keys_; }
  void setSwap(const bool swap) { swap_ = swap; }
  // Forgets a press in flight: its release belongs to whatever took the keys meanwhile (the Remote Keys screen).
  void forgetPress() { held_ = Held{}; }

  // True when `out` holds a press to inject.
  bool feed(const Edge& edge, Press& out) {
    if (edge.pressed) {
      const Mapped mapped = mappedFor(edge);
      held_ = Held{edge.code, mapped.target, mapped.hold, edge.atMs, true};
      return false;
    }
    if (!held_.active || edge.code != held_.code) return false;
    held_.active = false;
    if (edge.wasRest || held_.target == Target::None) return false;
    out = Press{held_.target, held_.hold || edge.atMs - held_.pressAtMs >= kHoldMs, edge.atMs};
    return true;
  }

 private:
  struct Held {
    uint32_t code = 0;
    Target target = Target::None;
    bool hold = false;  // a chapter key: a hold however long it was down
    uint32_t pressAtMs = 0;
    bool active = false;
  };
  Mapped mappedFor(const Edge& edge) const {
    const int taught = keys_.slotOf(edge.code);
    if (taught >= 0) return mappedForSlot(static_cast<Slot>(taught));
    Mapped mapped = mappedForProfile(profile_, edge.code);
    if (mapped.target == Target::None) mapped = Mapped{targetForUsage(edge.keycode), false};
    if (swap_) {
      if (mapped.target == Target::PageForward) {
        mapped.target = Target::PageBack;
      } else if (mapped.target == Target::PageBack) {
        mapped.target = Target::PageForward;
      }
    }
    const int slot = slotForMapped(mapped);
    if (slot >= 0 && keys_.learned(static_cast<Slot>(slot))) return {};
    return mapped;
  }

  Held held_;
  KeyTable keys_;
  int profile_ = -1;
  bool swap_ = false;
};

}  // namespace BleRemoteKeys
