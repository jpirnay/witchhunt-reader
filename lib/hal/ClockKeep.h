#pragma once

#include <cstdint>

// The software clock of a board without a clock chip (the X4), across deep sleeps and resets, and the one rate it
// learns from NTP. Pure and integer only, so the host tests hold it (test/clock_keep): nothing here reads a register or
// the time; HalClock feeds it. The measurements behind it: docs/design/software-clock.md.
//
// The rule it serves: while the chip runs, the IDF keeps the wall clock and nobody corrects it. Across a reset or a
// deep sleep the clock is an anchor (wall clock and slow-clock tick counter read together) plus the ticks counted
// since. A deep sleep's ticks come from RC_FAST/256, which the firmware puts on the counter just before the sleep, and
// are converted with a reading of that oscillator taken at a fixed point of the wake, times a rate that stands for
// the difference between the chip asleep and the chip just woken. Never with a reading from before the sleep, and
// never with a temperature model.
namespace clock_keep {

constexpr int kCalFractBits = 19;  // RTC_CLK_CAL_FRACT: a calibration is microseconds per tick in Q13.19
constexpr int64_t kUsPerSecond = 1000000;

// A calibration a slow clock can have: 2..64 us a tick. RC_SLOW is about 7 us, RC_FAST/256 about 14 us, a 32 kHz
// crystal 30.5 us. 0 is the IDF's "calibration timed out".
constexpr uint32_t kCalMin = uint32_t{2} << kCalFractBits;
constexpr uint32_t kCalMax = uint32_t{64} << kCalFractBits;
constexpr bool calPlausible(const uint32_t cal) { return cal >= kCalMin && cal <= kCalMax; }

// `ticks` in microseconds at `cal`, rounded to nearest. ticks < 2^48 (the counter's width) and cal <= kCalMax (2^25):
// lo x cal < 2^57, hi x cal < 2^41 before its shift by 13.
constexpr uint64_t ticksToUs(const uint64_t ticks, const uint32_t cal) {
  const uint64_t lo = ticks & 0xFFFFFFFFu;
  const uint64_t hi = ticks >> 32;
  return ((lo * cal + (uint64_t{1} << (kCalFractBits - 1))) >> kCalFractBits) + ((hi * cal) << (32 - kCalFractBits));
}

// `us` in ticks at `cal`, rounded to nearest; 0 for a calibration that cannot be. For the seconds a boot has run, not
// for a sleep: us is clamped to 2^44 (203 days) so the shift stays inside 64 bits.
constexpr uint64_t usToTicks(uint64_t us, const uint32_t cal) {
  if (!calPlausible(cal)) return 0;
  if (us > (uint64_t{1} << 44)) us = uint64_t{1} << 44;
  return ((us << kCalFractBits) + cal / 2) / cal;
}

// `us` x (1 + ppb / 10^9), the correction truncated toward zero. us < 2^57, |ppb| <= kMaxRatePpb (< 2^25):
// us / 10^9 < 2^28 and us % 10^9 < 2^30, so neither product passes 2^55.
constexpr int32_t kMaxRatePpb = 20000000;  // 2 %: past it a rate is a fault, not an oscillator
constexpr uint64_t applyRatePpb(const uint64_t us, int32_t ppb) {
  if (ppb > kMaxRatePpb) ppb = kMaxRatePpb;
  if (ppb < -kMaxRatePpb) ppb = -kMaxRatePpb;
  const auto u = static_cast<int64_t>(us);
  return static_cast<uint64_t>(u + u / 1000000000 * ppb + u % 1000000000 * ppb / 1000000000);
}

// ---- Bench constants (one X4, USB power, one room temperature) ----

// The wake reading: one calibration of RC_FAST/256 over this many of its cycles (14 ms), first thing in setup().
// The calibration's timeout field overflows at 8192 cycles of this source, and it then returns 0 at once.
constexpr uint32_t kWakeCalCycles = 1024;

// Sleep ticks x that reading counted 1,468 ppm too long (mean of ten sleeps, sd 130; twenty later ones: 1,505, sd 157):
// the oscillator is slower in the just-woken chip than it was asleep. 1 / 1.001468 - 1. The learner trims it per
// device.
constexpr int32_t kDefaultFastRatePpb = -1466000;

// From the boot code switching the counter back to RC_SLOW to esp_timer's zero. The boot's own 576-cycle calibration
// alone is 4.2 ms of it; 8 ms fits the 20 s sleep of the bench within 2 ms. Being off by a millisecond costs a
// millisecond a wake.
constexpr uint32_t kBootSlowGapUs = 8000;

// ---- The snapshot (RTC memory, RTC_NOINIT_ATTR) ----
// One struct, one magic, one checksum. The magic is the layout's version: a build that does not know it reads the
// snapshot as none. Earlier layouts, all read as none here: 0xC10C4B1D (a float temperature), 0xC10C4B1E.
constexpr uint32_t kSnapshotMagic = 0xC10C4B21;

enum SnapshotFlags : uint32_t {
  kArmed = 1u << 0,     // sealed for a deep sleep and not yet taken up by a boot
  kOnRcFast = 1u << 1,  // the counter was put on RC_FAST/256 at the seal: ticks since are that oscillator's
  // The wall clock was seeded from NVS after the time was lost (a power-on, the rail cut in a sleep): no earlier than
  // the truth, by an unknown amount. Not the time of day until a sync or a client sets it.
  kLowerBound = 1u << 2,
};

// No member initializers: the one instance lives in RTC_NOINIT memory, which no constructor may touch. Snapshot{} is
// all zeros, which is no snapshot.
struct Snapshot {
  uint32_t magic;
  uint32_t flags;
  int64_t anchorWallUs;  // the wall clock ...
  uint64_t anchorTicks;  // ... at this reading of the tick counter
  uint32_t fastCal;      // the last good wake reading of RC_FAST/256: stands in when a wake's reading fails
  int32_t fastRatePpb;   // the rate in use, so a restore needs no NVS read
  int64_t syncWallUs;    // NTP time of the last sync in this unbroken run of the clock, 0 when none
  uint64_t deepSleptUs;  // deep sleep on RC_FAST/256 counted since that sync
  uint32_t sleeps;       // deep sleeps since that sync (for the log)
  uint32_t checksum;
};
static_assert(sizeof(Snapshot) == 56, "the snapshot's layout is part of its magic");

constexpr uint32_t fnv1a(uint32_t hash, const uint64_t value, const int bytes) {
  for (int i = 0; i < bytes; ++i) {
    hash ^= static_cast<uint8_t>(value >> (8 * i));
    hash *= 16777619u;
  }
  return hash;
}

// Over the fields by value, so padding and byte order of the struct play no part.
constexpr uint32_t snapshotChecksum(const Snapshot& s) {
  uint32_t h = 2166136261u;
  h = fnv1a(h, s.magic, 4);
  h = fnv1a(h, s.flags, 4);
  h = fnv1a(h, static_cast<uint64_t>(s.anchorWallUs), 8);
  h = fnv1a(h, s.anchorTicks, 8);
  h = fnv1a(h, s.fastCal, 4);
  h = fnv1a(h, static_cast<uint32_t>(s.fastRatePpb), 4);
  h = fnv1a(h, static_cast<uint64_t>(s.syncWallUs), 8);
  h = fnv1a(h, s.deepSleptUs, 8);
  h = fnv1a(h, s.sleeps, 4);
  return h;
}

constexpr int64_t kMinWallUs = int64_t{1735689600} * kUsPerSecond;  // 2025-01-01
constexpr int64_t kMaxWallUs = int64_t{4102444800} * kUsPerSecond;  // 2100-01-01

constexpr bool snapshotValid(const Snapshot& s) {
  return s.magic == kSnapshotMagic && s.checksum == snapshotChecksum(s) && s.anchorWallUs >= kMinWallUs &&
         s.anchorWallUs <= kMaxWallUs && s.fastRatePpb >= -kMaxRatePpb && s.fastRatePpb <= kMaxRatePpb;
}

// What the wall clock handed to anchored() is.
enum class Known : uint8_t {
  AsBefore,    // a re-anchor of the running clock: whatever it was
  TimeOfDay,   // just set by NTP, a client or a clock chip
  LowerBound,  // just seeded from NVS after the time was lost
};

// A snapshot for a clock that was just set, restored or read again: the anchor, nothing armed. `previous` gives the
// rate, the stand-in reading and the learner's counters when it is valid; otherwise `fastRatePpb` (from NVS or the
// default). A clock that was set or seeded begins a new run: the learner has no interval across it.
constexpr Snapshot anchored(const Snapshot& previous, const int64_t wallUs, const uint64_t ticks,
                            const int32_t fastRatePpb, const Known known) {
  Snapshot s = snapshotValid(previous) ? previous : Snapshot{};
  if (s.magic != kSnapshotMagic) s.fastRatePpb = fastRatePpb;
  s.magic = kSnapshotMagic;
  s.flags = known == Known::LowerBound ? kLowerBound : known == Known::AsBefore ? (s.flags & kLowerBound) : 0u;
  if (known != Known::AsBefore) {
    s.syncWallUs = 0;
    s.deepSleptUs = 0;
    s.sleeps = 0;
  }
  s.anchorWallUs = wallUs;
  s.anchorTicks = ticks;
  s.checksum = snapshotChecksum(s);
  return s;
}

// An NTP sync, after anchored(..., Known::TimeOfDay): the learner's next interval starts here, at the learned rate.
constexpr void markSynced(Snapshot& s, const int64_t ntpWallUs, const int32_t fastRatePpb) {
  s.syncWallUs = ntpWallUs;
  s.fastRatePpb = fastRatePpb;
  s.checksum = snapshotChecksum(s);
}

constexpr bool timeOfDayKnown(const Snapshot& s) { return snapshotValid(s) && (s.flags & kLowerBound) == 0; }

// The seal: the last thing before esp_deep_sleep_start(). `wallUs` and `ticks` are read back to back, and when
// `onRcFast` the counter's source is switched in the next statement, so every tick after the anchor is RC_FAST/256's
// until the next boot switches back.
constexpr void seal(Snapshot& s, const int64_t wallUs, const uint64_t ticks, const bool onRcFast) {
  s.flags = (s.flags & kLowerBound) | kArmed | (onRcFast ? kOnRcFast : 0u);
  s.anchorWallUs = wallUs;
  s.anchorTicks = ticks;
  s.checksum = snapshotChecksum(s);
}

// What a boot knows when it takes the snapshot up.
struct Wake {
  uint64_t ticksNow = 0;       // rtc_time_get()
  uint64_t sinceSwitchUs = 0;  // esp_timer at that reading + kBootSlowGapUs: how long the counter is back on RC_SLOW
  uint32_t slowCal = 0;        // the IDF's boot calibration of RC_SLOW (esp_clk_slowclk_cal_get())
  uint32_t fastCal = 0;        // this wake's reading of RC_FAST/256, 0 when none was taken or it failed
  bool rtcDomainKept = false;  // the reset left the counter running: not power-on, not the RTC watchdog
};

enum class Restore : uint8_t {
  TimeLost,   // no snapshot, a reset of the RTC domain, the counter behind its anchor, or nothing to convert with
  Reset,      // a restart, a crash, a USB reset while awake: anchor + RC_SLOW ticks x the boot calibration
  DeepSleep,  // a wake from a sealed sleep
};

struct Restored {
  Restore kind = Restore::TimeLost;
  int64_t wallUs = 0;      // the wall clock at `ticksNow`
  uint64_t elapsedUs = 0;  // what was added to the anchor
  uint64_t asleepUs = 0;   // the deep sleep in it
};

constexpr uint64_t kMaxRestoreUs = uint64_t{5} * 365 * 86400 * kUsPerSecond;  // 5 years, as restore() bounds it today

constexpr Restored restoreFrom(const Snapshot& s, const Wake& w) {
  if (!snapshotValid(s) || !w.rtcDomainKept || w.ticksNow < s.anchorTicks || !calPlausible(w.slowCal)) return {};
  const uint64_t ticks = w.ticksNow - s.anchorTicks;
  if ((s.flags & kArmed) == 0) {
    const uint64_t elapsed = ticksToUs(ticks, w.slowCal);
    if (elapsed > kMaxRestoreUs) return {};
    return {Restore::Reset, s.anchorWallUs + static_cast<int64_t>(elapsed), elapsed, 0};
  }
  uint64_t asleep = 0;
  uint64_t awake = 0;
  if ((s.flags & kOnRcFast) != 0) {
    // The counter holds two kinds of tick: RC_FAST/256's up to the boot's switch, RC_SLOW's since. The second kind
    // is known from the crystal's time since the switch.
    const uint32_t fastCal = calPlausible(w.fastCal) ? w.fastCal : s.fastCal;
    if (!calPlausible(fastCal)) return {};
    uint64_t slowTicks = usToTicks(w.sinceSwitchUs, w.slowCal);
    if (slowTicks > ticks) slowTicks = ticks;  // a sleep that never began
    awake = ticksToUs(slowTicks, w.slowCal);
    asleep = applyRatePpb(ticksToUs(ticks - slowTicks, fastCal), s.fastRatePpb);
  } else {
    // A sleep on RC_SLOW (a board the switch is not built for, or a switch that failed): the boot calibration is the
    // earliest reading of the oscillator there is. On the bench X4 it missed the sleep by 469 ppm (1 sd).
    asleep = ticksToUs(ticks, w.slowCal);
  }
  const uint64_t elapsed = asleep + awake;
  if (elapsed > kMaxRestoreUs) return {};
  return {Restore::DeepSleep, s.anchorWallUs + static_cast<int64_t>(elapsed), elapsed, asleep};
}

// Takes the snapshot up: the anchor moves to `w.ticksNow`, nothing stays armed, the sleep is counted for the learner
// and a good reading is kept as the next stand-in. Used by restore() and by a boot that goes back to sleep before it
// (a refused power press): that one seals again straight after. Restore::TimeLost leaves the snapshot untouched.
constexpr Restored takeUp(Snapshot& s, const Wake& w) {
  const Restored r = restoreFrom(s, w);
  if (r.kind == Restore::TimeLost) return r;
  if (r.kind == Restore::DeepSleep) {
    s.sleeps += 1;
    if ((s.flags & kOnRcFast) != 0) {
      s.deepSleptUs += r.asleepUs;  // the learner's: its rate applies to no other sleep
      if (calPlausible(w.fastCal)) s.fastCal = w.fastCal;
    }
  }
  s.flags &= kLowerBound;
  s.anchorWallUs = r.wallUs;
  s.anchorTicks = w.ticksNow;
  s.checksum = snapshotChecksum(s);
  return r;
}

// ---- The learner ----
// One number: how much faster or slower the sleeps ran than ticks x the wake reading said, in parts per billion.
//
// It learns the RESIDUAL: the error NTP found on a clock that already had the current rate applied, over the deep
// sleep in the interval, added to the rate at a quarter weight. An error of zero changes nothing. (The model this
// replaces blended the residual in as if it were the absolute value, so a perfect clock pulled its scale to the
// floor.) A quarter, because one sleep's own scatter (157 ppm on the bench) is as large as what there is to learn.
enum class Learned : uint8_t {
  Updated,
  NoInterval,        // no earlier sync in this run of the clock, or the time was lost in between
  SleepTooShort,     // under kMinLearnSleepUs of deep sleep: the sync's own error would weigh too much
  SleepShareTooLow,  // under three quarters of the interval was deep sleep: the error is not the sleep's alone
  ErrorImplausible,  // past 2 % of the sleep: time was lost or set, this is not a rate
};

struct LearnResult {
  int32_t ratePpb = 0;
  Learned verdict = Learned::NoInterval;
};

constexpr int64_t kMinLearnSleepUs = int64_t{6} * 3600 * kUsPerSecond;
constexpr int64_t kMaxLearnSpanUs = int64_t{1} << 55;  // 1100 years: keeps errorUs x 1000 inside 64 bits
constexpr int32_t kMaxResidualPpb = 2000000;           // one sync moves the rate by 500 ppm at most (a quarter of this)

// `errorUs` is local minus NTP, read before the sync set the clock (negative: the clock was behind). `intervalUs` is
// this sync's NTP time minus the previous sync's. `deepSleptUs` is the deep sleep the clock counted in between.
constexpr LearnResult learnFastRate(const int32_t ratePpb, const int64_t errorUs, const int64_t intervalUs,
                                    const int64_t deepSleptUs) {
  if (intervalUs <= 0 || deepSleptUs <= 0 || intervalUs > kMaxLearnSpanUs || deepSleptUs > kMaxLearnSpanUs) {
    return {ratePpb, Learned::NoInterval};
  }
  if (deepSleptUs < kMinLearnSleepUs) return {ratePpb, Learned::SleepTooShort};
  if (deepSleptUs / 3 < intervalUs / 4) return {ratePpb, Learned::SleepShareTooLow};
  const int64_t magnitude = errorUs < 0 ? -errorUs : errorUs;
  if (magnitude > deepSleptUs / 50) return {ratePpb, Learned::ErrorImplausible};
  // A clock found behind counted the sleep short: the rate goes up.
  int64_t residual = -(errorUs * 1000) / (deepSleptUs / kUsPerSecond);
  if (residual > kMaxResidualPpb) residual = kMaxResidualPpb;
  if (residual < -kMaxResidualPpb) residual = -kMaxResidualPpb;
  int64_t next = ratePpb + residual / 4;
  if (next > kMaxRatePpb) next = kMaxRatePpb;
  if (next < -kMaxRatePpb) next = -kMaxRatePpb;
  return {static_cast<int32_t>(next), Learned::Updated};
}

// NVS takes the rate when it moved this far from what is stored: no write for noise.
constexpr int32_t kRateWriteStepPpb = 10000;
constexpr bool rateWorthWriting(const int32_t stored, const int32_t now) {
  const int64_t d = static_cast<int64_t>(now) - stored;
  return d >= kRateWriteStepPpb || d <= -kRateWriteStepPpb;
}

// An NTP timestamp's fraction (2^-32 s) in microseconds, rounded down.
constexpr uint32_t ntpFractionUs(const uint32_t fraction) {
  return static_cast<uint32_t>((static_cast<uint64_t>(fraction) * kUsPerSecond) >> 32);
}

}  // namespace clock_keep
