// The software clock's arithmetic (lib/hal/ClockKeep.h): tick conversions, the snapshot, what a boot makes of it, and
// the NTP learner.
#include <ClockKeep.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <random>

namespace {
using namespace clock_keep;

constexpr uint32_t kSlow = 3566410;  // RC_SLOW in the bench X4: 6.80 us a tick
// The rate most tests run at: one of their own, so a new default does not move them.
constexpr int32_t kBenchRatePpb = -150000;
constexpr int64_t kWall = int64_t{1797359418} * kUsPerSecond + 250000;
constexpr int64_t kHour = int64_t{3600} * kUsPerSecond;
__extension__ typedef unsigned __int128 U128;

Snapshot fresh(const int32_t rate = kBenchRatePpb) {
  return anchored(Snapshot{}, kWall, 5000000000ull, rate, Known::TimeOfDay);
}

Snapshot sealedAt(const uint64_t ticks, const int32_t rate = kBenchRatePpb) {
  Snapshot s = fresh(rate);
  seal(s, kWall, ticks);
  return s;
}

Wake wakeAt(const uint64_t ticksNow, const uint32_t cal = kSlow) { return {ticksNow, cal, true}; }

// `us` in ticks at `cal`, rounded to nearest.
uint64_t usToTicks(const uint64_t us, const uint32_t cal) {
  return static_cast<uint64_t>(((static_cast<U128>(us) << kCalFractBits) + cal / 2) / cal);
}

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
  EXPECT_EQ(s.sleepRatePpb, kBenchRatePpb);

  Snapshot flipped = s;
  flipped.anchorTicks ^= 1;
  EXPECT_FALSE(snapshotValid(flipped));
  for (const uint32_t old : {0xC10C4B1Eu, 0xC10C4B1Du, 0xC10C4B21u}) {
    Snapshot other = s;
    other.magic = old;
    EXPECT_FALSE(snapshotValid(resealedChecksum(other)));
  }
  EXPECT_FALSE(snapshotValid(Snapshot{}));  // erased RAM
  Snapshot ones{};
  ones.magic = ones.flags = ones.stretches = ones.checksum = 0xFFFFFFFFu;
  ones.anchorWallUs = ones.syncWallUs = -1;
  ones.anchorTicks = ones.deepSleptUs = ones.thisSleepUs = ~uint64_t{0};
  EXPECT_FALSE(snapshotValid(ones));
  // A clock never set (1970) and a rate out of range fail even with a good checksum.
  Snapshot unset = s;
  unset.anchorWallUs = 12345678;
  EXPECT_FALSE(snapshotValid(resealedChecksum(unset)));
  Snapshot wild = s;
  wild.sleepRatePpb = kMaxRatePpb + 1;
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
  EXPECT_EQ(again.sleepRatePpb, kBenchRatePpb);
  EXPECT_EQ(again.anchorWallUs, kWall + 1000);

  // From nothing: a new snapshot at the given rate.
  const Snapshot born = anchored(Snapshot{}, kWall, 1, 123, Known::AsBefore);
  EXPECT_TRUE(snapshotValid(born));
  EXPECT_EQ(born.sleepRatePpb, 123);
  EXPECT_TRUE(timeOfDayKnown(born));

  // A clock that was set breaks the learner's interval; a sync starts the next one at the learned rate.
  Snapshot set = anchored(counted, kWall + 5, 6000000001ull, 123, Known::TimeOfDay);
  EXPECT_EQ(set.syncWallUs, 0);
  EXPECT_EQ(set.deepSleptUs, 0u);
  markSynced(set, kWall + 5, -1500000);
  EXPECT_TRUE(snapshotValid(set));
  EXPECT_EQ(set.syncWallUs, kWall + 5);
  EXPECT_EQ(set.sleepRatePpb, -1500000);
}

// A clock seeded from NVS is no time of day until something sets it, through re-anchors, restarts and sleeps. A restart
// goes on from the anchor: it used to step back to the NVS value again each time.
TEST(ClockKeepSnapshot, ALowerBoundStaysOneUntilTheClockIsSet) {
  Snapshot s = anchored(Snapshot{}, kWall, 1000, kBenchRatePpb, Known::LowerBound);
  EXPECT_TRUE(snapshotValid(s));
  EXPECT_FALSE(timeOfDayKnown(s));
  s = anchored(s, kWall + 600 * kUsPerSecond, 90000000, 0, Known::AsBefore);
  EXPECT_FALSE(timeOfDayKnown(s));

  const Wake restart = wakeAt(s.anchorTicks + usToTicks(1400000, kSlow));
  const Restored r = takeUp(s, restart);
  EXPECT_EQ(r.kind, Restore::Reset);
  EXPECT_NEAR(r.wallUs - kWall, 601400000, 4);
  EXPECT_FALSE(timeOfDayKnown(s));

  seal(s, s.anchorWallUs, s.anchorTicks);
  EXPECT_NE(s.flags & kArmed, 0u);
  EXPECT_FALSE(timeOfDayKnown(s));
  EXPECT_EQ(takeUp(s, wakeAt(s.anchorTicks + usToTicks(kHour, kSlow))).kind, Restore::DeepSleep);
  EXPECT_FALSE(timeOfDayKnown(s));

  s = anchored(s, kWall + 9000 * kUsPerSecond, s.anchorTicks + 5, 0, Known::TimeOfDay);  // NTP
  EXPECT_TRUE(timeOfDayKnown(s));
  EXPECT_FALSE(timeOfDayKnown(Snapshot{}));
}

// ---- What a boot makes of it ----

TEST(ClockKeepRestore, AResetWhileAwakeCountsRcSlow) {
  const Snapshot s = fresh();
  const uint64_t ticks = usToTicks(1400000, kSlow);
  const Restored r = restoreFrom(s, wakeAt(s.anchorTicks + ticks));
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

TEST(ClockKeepRestore, ASleepTakesTheCalibrationOfTheBootAfterItAndTheRate) {
  const uint64_t ticks = usToTicks(600 * kUsPerSecond, kSlow);
  const Snapshot s = sealedAt(1000000000ull);
  const Restored r = restoreFrom(s, wakeAt(s.anchorTicks + ticks));
  EXPECT_EQ(r.kind, Restore::DeepSleep);
  EXPECT_NEAR(s64(r.elapsedUs), 600 * kUsPerSecond - 90000, 5);  // -150 ppm
  EXPECT_EQ(r.asleepUs, r.elapsedUs);
  EXPECT_EQ(r.wallUs, kWall + s64(r.elapsedUs));
  // The chip was 3 % faster in the cold, and the calibration after the sleep says so.
  const Restored cold = restoreFrom(s, wakeAt(s.anchorTicks + usToTicks(600 * kUsPerSecond, 3455000), 3455000));
  EXPECT_NEAR(s64(cold.elapsedUs), s64(r.elapsedUs), 10);
  // A sleep that never began (the key was down already).
  EXPECT_EQ(restoreFrom(s, wakeAt(s.anchorTicks)).elapsedUs, 0u);
}

TEST(ClockKeepRestore, LongSleeps) {
  const Snapshot s = sealedAt(2239183061ull);
  const uint64_t day = usToTicks(uint64_t{86400} * kUsPerSecond, kSlow);
  const Restored month = restoreFrom(s, wakeAt(s.anchorTicks + day * 30));
  EXPECT_EQ(month.kind, Restore::DeepSleep);
  EXPECT_NEAR(s64(month.elapsedUs) / kUsPerSecond, 30 * 86400 - 389, 1);                     // -150 ppm of a month
  EXPECT_EQ(restoreFrom(s, wakeAt(s.anchorTicks + day * 365 * 6)).kind, Restore::TimeLost);  // a fault
}

TEST(ClockKeepTakeUp, MovesTheAnchorAndCountsTheSleep) {
  Snapshot s = sealedAt(2239183061ull);
  const Wake wake = wakeAt(2239183061ull + usToTicks(600 * kUsPerSecond, kSlow));
  const Restored r = takeUp(s, wake);
  EXPECT_EQ(r.kind, Restore::DeepSleep);
  EXPECT_TRUE(snapshotValid(s));
  EXPECT_EQ(s.flags, 0u);
  EXPECT_EQ(s.anchorTicks, wake.ticksNow);
  EXPECT_EQ(s.anchorWallUs, r.wallUs);
  EXPECT_EQ(s.deepSleptUs, r.asleepUs);
  EXPECT_EQ(s.thisSleepUs, r.asleepUs);
  EXPECT_EQ(s.stretches, 1u);

  Snapshot awake = fresh();  // a reset while awake is no sleep
  EXPECT_EQ(takeUp(awake, wakeAt(awake.anchorTicks + 1000)).kind, Restore::Reset);
  EXPECT_EQ(awake.stretches, 0u);
  EXPECT_EQ(awake.deepSleptUs, 0u);
  EXPECT_EQ(awake.thisSleepUs, 0u);

  Snapshot lost = sealedAt(2239183061ull);  // lost time leaves it alone
  const Snapshot before = lost;
  EXPECT_EQ(takeUp(lost, wakeAt(lost.anchorTicks - 1)).kind, Restore::TimeLost);
  EXPECT_EQ(lost.checksum, before.checksum);
  EXPECT_EQ(lost.flags, before.flags);
  EXPECT_EQ(lost.anchorTicks, before.anchorTicks);
}

// A night of stretches, each boot sealing again before restore() runs: they add up, and the sleep they made is told
// as one.
TEST(ClockKeepTakeUp, StretchesAddUpToOneSleep) {
  Snapshot s = fresh(0);
  uint64_t ticks = 1000000;
  seal(s, kWall, ticks);
  for (uint32_t i = 1; i <= 48; ++i) {
    ticks += usToTicks(uint64_t{kSleepStretchS} * kUsPerSecond, kSlow);
    ASSERT_EQ(takeUp(s, wakeAt(ticks)).kind, Restore::DeepSleep);
    ASSERT_EQ(s.stretches, i);
    if (i < 48) seal(s, s.anchorWallUs, ticks);
  }
  constexpr int64_t kNight = int64_t{48} * kSleepStretchS * kUsPerSecond;
  EXPECT_NEAR(s.anchorWallUs - kWall, kNight, 200);  // the rounding of 48 conversions
  EXPECT_NEAR(s64(s.deepSleptUs), kNight, 200);
  EXPECT_NEAR(s64(takeThisSleepUs(s)), kNight, 200);
  EXPECT_TRUE(snapshotValid(s));
  EXPECT_EQ(s.thisSleepUs, 0u);
  EXPECT_NEAR(s64(s.deepSleptUs), kNight, 200);  // the learner's goes on to the next sync
}

// What the stretches are for: RC_SLOW gets about 1,600 ppm faster for every degree the chip cools. A room that cools by
// 4 degrees over 8 hours, converted once at the end and converted stretch by stretch.
TEST(ClockKeepTakeUp, StretchesFollowACoolingRoom) {
  constexpr int kMinutes = 8 * 60;
  const auto periodAt = [](const int minute) {
    return kSlow - static_cast<uint32_t>(static_cast<uint64_t>(kSlow) * 6400 * static_cast<uint64_t>(minute) /
                                         static_cast<uint64_t>(kMinutes) / 1000000);
  };
  Snapshot once = fresh(0);
  Snapshot cut = once;
  uint64_t ticks = 1000000;
  seal(once, kWall, ticks);
  seal(cut, kWall, ticks);
  for (int minute = 1; minute <= kMinutes; ++minute) {
    ticks += usToTicks(60 * kUsPerSecond, periodAt(minute));
    if (minute * 60 % static_cast<int>(kSleepStretchS) != 0) continue;
    ASSERT_EQ(takeUp(cut, wakeAt(ticks, periodAt(minute))).kind, Restore::DeepSleep);
    seal(cut, cut.anchorWallUs, ticks);
  }
  constexpr int64_t kTruth = int64_t{kMinutes} * 60 * kUsPerSecond;
  const int64_t onceError = restoreFrom(once, wakeAt(ticks, periodAt(kMinutes))).wallUs - kWall - kTruth;
  const int64_t cutError = cut.anchorWallUs - kWall - kTruth;
  EXPECT_LT(onceError, -90 * kUsPerSecond);
  EXPECT_GT(cutError, -2 * kUsPerSecond);
  EXPECT_LT(cutError, 0);
}

// ---- The learner ----

// The model this replaced blended the error in as if it were the rate, so a perfect clock pulled it to its floor.
TEST(ClockKeepLearner, APerfectClockTeachesNothing) {
  for (const int32_t rate : {0, kDefaultSleepRatePpb, 5000000}) {
    const LearnResult r = learnSleepRate(rate, 0, 24 * kHour, 22 * kHour);
    EXPECT_EQ(r.verdict, Learned::Updated);
    EXPECT_EQ(r.ratePpb, rate);
  }
}

TEST(ClockKeepLearner, TakesAQuarterOfTheResidual) {
  // 22 h asleep and 7.92 s behind: 100 ppm.
  EXPECT_EQ(learnSleepRate(0, -7920000, 24 * kHour, 22 * kHour).ratePpb, 25000);
  EXPECT_EQ(learnSleepRate(0, 7920000, 24 * kHour, 22 * kHour).ratePpb, -25000);
  // A second of sync error over the minimum of 6 h is 46 ppm.
  EXPECT_EQ(learnSleepRate(0, -1000000, 6 * kHour, 6 * kHour).ratePpb, 11574);
}

TEST(ClockKeepLearner, ConvergesOnAConstantOffset) {
  int32_t rate = kDefaultSleepRatePpb;
  constexpr int32_t kTruth = kDefaultSleepRatePpb + 300000;
  for (int i = 0; i < 20; ++i) {
    const int64_t behindUs = 22 * kHour / 1000000 * (kTruth - rate) / 1000;
    rate = learnSleepRate(rate, -behindUs, 24 * kHour, 22 * kHour).ratePpb;
  }
  EXPECT_GT(rate, kTruth - 1000);
  EXPECT_LE(rate, kTruth);
}

TEST(ClockKeepLearner, Gates) {
  const auto verdict = [](const int64_t errorUs, const int64_t intervalUs, const int64_t sleptUs) {
    const LearnResult r = learnSleepRate(123, errorUs, intervalUs, sleptUs);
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
  EXPECT_EQ(learnSleepRate(0, -onePercent, 24 * kHour, 22 * kHour).ratePpb, kMaxResidualPpb / 4);
  EXPECT_EQ(learnSleepRate(kMaxRatePpb, -onePercent, 24 * kHour, 22 * kHour).ratePpb, kMaxRatePpb);
  EXPECT_EQ(learnSleepRate(-kMaxRatePpb, onePercent, 24 * kHour, 22 * kHour).ratePpb, -kMaxRatePpb);
  EXPECT_FALSE(rateWorthWriting(100000, 109999));
  EXPECT_TRUE(rateWorthWriting(100000, 110000));
  EXPECT_TRUE(rateWorthWriting(100000, 90000));
}
