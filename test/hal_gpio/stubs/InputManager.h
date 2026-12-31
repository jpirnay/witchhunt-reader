#pragma once
// Host stand-in for the SDK's InputManager: a test sets what the next update() finds, and it is there for that one
// pass, as the SDK's one-shot events are.
#include <cstdint>

#include "BoardConfig.h"
#include "HostChip.h"

struct HostInput {
  uint8_t pressed = 0;  // (1 << BTN_*)
  bool tap = false;
  bool pinch = false;
};
inline HostInput hostNextInput;

class InputManager {
 public:
  static constexpr uint8_t BTN_BACK = 0;
  static constexpr uint8_t BTN_CONFIRM = 1;
  static constexpr uint8_t BTN_LEFT = 2;
  static constexpr uint8_t BTN_RIGHT = 3;
  static constexpr uint8_t BTN_UP = 4;
  static constexpr uint8_t BTN_DOWN = 5;
  static constexpr uint8_t BTN_POWER = 6;
  static constexpr int POWER_BUTTON_PIN = 0;

  struct TouchSnapshot {
    uint8_t reportedCount = 0;
  };
  struct ButtonAdcSample {
    int raw = -1;
    int button = -1;
  };

  void begin() {}
  void update() {
    now_ = hostNextInput;
    hostNextInput = {};
  }
  bool isPressed(uint8_t button) const { return wasPressed(button); }
  bool wasPressed(uint8_t button) const { return (now_.pressed & (1u << button)) != 0; }
  bool wasReleased(uint8_t) const { return false; }
  bool isDebouncePending() const { return false; }
  unsigned long getHeldTime() const { return 0; }
  void readButtonAdc(ButtonAdcSample&, ButtonAdcSample&) {}
  bool hasToggleSwitch() const { return false; }
  bool isToggleSwitchOn() const { return false; }

  bool hasTouch() const { return true; }
  bool supportsMultiTouch() const { return true; }
  bool wasTouchTap(float& nx, float& ny) const {
    nx = ny = 0.5f;
    return now_.tap;
  }
  bool wasTouchReleased() const { return now_.tap || now_.pinch; }
  bool wasTouchPressedAt(float&, float&) const { return false; }
  bool wasTouchLongPress(float&, float&) const { return false; }
  bool wasTouchActivity() const { return now_.tap || now_.pinch; }
  bool wasSwipe(float&, float&, float&, float&) const { return false; }
  bool wasMultiTouchRotation(float&, float&, float&, unsigned long&) const { return false; }
  bool wasMultiTouchPinch(float& scale, float& nx, float& ny, unsigned long& durationMs) const {
    scale = 2.0f;
    nx = ny = 0.5f;
    durationMs = 100;
    return now_.pinch;
  }
  bool isTouchTapCandidate(float&, float&, unsigned long&) const { return false; }
  bool isTouchHeldAt(float&, float&) const { return false; }
  TouchSnapshot getTouchSnapshot() const { return {}; }
  unsigned long lastTouchHeldMs() const { return 60; }
  void suppressTouchContact() {}
  bool prepareForDeepSleep() { return true; }
  bool wasHomeKeyPressed() const { return false; }
  bool wasHomeKeyTapped() const { return false; }
  bool wasHomeKeyLongPressed() const { return false; }

  int8_t touchPulseWakePin() const { return -1; }
  static int8_t buttonHookWakePin() { return -1; }
  int8_t touchWakeIrqPin() const { return -1; }
  bool touchWakeIrqActiveLow() const { return true; }
  bool armTouchPulseWake() const { return false; }
  void touchPulseWakeDone(bool) const {}

 private:
  HostInput now_;
};
