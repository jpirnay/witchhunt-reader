// IdleClock: the CPU clock of a waiting device, and what keeps it up.
#include <gtest/gtest.h>

#include "IdleClock.h"

namespace {

using IdleClock::BUS_CLOCK_FLOOR_MHZ;
using IdleClock::keepsBusClock;
using IdleClock::lowMhz;
using IdleClock::mayLower;
using IdleClock::waitMhz;

constexpr int C3 = lowMhz(/*hasPsram=*/false);
constexpr int S3 = lowMhz(/*hasPsram=*/true);

TEST(IdleClock, APsramBoardNeverLeavesTheBusClock) {
  EXPECT_EQ(S3, 80);
  EXPECT_TRUE(keepsBusClock(S3));
}

TEST(IdleClock, ABoardWithoutPsramWaitsAtTenAsBefore) {
  EXPECT_EQ(C3, 10);
  EXPECT_FALSE(keepsBusClock(C3));
}

// {wifi, bleRadio, refreshPending}
TEST(IdleClock, NothingUnderWayLowersEveryBoard) {
  EXPECT_TRUE(mayLower(C3, false, {false, false, false}));
  EXPECT_TRUE(mayLower(S3, false, {false, false, false}));
  EXPECT_TRUE(mayLower(S3, true, {false, false, false}));
  EXPECT_EQ(waitMhz(false, false, {false, false, false}), C3);
  EXPECT_EQ(waitMhz(true, false, {false, false, false}), S3);
  EXPECT_EQ(waitMhz(true, true, {false, false, false}), S3);
}

TEST(IdleClock, WifiKeepsTheFullClockEverywhere) {
  EXPECT_FALSE(mayLower(C3, false, {true, false, false}));
  EXPECT_FALSE(mayLower(S3, false, {true, false, false}));
  EXPECT_EQ(waitMhz(false, false, {true, false, false}), 0);
  EXPECT_EQ(waitMhz(true, false, {true, false, false}), 0);
  EXPECT_EQ(waitMhz(false, false, {true, true, false}), 0);
}

TEST(IdleClock, ABluetoothRemoteOnlyNeedsTheBusClock) {
  EXPECT_FALSE(mayLower(C3, false, {false, true, false}));
  EXPECT_TRUE(mayLower(S3, false, {false, true, false}));
  // Both C3 and S3 wait at the 80 MHz bus-clock floor when BLE is active.
  EXPECT_EQ(waitMhz(false, false, {false, true, false}), BUS_CLOCK_FLOOR_MHZ);
  EXPECT_EQ(waitMhz(true, false, {false, true, false}), BUS_CLOCK_FLOOR_MHZ);
  EXPECT_TRUE(keepsBusClock(waitMhz(false, false, {false, true, false})));
}

TEST(IdleClock, ARefreshIsAWaitUnlessTheHostRunsIt) {
  EXPECT_TRUE(mayLower(C3, false, {false, false, true}));
  EXPECT_TRUE(mayLower(S3, false, {false, false, true}));
  EXPECT_EQ(waitMhz(false, false, {false, false, true}), C3);
  EXPECT_EQ(waitMhz(false, false, {false, true, true}), BUS_CLOCK_FLOOR_MHZ);
  EXPECT_EQ(waitMhz(true, false, {false, false, true}), S3);
  // The T5S3: its display task computes each line while the waveform runs.
  EXPECT_FALSE(mayLower(S3, true, {false, false, true}));
  EXPECT_EQ(waitMhz(true, true, {false, false, true}), 0);
  EXPECT_EQ(waitMhz(true, true, {false, true, true}), 0);
}

}  // namespace
