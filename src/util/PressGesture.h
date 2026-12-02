#pragma once

#include <cstdint>

// One button name's press classifier: Short, Double and Long from its debounced press and release edges, each with the
// time the sampler saw it. ButtonEventManager runs one per name and feeds it; it knows nothing of the input layer or
// the settings, so the host tests drive it with times alone.
//
//   - Long fires once the key has been held LONG_PRESS_MS, released or not; that press then gives nothing else.
//   - Without a double action (DoublePolicy::None) a Short fires at the release.
//   - With one (WaitForDouble) the Short waits out DOUBLE_WINDOW_MS from the release: a second press inside it makes
//     the pair a Double at the second release instead.
class PressGesture {
 public:
  static constexpr unsigned long LONG_PRESS_MS = 1000;
  static constexpr unsigned long DOUBLE_WINDOW_MS = 300;

  enum class Kind : uint8_t { Short, Double, Long };

  // What the key's double action asks of its first release, from the settings at that release.
  enum class DoublePolicy : uint8_t {
    None,           // no double action here: the Short at the release
    WaitForDouble,  // the Short waits out the window, in case a second press makes it a Double
  };

  // At most one event per call.
  struct Emit {
    bool fired = false;
    Kind kind = Kind::Short;
    // When the key went down for this gesture (the second press, for a Double).
    unsigned long pressMs = 0;
  };

  // A press (pressed) or release edge at time t. `policy` is read only at a first release.
  Emit onEdge(bool pressed, unsigned long t, DoublePolicy policy);
  // What time alone decides: a Long while the key is still held, and the end of the double window. `heldNow` is the
  // key's live state at `now`.
  Emit onTime(unsigned long now, bool heldNow);

  // Held, or released once and waiting out the window: an event is still to come.
  bool midGesture() const { return state != State::Idle; }
  // Released once, its Short still to come.
  bool shortPending() const { return state == State::ReleasedOnce; }
  void reset() { *this = PressGesture{}; }

 private:
  enum class State : uint8_t { Idle, Pressed, ReleasedOnce, DoublePressed };

  State state = State::Idle;
  unsigned long pressDownTime = 0;  // when the current (or first) press started
  unsigned long releaseTime = 0;    // when the first release happened (for the double window)
};
