#pragma once

#include <cstdint>

// When the reader leaves the USB bus for a moment, so that a computer back from standby takes it up again.
//
// A computer in standby sends no USB frames. Most boards cannot tell that from a pulled cable, so the idle loop
// light-sleeps, and a sleeping chip answers nothing on USB while its pull-up still says "a device is here". Windows
// stops reading the serial port after unanswered requests and starts again only once the device was gone: on a Murphy
// M3 (2026-12-25) the frames were back and the chip was awake and took every command, but nobody fetched its answers.
//
// So once frames are back after the chip slept, and nobody has read from it for kSettleMs, the pull-up goes off for
// kDetachedMs. A host that reads has a working link and is left alone. So is the first host since boot: it is
// enumerating the reader at that moment, not remembering it. A later plug into a computer is the same case, but the
// chip cannot tell it from a return: after a sleep each one costs a reconnect, a second after the port appears, unless
// a program reads by then.
class UsbHostReturn {
 public:
  enum class Step : uint8_t { None, Detach, Attach };

  // The computer is still waking when its first frames come. Also the time a program has to show that it reads.
  static constexpr unsigned long kSettleMs = 1000;
  // What CMD:LSLEEP leaves the bus for: an X4 Pro and a Murphy M3 came back with it.
  static constexpr unsigned long kDetachedMs = 50;
  // No frames come until the host has reset the port; the chip has to stay awake for it.
  static constexpr unsigned long kEnumerateMs = 5000;

  // The chip was halted for a slice and answered nothing.
  void noteSlept() { slept_ = hostSeen_; }

  // One reading per loop pass. `hostLink`: the host's frames arrive. `hostReads`: it asked the serial port for data
  // since the last pass. The caller switches the pull-up as told.
  Step update(const bool hostLink, const bool hostReads, const unsigned long nowMs) {
    switch (phase_) {
      case Phase::Watching:
        if (!hostLink) return Step::None;
        hostSeen_ = true;
        if (slept_) enter(Phase::Settling, nowMs);
        return Step::None;
      case Phase::Settling:
        if (!hostLink) {
          phase_ = Phase::Watching;  // slept_ stays: the next return settles anew
          return Step::None;
        }
        if (hostReads) {
          slept_ = false;
          phase_ = Phase::Watching;
          return Step::None;
        }
        if (nowMs - sinceMs_ < kSettleMs) return Step::None;
        slept_ = false;
        enter(Phase::Detached, nowMs);
        return Step::Detach;
      case Phase::Detached:
        if (nowMs - sinceMs_ < kDetachedMs) return Step::None;
        enter(Phase::Enumerating, nowMs);
        return Step::Attach;
      case Phase::Enumerating:
        if (nowMs - sinceMs_ >= kEnumerateMs) phase_ = Phase::Watching;
        return Step::None;
    }
    return Step::None;
  }

  // The frames are gone because we left: counts as connected, or the chip would sleep through the host's return.
  bool holdsLink() const { return phase_ == Phase::Detached || phase_ == Phase::Enumerating; }

 private:
  enum class Phase : uint8_t { Watching, Settling, Detached, Enumerating };

  void enter(const Phase phase, const unsigned long nowMs) {
    phase_ = phase;
    sinceMs_ = nowMs;
  }

  Phase phase_ = Phase::Watching;
  bool hostSeen_ = false;  // since boot
  bool slept_ = false;     // since the host's frames were last there
  unsigned long sinceMs_ = 0;
};
