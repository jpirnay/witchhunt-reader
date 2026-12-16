#pragma once

#include <cstdint>

// The power-button wake gate's press classification, as a pure stepper: no pin, no clock. The caller samples the pin
// every POLL_INTERVAL_MS and passes each reading with its time; HalGPIO::verifyPowerButtonWakeup() runs it at boot, and
// the X3/X4 sleep-events boot runs one for each new press inside a WakeWatch (PowerWatch.h).
//
// It classifies the first press exactly like the awake FSM (ButtonEventManager): held past the required time is a long
// hold; released earlier and followed by a second press within DOUBLE_WINDOW_MS is a double click; otherwise a short
// tap. Whichever it turns out to be, it is accepted only if that gesture is enabled.
class WakeGate {
 public:
  // Which power-button press pattern(s) are accepted as an intentional wake. Mirrors whichever press type(s) the user
  // configured to put the device to sleep: several can be set at once (e.g. both short AND long press power off), in
  // which case any one of the enabled gestures wakes it.
  struct Gestures {
    bool shortAllowed = false;  // any press/release, however brief, wakes the device
    bool doubleClick = false;   // two presses with releases within the double-click window
    bool longHold = true;       // sustained hold of the required time (the safe default)
  };

  // What the gate observed on the power pin. Reported so a "the button did nothing" report can be told apart from a
  // slow boot: the rejecting verdicts each name a different user error (let go too soon, second click missed).
  // Stored in /.crosspoint/bootdiag.bin (BootDiagRing.h, kWakeVerdictCount): keep the values, append only.
  enum class Verdict : uint8_t {
    NotPressed,     // pin already released when the gate first sampled it, and no gesture could take that press
    ShortPress,     // accepted: short-press-to-sleep is configured, any press wakes
    LongHold,       // accepted: held past the required time
    DoubleClick,    // accepted: released early, second press inside the window
    ReleasedEarly,  // rejected: released before the threshold, double-click not configured
    NoSecondPress,  // rejected: released early, double-click armed, second press never came
  };

  static constexpr unsigned long POLL_INTERVAL_MS = 10;
  // How long the pin must stay released, with no press after it, before we conclude the press really ENDED. Long,
  // because concluding it wrongly refuses the wake: a release that is only the contact settling would return
  // ReleasedEarly and drop the device back into sleep with the user's finger still on the button.
  static constexpr unsigned long BOUNCE_TOLERANCE_MS = 100;
  // How long the pin must stay released before a following press is a NEW press rather than the same one bouncing:
  // the second click of a double where that gesture is armed, and otherwise a press after one that ended early, so
  // refused. Much shorter than the tolerance above: a press that follows is the user pressing again, not the contact.
  //
  // Where no double-click was armed, a press after a release shorter than BOUNCE_TOLERANCE_MS used to be the first
  // press still going, and the hold ran on across the gap: a tap, a short gap and a press still down at the threshold
  // woke the device as a long hold. The same two presses read as a double-click where that is the gesture, and the
  // awake FSM, which put the device to sleep, reads them as two presses (5 ms InputManager debounce) either way.
  //
  // It has to be short. At 100 ms (when this decision shared BOUNCE_TOLERANCE_MS) a second press landing inside the
  // tolerance window never reached the release branch at all: it just refreshed the last pressed sample, so the gate
  // saw ONE continuous press and then rejected it as ReleasedEarly. A brisk double-click could not wake the device,
  // while the awake FSM (5 ms InputManager debounce) accepted the very same gesture as the double-click that put it to
  // sleep. 30 ms clears typical contact bounce (10-50 ms is the range waitForStablePowerRelease() is written against)
  // and sits well under the ~60 ms floor of a deliberate double-click.
  static constexpr unsigned long RELEASE_DEBOUNCE_MS = 30;
  // Mirrors ButtonEventManager::DOUBLE_WINDOW_MS so a double-click-to-sleep gesture wakes on the same cadence it was
  // configured with. Measured from the first released sample, like the awake FSM measures from the release edge, not
  // from the sample that confirms the release, which would shift the whole window BOUNCE_TOLERANCE_MS late.
  static constexpr unsigned long DOUBLE_WINDOW_MS = 300;

  // The long hold is requiredMs, counted from originMs, plus heldBeforeMs the press had already lasted by then. Origin
  // 0 is the app's start: at boot the press began before setup() ran, so boot time counts toward the hold rather than
  // being charged to the user twice (see HalGPIO::verifyPowerButtonWakeup()). A press first seen later passes the time
  // it was first seen.
  //
  // wokeOnPress: the wake source itself saw the power key go down, so there was a press even where the pin reads
  // released at the first sample: behind a bootloader that checks the whole app image on every wake, a tap is over
  // before the app runs (see HalGPIO::verifyPowerButtonWakeup()). It is then a tap (accepted where that is the
  // gesture), or the first click of a double, whose window starts at the first sample.
  WakeGate(const Gestures gestures, const uint16_t requiredMs, const uint16_t heldBeforeMs = 0,
           const unsigned long originMs = 0, const bool wokeOnPress = false)
      : gestures_(gestures),
        requiredMs_(requiredMs),
        heldBeforeMs_(heldBeforeMs),
        originMs_(originMs),
        wokeOnPress_(wokeOnPress) {}

  // One reading of the pin. True once the verdict is reached; later samples change nothing.
  bool sample(const bool pressed, const unsigned long nowMs) {
    if (decided_) return true;
    if (!started_) {
      started_ = true;
      firstSampleMs_ = nowMs;
      lastSeenPressedMs_ = nowMs;
      if (!pressed && !wokeOnPress_) return decide(Verdict::NotPressed, nowMs, 0);
      if (gestures_.shortAllowed) return decide(Verdict::ShortPress, nowMs, 0);
      // Over before the gate could time it, so not a hold. Only a double click can still come of it.
      if (!pressed && !gestures_.doubleClick) return decide(Verdict::NotPressed, nowMs, 0);
    }
    if (pressed) {
      if (releasing_) {
        // The pin was released and is pressed again: either a second press, or the first press bouncing. The gap
        // decides. A second press ends the first before the hold (a hold is decided while still down): the second
        // click of a double where that is the gesture, refused otherwise.
        if (nowMs - releaseSeenAtMs_ >= RELEASE_DEBOUNCE_MS) {
          return decide(gestures_.doubleClick ? Verdict::DoubleClick : Verdict::ReleasedEarly, nowMs,
                        lastSeenPressedMs_ - firstSampleMs_);
        }
        releasing_ = false;  // bounce: still the same press
      }
      lastSeenPressedMs_ = nowMs;
      const unsigned long sinceOrigin = nowMs >= originMs_ ? nowMs - originMs_ : 0;
      if (gestures_.longHold && sinceOrigin + heldBeforeMs_ >= requiredMs_) {
        return decide(Verdict::LongHold, nowMs, nowMs - firstSampleMs_);
      }
      return false;
    }
    if (!releasing_) {
      releasing_ = true;
      releaseSeenAtMs_ = nowMs;
    }
    const unsigned long releasedFor = nowMs - releaseSeenAtMs_;
    // Released before the long-hold threshold. A double-click gesture gets one more chance: a second press within the
    // window after this release, handled above.
    if (!gestures_.doubleClick) {
      if (releasedFor >= BOUNCE_TOLERANCE_MS)
        return decide(Verdict::ReleasedEarly, nowMs, lastSeenPressedMs_ - firstSampleMs_);
    } else if (releasedFor >= DOUBLE_WINDOW_MS) {
      return decide(Verdict::NoSecondPress, nowMs, lastSeenPressedMs_ - firstSampleMs_);
    }
    return false;
  }

  bool decided() const { return decided_; }
  Verdict verdict() const { return verdict_; }
  unsigned long decidedAtMs() const { return decidedAtMs_; }
  // How long the gate itself saw the first press, from its first sample: NOT the user's real hold, which began before
  // the gate did.
  unsigned long heldMs() const { return heldMs_; }

 private:
  bool decide(const Verdict verdict, const unsigned long nowMs, const unsigned long heldMs) {
    decided_ = true;
    verdict_ = verdict;
    decidedAtMs_ = nowMs;
    heldMs_ = heldMs;
    return true;
  }

  Gestures gestures_{};
  uint16_t requiredMs_ = 0;
  uint16_t heldBeforeMs_ = 0;
  unsigned long originMs_ = 0;
  bool wokeOnPress_ = false;

  bool started_ = false;
  bool decided_ = false;
  // A release is being timed. Not a zero time: 0 is a valid sample time.
  bool releasing_ = false;
  Verdict verdict_ = Verdict::NotPressed;
  unsigned long firstSampleMs_ = 0;
  unsigned long lastSeenPressedMs_ = 0;
  unsigned long releaseSeenAtMs_ = 0;
  unsigned long decidedAtMs_ = 0;
  unsigned long heldMs_ = 0;
};

// Which press of the power button is new. With the pin released at the start, any press is new. Otherwise a press is
// new only after the pin was seen released for RELEASE_STABLE_MS without a break, so the hold that started a sleep and
// its release bounce do not count. Once armed it stays armed. A caller whose press the gate refused starts a new
// FreshPress(false).
class FreshPress {
 public:
  static constexpr unsigned long RELEASE_STABLE_MS = 200;  // serviceBootPowerRelease()'s window (src/main.cpp)

  constexpr explicit FreshPress(const bool releasedAtStart) : armed_(releasedAtStart) {}

  // One reading of the pin. True: the pin is pressed and the press is new.
  bool sample(const bool pressed, const unsigned long nowMs) {
    if (armed_) return pressed;
    if (pressed) {
      releasing_ = false;  // still the old press, or a bounce: the window starts again
      return false;
    }
    if (!releasing_) {
      releasing_ = true;
      releasedSince_ = nowMs;
    }
    if (nowMs - releasedSince_ >= RELEASE_STABLE_MS) armed_ = true;
    return false;
  }

 private:
  bool armed_ = false;
  // A release is being timed. Not a zero time: 0 is a valid sample time.
  bool releasing_ = false;
  unsigned long releasedSince_ = 0;
};

// The power watch of the X3/X4 sleep-events boot, as a pure stepper: FreshPress finds a press that began after the
// last one ended, and a WakeGate started at that press's first reading judges it, the hold counted from there. It
// never waits, so a timer can feed it every POLL_INTERVAL_MS while the boot blocks in a request. A refused press is
// counted and let go: the next one counts after a release.
class WakeWatch {
 public:
  WakeWatch(const WakeGate::Gestures gestures, const uint16_t requiredMs, const bool releasedAtStart)
      : gestures_(gestures), requiredMs_(requiredMs), gate_(gestures, requiredMs), fresh_(releasedAtStart) {}

  // One reading of the pin. True once a press the gestures accept was made; later readings change nothing.
  bool sample(const bool pressed, const unsigned long nowMs) {
    if (accepted_) return true;
    if (!judging_) {
      if (!fresh_.sample(pressed, nowMs)) return false;
      gate_ = WakeGate(gestures_, requiredMs_, 0, nowMs);
      judging_ = true;
    }
    if (!gate_.sample(pressed, nowMs)) return false;
    judging_ = false;
    switch (gate_.verdict()) {
      case WakeGate::Verdict::ShortPress:
      case WakeGate::Verdict::LongHold:
      case WakeGate::Verdict::DoubleClick:
        accepted_ = true;
        verdict_ = gate_.verdict();
        return true;
      case WakeGate::Verdict::NotPressed:  // not reached: the gate starts on a pressed reading
      case WakeGate::Verdict::ReleasedEarly:
      case WakeGate::Verdict::NoSecondPress:
        break;
    }
    refusals_++;
    lastRefusal_ = gate_.verdict();
    fresh_ = FreshPress(false);
    return false;
  }

  bool accepted() const { return accepted_; }
  // A new press is down or just released and its verdict is not in yet: a caller about to stop sampling waits for it,
  // or the press is lost.
  bool judging() const { return judging_; }
  // The accepted press's verdict; NotPressed before one.
  WakeGate::Verdict verdict() const { return verdict_; }
  // Presses the gestures refused so far, and the last one's verdict.
  unsigned refusals() const { return refusals_; }
  WakeGate::Verdict lastRefusal() const { return lastRefusal_; }

 private:
  WakeGate::Gestures gestures_;
  uint16_t requiredMs_;
  WakeGate gate_;
  FreshPress fresh_;
  bool judging_ = false;
  bool accepted_ = false;
  WakeGate::Verdict verdict_ = WakeGate::Verdict::NotPressed;
  unsigned refusals_ = 0;
  WakeGate::Verdict lastRefusal_ = WakeGate::Verdict::NotPressed;
};

// Whether the pin reads released at every POLL_INTERVAL_MS step across BOUNCE_TOLERANCE_MS. One reading is not enough
// where a held press passed on as released would wake the device from its own sleep gesture: a contact bounce mid-hold
// reads released for a moment, the dropout WakeGate tolerates. A pressed reading answers at once, so a held button
// costs no wait.
template <typename Pressed, typename Wait>
bool releasedThroughout(Pressed pressed, Wait wait) {
  for (unsigned long t = 0;; t += WakeGate::POLL_INTERVAL_MS) {
    if (pressed()) return false;
    if (t >= WakeGate::BOUNCE_TOLERANCE_MS) return true;
    wait(WakeGate::POLL_INTERVAL_MS);
  }
}
