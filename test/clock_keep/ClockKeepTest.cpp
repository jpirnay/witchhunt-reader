// The software clock's arithmetic (lib/hal/ClockKeep.h): tick conversions, the snapshot, what a boot makes of it, and
// the NTP learner.
#include <ClockKeep.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <random>

namespace {
using namespace clock_keep;

// The bench X4's oscillators: RC_SLOW awake, RC_FAST/256 at the wake.
constexpr uint32_t kSlow = 3566410;  // 6.80 us a tick
constexpr uint32_t kFast = 7256666;  // 13.84 us a tick
// The rate the logged sleeps below are checked at. Their own, so a new default does not move them.
constexpr int32_t kBenchRatePpb = -1432000;
constexpr int64_t kWall = int64_t{1797359418} * kUsPerSecond + 250000;
constexpr int64_t kHour = int64_t{3600} * kUsPerSecond;
__extension__ typedef unsigned __int128 U128;

Snapshot fresh(const int32_t rate = kBenchRatePpb) {
  return anchored(Snapshot{}, kWall, 5000000000ull, rate, Known::TimeOfDay);
}

Snapshot sealedAt(const uint64_t ticks, const bool onRcFast = true, const int32_t rate = kBenchRatePpb) {
  Snapshot s = fresh(rate);
  seal(s, kWall, ticks, onRcFast);
  return s;
}

Wake wakeAt(const uint64_t ticksNow, const uint64_t sinceSwitchUs = 21414 + kBootSlowGapUs,
            const uint32_t fast = kFast) {
  return {ticksNow, sinceSwitchUs, kSlow, fast, true};
}

// Run 41 of the bench as logged: sealed at tick 2239183061, the wake's record at 2282501503 with esp_timer at 21414 us,
// RC_SLOW's boot calibration 3566410, the wake reading 7256666. The PC counted 598.702626 s.
constexpr uint64_t kRun41Seal = 2239183061ull;
constexpr int64_t kRun41Us = 598702626;
Wake run41Wake() { return {2282501503ull, 21414 + kBootSlowGapUs, 3566410, 7256666, true}; }

int64_t s64(const uint64_t v) { return static_cast<int64_t>(v); }

Snapshot resealedChecksum(Snapshot s) {
  s.checksum = snapshotChecksum(s);
  return s;
}
}  // namespace

// ---- Conversions ----

TEST(ClockKeepTicks, MatchExactArithmeticOverTheCountersRange) {
  std::mt19937_64 rng(1);
  for (int i = 0; i < 1000000; ++i) {
    const uint64_t ticks = rng() >> (16 + rng() % 48);
    const uint32_t cal = kCalMin + static_cast<uint32_t>(rng() % (kCalMax - kCalMin + 1));
    const auto exact = static_cast<uint64_t>((static_cast<U128>(ticks) * cal + (1u << 18)) >> 19);
    ASSERT_EQ(ticksToUs(ticks, cal), exact) << ticks << " ticks at " << cal;
  }
  EXPECT_EQ(ticksToUs(0, kSlow), 0u);
  // The counter's last value at the longest period a calibration may have: no overflow.
  EXPECT_LT(ticksToUs((uint64_t{1} << 48) - 1, kCalMax), uint64_t{1} << 63);
}

TEST(ClockKeepTicks, BackToTicksWithinATick) {
  std::mt19937_64 rng(2);
  for (int i = 0; i < 200000; ++i) {
    const uint64_t us = rng() % 100000000;                                 // a boot of up to 100 s
    ASSERT_NEAR(s64(ticksToUs(usToTicks(us, kSlow), kSlow)), s64(us), 4);  // half a 6.8 us tick, rounded twice
  }
  EXPECT_EQ(usToTicks(29414, kSlow), 4324u);  // run 41: 21.4 ms of esp_timer and the 8 ms gap
  EXPECT_EQ(usToTicks(1000000, 0), 0u);       // a calibration that timed out
  EXPECT_EQ(usToTicks(~uint64_t{0}, kCalMin), usToTicks(uint64_t{1} << 44, kCalMin));
}

TEST(ClockKeepTicks, Rate) {
  EXPECT_EQ(applyRatePpb(86400000000ull, 0), 86400000000ull);
  EXPECT_EQ(applyRatePpb(86400000000ull, 100000), 86408640000ull);  // +100 ppm of a day: 8.64 s
  EXPECT_EQ(applyRatePpb(86400000000ull, -100000), 86391360000ull);
  EXPECT_EQ(applyRatePpb(1000000000ull, 1), 1000000001ull);
  EXPECT_EQ(applyRatePpb(999999999ull, 1), 999999999ull);  // truncated toward zero
  EXPECT_EQ(applyRatePpb(86400000000ull, 2000000000), applyRatePpb(86400000000ull, kMaxRatePpb));  // clamped
  EXPECT_GT(applyRatePpb(uint64_t{1} << 56, kMaxRatePpb), uint64_t{1} << 56);                      // no overflow
}

TEST(ClockKeepTicks, NtpFractionInMicroseconds) {
  EXPECT_EQ(ntpFractionUs(0), 0u);
  EXPECT_EQ(ntpFractionUs(0x80000000u), 500000u);
  EXPECT_EQ(ntpFractionUs(0x40000000u), 250000u);
  EXPECT_EQ(ntpFractionUs(0xFFFFFFFFu), 999999u);
  EXPECT_EQ(ntpFractionUs(4295u), 1u);  // 4295 / 2^32 s = 1.00000761 us
}

// ---- The snapshot ----

TEST(ClockKeepSnapshot, OnlyAnIntactOneOfThisLayoutIsValid) {
  const Snapshot s = fresh();
  EXPECT_TRUE(snapshotValid(s));
  EXPECT_EQ(s.flags, 0u);
  EXPECT_EQ(s.fastRatePpb, kBenchRatePpb);

  Snapshot flipped = s;
  flipped.anchorTicks ^= 1;
  EXPECT_FALSE(snapshotValid(flipped));
  for (const uint32_t old : {0xC10C4B1Eu, 0xC10C4B1Du, 0xC10C4B20u}) {
    Snapshot other = s;
    other.magic = old;
    EXPECT_FALSE(snapshotValid(resealedChecksum(other)));
  }
  EXPECT_FALSE(snapshotValid(Snapshot{}));  // erased RAM
  Snapshot ones{};
  ones.magic = ones.flags = ones.fastCal = ones.sleeps = ones.checksum = 0xFFFFFFFFu;
  ones.anchorWallUs = ones.syncWallUs = -1;
  ones.anchorTicks = ones.deepSleptUs = ~uint64_t{0};
  EXPECT_FALSE(snapshotValid(ones));
  // A clock never set (1970) and a rate out of range fail even with a good checksum.
  Snapshot unset = s;
  unset.anchorWallUs = 12345678;
  EXPECT_FALSE(snapshotValid(resealedChecksum(unset)));
  Snapshot wild = s;
  wild.fastRatePpb = kMaxRatePpb + 1;
  EXPECT_FALSE(snapshotValid(resealedChecksum(wild)));
}

TEST(ClockKeepSnapshot, ReanchoringKeepsTheRateAndTheLearnersCounters) {
  Snapshot counted = fresh();
  counted.deepSleptUs = 777;
  counted.syncWallUs = kWall - 5;
  counted = resealedChecksum(counted);
  const Snapshot again = anchored(counted, kWall + 1000, 6000000000ull, 123, Known::AsBefore);
  EXPECT_TRUE(snapshotValid(again));
  EXPECT_EQ(again.deepSleptUs, 777u);
  EXPECT_EQ(again.syncWallUs, kWall - 5);
  EXPECT_EQ(again.fastRatePpb, kBenchRatePpb);
  EXPECT_EQ(again.anchorWallUs, kWall + 1000);

  // From nothing: a new snapshot at the given rate.
  const Snapshot born = anchored(Snapshot{}, kWall, 1, 123, Known::AsBefore);
  EXPECT_TRUE(snapshotValid(born));
  EXPECT_EQ(born.fastRatePpb, 123);
  EXPECT_TRUE(timeOfDayKnown(born));

  // A clock that was set breaks the learner's interval; a sync starts the next one at the learned rate.
  Snapshot set = anchored(counted, kWall + 5, 6000000001ull, 123, Known::TimeOfDay);
  EXPECT_EQ(set.syncWallUs, 0);
  EXPECT_EQ(set.deepSleptUs, 0u);
  markSynced(set, kWall + 5, -1500000);
  EXPECT_TRUE(snapshotValid(set));
  EXPECT_EQ(set.syncWallUs, kWall + 5);
  EXPECT_EQ(set.fastRatePpb, -1500000);
}

// A clock seeded from NVS is no time of day until something sets it, through re-anchors, restarts and sleeps. A restart
// goes on from the anchor: it used to step back to the NVS value again each time.
TEST(ClockKeepSnapshot, ALowerBoundStaysOneUntilTheClockIsSet) {
  Snapshot s = anchored(Snapshot{}, kWall, 1000, kBenchRatePpb, Known::LowerBound);
  EXPECT_TRUE(snapshotValid(s));
  EXPECT_FALSE(timeOfDayKnown(s));
  s = anchored(s, kWall + 600 * kUsPerSecond, 90000000, 0, Known::AsBefore);
  EXPECT_FALSE(timeOfDayKnown(s));

  const Wake restart = {s.anchorTicks + usToTicks(1400000, kSlow), 30000, kSlow, 0, true};
  const Restored r = takeUp(s, restart);
  EXPECT_EQ(r.kind, Restore::Reset);
  EXPECT_NEAR(r.wallUs - kWall, 601400000, 4);
  EXPECT_FALSE(timeOfDayKnown(s));

  seal(s, s.anchorWallUs, s.anchorTicks, true);
  EXPECT_NE(s.flags & kArmed, 0u);
  EXPECT_FALSE(timeOfDayKnown(s));
  EXPECT_EQ(takeUp(s, wakeAt(s.anchorTicks + usToTicks(kHour, kFast))).kind, Restore::DeepSleep);
  EXPECT_FALSE(timeOfDayKnown(s));

  s = anchored(s, kWall + 9000 * kUsPerSecond, s.anchorTicks + 5, 0, Known::TimeOfDay);  // NTP
  EXPECT_TRUE(timeOfDayKnown(s));
  EXPECT_FALSE(timeOfDayKnown(Snapshot{}));
}

// ---- What a boot makes of it ----

TEST(ClockKeepRestore, AResetWhileAwakeCountsRcSlow) {
  const Snapshot s = fresh();
  const uint64_t ticks = usToTicks(1400000, kSlow);
  const Restored r = restoreFrom(s, wakeAt(s.anchorTicks + ticks, 30000, 0));
  EXPECT_EQ(r.kind, Restore::Reset);
  EXPECT_EQ(r.asleepUs, 0u);
  EXPECT_NEAR(r.wallUs - s.anchorWallUs, 1400000, 4);
  EXPECT_EQ(restoreFrom(s, wakeAt(s.anchorTicks)).wallUs, s.anchorWallUs);
}

TEST(ClockKeepRestore, TheTimeIsLostWithTheCounter) {
  for (const Snapshot& s : {fresh(), sealedAt(5000000000ull)}) {
    const Wake good = wakeAt(s.anchorTicks + 1000000);
    EXPECT_NE(restoreFrom(s, good).kind, Restore::TimeLost);
    EXPECT_EQ(restoreFrom(s, wakeAt(s.anchorTicks - 1)).kind, Restore::TimeLost);  // it started again
    Wake powerOn = good;
    powerOn.rtcDomainKept = false;
    EXPECT_EQ(restoreFrom(s, powerOn).kind, Restore::TimeLost);
    Wake noCal = good;
    noCal.slowCal = 0;
    EXPECT_EQ(restoreFrom(s, noCal).kind, Restore::TimeLost);
  }
  EXPECT_EQ(restoreFrom(Snapshot{}, wakeAt(1000)).kind, Restore::TimeLost);
}

// Logged sleeps of the bench X4 against the PC. The rate was fitted on these, so this holds the arithmetic, not the
// physics.
TEST(ClockKeepRestore, LoggedSleepsOnRcFast) {
  const Restored r = restoreFrom(sealedAt(kRun41Seal), run41Wake());
  EXPECT_EQ(r.kind, Restore::DeepSleep);
  EXPECT_EQ(s64(r.elapsedUs) - kRun41Us, -21350);
  EXPECT_EQ(r.elapsedUs - r.asleepUs, ticksToUs(4324, 3566410));  // the boot's 29.4 ms, counted on RC_SLOW
  EXPECT_EQ(r.wallUs, kWall + s64(r.elapsedUs));
  // Run 44, 30 minutes: 203 ms long.
  const Restored l =
      restoreFrom(sealedAt(2379215272ull), {2509215421ull, 21431 + kBootSlowGapUs, 3561586, 7255821, true});
  EXPECT_NEAR(s64(l.elapsedUs) - 1796311651, 203100, 100);
}

// The counter holds two kinds of tick after such a sleep. Taken as one kind, the boot's 29.4 ms would count 59.8.
TEST(ClockKeepRestore, TheBootsTicksAreSplitOff) {
  const Snapshot s = sealedAt(kRun41Seal);
  Wake noSplit = run41Wake();
  noSplit.sinceSwitchUs = 0;
  EXPECT_NEAR(s64(restoreFrom(s, noSplit).elapsedUs) - s64(restoreFrom(s, run41Wake()).elapsedUs), 30430, 100);
  // A sleep that never began (the button was down already): the boot's own milliseconds, nothing negative.
  const Restored none = restoreFrom(s, {s.anchorTicks + 3000, 29414, 3566410, 7256666, true});
  EXPECT_EQ(none.kind, Restore::DeepSleep);
  EXPECT_EQ(none.asleepUs, 0u);
  EXPECT_EQ(none.elapsedUs, ticksToUs(3000, 3566410));
}

TEST(ClockKeepRestore, AFailedWakeReadingFallsBackToTheLastGoodOne) {
  Wake noReading = run41Wake();
  noReading.fastCal = 0;
  Snapshot s = sealedAt(kRun41Seal);
  EXPECT_EQ(restoreFrom(s, noReading).kind, Restore::TimeLost);  // and none before it
  s.fastCal = 7256000;
  s = resealedChecksum(s);
  const Restored r = restoreFrom(s, noReading);
  EXPECT_EQ(r.kind, Restore::DeepSleep);
  EXPECT_NEAR(s64(r.elapsedUs), kRun41Us, 100000);
}

TEST(ClockKeepRestore, TheRateAppliesToTheSleepAlone) {
  Snapshot rated = sealedAt(kRun41Seal, true, kBenchRatePpb + 100000);
  // +100 ppm of the 599.6 s that ticks x reading give is 59.95 ms.
  EXPECT_NEAR(
      s64(restoreFrom(rated, run41Wake()).elapsedUs) - s64(restoreFrom(sealedAt(kRun41Seal), run41Wake()).elapsedUs),
      59951, 20);
}

TEST(ClockKeepRestore, LongSleeps) {
  const Snapshot s = sealedAt(kRun41Seal);
  const uint64_t day = usToTicks(uint64_t{86400} * kUsPerSecond, kFast);
  const Restored month = restoreFrom(s, wakeAt(s.anchorTicks + day * 30));
  EXPECT_EQ(month.kind, Restore::DeepSleep);
  EXPECT_EQ(month.elapsedUs / kUsPerSecond / 86400, 29u);                                    // less 0.14 %
  EXPECT_EQ(restoreFrom(s, wakeAt(s.anchorTicks + day * 365 * 6)).kind, Restore::TimeLost);  // a fault
}

TEST(ClockKeepRestore, ASleepOnRcSlowTakesTheBootCalibration) {
  const Snapshot s = sealedAt(1000000000ull, false);
  const uint64_t ticks = usToTicks(8 * kHour, kSlow);
  const Restored r = restoreFrom(s, wakeAt(s.anchorTicks + ticks, 29414, 0));
  EXPECT_EQ(r.kind, Restore::DeepSleep);
  EXPECT_EQ(r.elapsedUs, ticksToUs(ticks, kSlow));  // no rate, no split
  EXPECT_EQ(r.asleepUs, r.elapsedUs);
  // And none of it for the learner, whose rate it did not use.
  Snapshot taken = s;
  EXPECT_EQ(takeUp(taken, wakeAt(s.anchorTicks + ticks, 29414, 0)).kind, Restore::DeepSleep);
  EXPECT_EQ(taken.sleeps, 1u);
  EXPECT_EQ(taken.deepSleptUs, 0u);
}

TEST(ClockKeepTakeUp, MovesTheAnchorAndCountsTheSleep) {
  Snapshot s = sealedAt(kRun41Seal);
  const Restored r = takeUp(s, run41Wake());
  EXPECT_EQ(r.kind, Restore::DeepSleep);
  EXPECT_TRUE(snapshotValid(s));
  EXPECT_EQ(s.flags, 0u);
  EXPECT_EQ(s.anchorTicks, run41Wake().ticksNow);
  EXPECT_EQ(s.anchorWallUs, r.wallUs);
  EXPECT_EQ(s.deepSleptUs, r.asleepUs);
  EXPECT_EQ(s.sleeps, 1u);
  EXPECT_EQ(s.fastCal, 7256666u);

  Snapshot awake = fresh();  // a reset while awake is no sleep
  EXPECT_EQ(takeUp(awake, wakeAt(awake.anchorTicks + 1000, 30000, 0)).kind, Restore::Reset);
  EXPECT_EQ(awake.sleeps, 0u);
  EXPECT_EQ(awake.deepSleptUs, 0u);

  Snapshot lost = sealedAt(kRun41Seal);  // lost time leaves it alone
  const Snapshot before = lost;
  EXPECT_EQ(takeUp(lost, wakeAt(lost.anchorTicks - 1)).kind, Restore::TimeLost);
  EXPECT_EQ(lost.checksum, before.checksum);
  EXPECT_EQ(lost.flags, before.flags);
  EXPECT_EQ(lost.anchorTicks, before.anchorTicks);
}

// Ten refused power presses: ten sleeps of 60 s, each boot awake for 300 ms and sealed again before restore() ran.
TEST(ClockKeepTakeUp, RefusedPressesAddUp) {
  Snapshot s = fresh(0);
  uint64_t ticks = 1000000;
  int64_t truth = 0;
  seal(s, kWall, ticks, true);
  for (uint32_t i = 1; i <= 10; ++i) {
    ticks += usToTicks(60 * kUsPerSecond, kFast) + usToTicks(300000, kSlow);
    truth += 60 * kUsPerSecond + 300000;
    ASSERT_EQ(takeUp(s, wakeAt(ticks, 300000)).kind, Restore::DeepSleep);
    ASSERT_EQ(s.sleeps, i);
    seal(s, s.anchorWallUs, ticks, true);
  }
  EXPECT_NEAR(s.anchorWallUs - kWall, truth, 200);  // the rounding of ten conversions
  EXPECT_NEAR(s64(s.deepSleptUs), 600 * kUsPerSecond, 200);
}

// ---- The learner ----

// The model this replaced blended the error in as if it were the rate, so a perfect clock pulled it to its floor.
TEST(ClockKeepLearner, APerfectClockTeachesNothing) {
  for (const int32_t rate : {0, kDefaultFastRatePpb, 5000000}) {
    const LearnResult r = learnFastRate(rate, 0, 24 * kHour, 22 * kHour);
    EXPECT_EQ(r.verdict, Learned::Updated);
    EXPECT_EQ(r.ratePpb, rate);
  }
}

TEST(ClockKeepLearner, TakesAQuarterOfTheResidual) {
  // 22 h asleep and 7.92 s behind: 100 ppm.
  EXPECT_EQ(learnFastRate(0, -7920000, 24 * kHour, 22 * kHour).ratePpb, 25000);
  EXPECT_EQ(learnFastRate(0, 7920000, 24 * kHour, 22 * kHour).ratePpb, -25000);
  // A second of sync error over the minimum of 6 h is 46 ppm.
  EXPECT_EQ(learnFastRate(0, -1000000, 6 * kHour, 6 * kHour).ratePpb, 11574);
}

TEST(ClockKeepLearner, ConvergesOnAConstantOffset) {
  int32_t rate = kDefaultFastRatePpb;
  constexpr int32_t kTruth = kDefaultFastRatePpb + 300000;
  for (int i = 0; i < 20; ++i) {
    const int64_t behindUs = 22 * kHour / 1000000 * (kTruth - rate) / 1000;
    rate = learnFastRate(rate, -behindUs, 24 * kHour, 22 * kHour).ratePpb;
  }
  EXPECT_GT(rate, kTruth - 1000);
  EXPECT_LE(rate, kTruth);
}

TEST(ClockKeepLearner, Gates) {
  const auto verdict = [](const int64_t errorUs, const int64_t intervalUs, const int64_t sleptUs) {
    const LearnResult r = learnFastRate(123, errorUs, intervalUs, sleptUs);
    if (r.verdict != Learned::Updated) {
      EXPECT_EQ(r.ratePpb, 123);
    }
    return r.verdict;
  };
  EXPECT_EQ(verdict(-1000000, 24 * kHour, 0), Learned::NoInterval);
  EXPECT_EQ(verdict(-1000000, 0, 22 * kHour), Learned::NoInterval);
  EXPECT_EQ(verdict(-1000000, 6 * kHour, 5 * kHour), Learned::SleepTooShort);
  EXPECT_EQ(verdict(-1000000, 24 * kHour, 12 * kHour), Learned::SleepShareTooLow);
  EXPECT_EQ(verdict(-1000000, 8 * kHour, 6 * kHour), Learned::Updated);
  EXPECT_EQ(verdict(-3 * kHour, 24 * kHour, 22 * kHour), Learned::ErrorImplausible);  // time was lost, not a rate
  EXPECT_EQ(verdict(1, int64_t{1} << 56, int64_t{1} << 56), Learned::NoInterval);     // past the arithmetic's range
}

TEST(ClockKeepLearner, Limits) {
  const int64_t onePercent = 22 * kHour / 100;
  EXPECT_EQ(learnFastRate(0, -onePercent, 24 * kHour, 22 * kHour).ratePpb, kMaxResidualPpb / 4);
  EXPECT_EQ(learnFastRate(kMaxRatePpb, -onePercent, 24 * kHour, 22 * kHour).ratePpb, kMaxRatePpb);
  EXPECT_EQ(learnFastRate(-kMaxRatePpb, onePercent, 24 * kHour, 22 * kHour).ratePpb, -kMaxRatePpb);
  EXPECT_FALSE(rateWorthWriting(100000, 109999));
  EXPECT_TRUE(rateWorthWriting(100000, 110000));
  EXPECT_TRUE(rateWorthWriting(100000, 90000));
}
