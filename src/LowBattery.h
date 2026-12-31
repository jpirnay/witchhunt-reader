#pragma once

#include <cstdint>

// What a battery that runs down asks for: a word to the reader while there is time to find a cable, a second one when
// there is little, and the device put to sleep by itself before the supply gives way under it. Until this the reader
// ran until the power broke off, in the middle of whatever it was writing to the card.
//
// The levels and the rule that a warning comes again only after a clear recovery are ported from crosspoint-aurora
// (jetaudio), checkLowBattery() in its src/main.cpp; the voltage a low percentage has to agree with, the readings in a
// row and the split between boards with a gauge and boards without are this fork's.
//
// The decisions alone, apart from the HAL and the screen, so the host can test them. Integers only: the C3 has no FPU.
class LowBattery {
 public:
  // One look at the battery. The board says what it could not read: a gauge that does not answer must not read as
  // empty.
  struct Reading {
    bool percentKnown = false;
    uint16_t percent = 0;
    uint16_t millivolts = 0;  // 0: not known
    bool charging = false;    // power comes in: nothing to protect
  };

  enum class Step : uint8_t {
    None,
    WarnLow,
    WarnCritical,
    Sleep,
  };

  static constexpr const char* stepName(const Step step) {
    switch (step) {
      case Step::None:
        return "nothing to do";
      case Step::WarnLow:
        return "low";
      case Step::WarnCritical:
        return "nearly empty";
      case Step::Sleep:
        return "empty";
    }
    return "";
  }

  static constexpr uint16_t kLowPercent = 15;
  static constexpr uint16_t kCriticalPercent = 5;
  static constexpr uint16_t kEmptyPercent = 2;
  // The voltage alone says empty: a loaded Li-ion cell with next to nothing left, above where the 3.3 V supply drops
  // out.
  static constexpr uint16_t kEmptyMillivolts = 3400;
  // Above it a percentage is not believed when it says empty: a gauge that lost its learned capacity reports 0 % on a
  // full cell, and a device that went to sleep on that word could not be used at all. On a board that works the
  // percentage out from the voltage this is the level that counts: 0 % there is anything under 3565 mV.
  static constexpr uint16_t kEmptyBelievedBelowMillivolts = 3500;
  // A warning is given again once the level was left by this much, so a reading that flickers around it says it once.
  static constexpr uint16_t kRearmMargin = 3;
  // The same answer this often in a row, kEveryMs apart: Wi-Fi and a refresh pull the voltage down for a moment. For
  // the sleep it is also the time a reader has who wakes the empty device to look something up.
  static constexpr uint8_t kReadingsToWarn = 2;
  static constexpr uint8_t kReadingsToSleep = 4;
  static constexpr uint32_t kEveryMs = 30UL * 1000UL;

  Step step(const Reading& reading) {
    if (reading.charging) {
      *this = LowBattery{};
      return Step::None;
    }
    if (!reading.percentKnown) return Step::None;
    const Level now = levelOf(reading);
    if (now != seen_) {
      seen_ = now;
      inARow_ = 0;
    }
    if (inARow_ < UINT8_MAX) inARow_++;
    rearm(reading.percent, now);

    if (now == Level::Empty && inARow_ >= kReadingsToSleep) return Step::Sleep;
    if (now == Level::Fine || inARow_ < kReadingsToWarn) return Step::None;
    // An empty battery that was not warned of (a wake at the end of the charge) gets the last warning first.
    const Level warning = now == Level::Empty ? Level::Critical : now;
    if (warned_ >= warning) return Step::None;
    warned_ = warning;
    return warning == Level::Critical ? Step::WarnCritical : Step::WarnLow;
  }

 private:
  enum class Level : uint8_t { Fine, Low, Critical, Empty };

  static Level levelOf(const Reading& reading) {
    const bool voltageKnown = reading.millivolts != 0;
    if (voltageKnown && reading.millivolts <= kEmptyMillivolts) return Level::Empty;
    // Without a voltage to agree with it, a percentage warns and never puts the device to sleep.
    if (reading.percent <= kEmptyPercent && voltageKnown && reading.millivolts <= kEmptyBelievedBelowMillivolts) {
      return Level::Empty;
    }
    if (reading.percent <= kCriticalPercent) return Level::Critical;
    if (reading.percent <= kLowPercent) return Level::Low;
    return Level::Fine;
  }

  void rearm(const uint16_t percent, const Level now) {
    if (now == Level::Empty) return;
    if (warned_ == Level::Critical && percent > kCriticalPercent + kRearmMargin) warned_ = Level::Low;
    if (warned_ == Level::Low && percent > kLowPercent + kRearmMargin) warned_ = Level::Fine;
  }

  Level seen_ = Level::Fine;
  Level warned_ = Level::Fine;
  uint8_t inARow_ = 0;
};
