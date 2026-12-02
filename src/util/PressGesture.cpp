#include "PressGesture.h"

PressGesture::Emit PressGesture::onEdge(const bool pressed, const unsigned long t, const DoublePolicy policy) {
  switch (state) {
    case State::Idle:
      if (pressed) {
        state = State::Pressed;
        pressDownTime = t;
      }
      return {};

    case State::Pressed:
      if (pressed) return {};
      if (t - pressDownTime >= LONG_PRESS_MS) {
        state = State::Idle;
        return {true, Kind::Long, pressDownTime};
      }
      switch (policy) {
        case DoublePolicy::None:
          state = State::Idle;
          return {true, Kind::Short, pressDownTime};
        case DoublePolicy::WaitForDouble:
          releaseTime = t;
          state = State::ReleasedOnce;
          return {};
        case DoublePolicy::ShortAhead:
          releaseTime = t;
          state = State::ReleasedOnce;
          shortSent = true;
          return {true, Kind::Short, pressDownTime};
      }
      return {};

    case State::ReleasedOnce: {
      if (!pressed) return {};
      if (t - releaseTime >= DOUBLE_WINDOW_MS) {
        // The window had run out before this press arrived (the loop task was busy past it): the first press was a
        // Short, and this one starts afresh.
        const Emit first{!shortSent, Kind::Short, pressDownTime};
        state = State::Pressed;
        pressDownTime = t;
        shortSent = false;
        return first;
      }
      state = State::DoublePressed;
      pressDownTime = t;
      return {};
    }

    case State::DoublePressed: {
      if (pressed) return {};
      const Emit pair{true, Kind::Double, pressDownTime, shortSent};
      state = State::Idle;
      shortSent = false;
      return pair;
    }
  }
  return {};
}

PressGesture::Emit PressGesture::onTime(const unsigned long now, const bool heldNow) {
  switch (state) {
    case State::Pressed:
      if (heldNow && now - pressDownTime >= LONG_PRESS_MS) {
        // Long as soon as the hold passes the threshold, without waiting for the release, which then lands in Idle
        // and is ignored.
        state = State::Idle;
        return {true, Kind::Long, pressDownTime};
      }
      return {};

    case State::ReleasedOnce:
      if (now - releaseTime >= DOUBLE_WINDOW_MS) {
        const Emit single{!shortSent, Kind::Short, pressDownTime};
        state = State::Idle;
        shortSent = false;
        return single;
      }
      return {};

    case State::Idle:
    case State::DoublePressed:
      return {};
  }
  return {};
}
