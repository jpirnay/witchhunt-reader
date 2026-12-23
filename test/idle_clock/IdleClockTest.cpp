// IdleClock: the CPU clock of a waiting device, and what keeps it up.
#include <gtest/gtest.h>

#include "IdleClock.h"

namespace {

using IdleClock::keepsBusClock;
using IdleClock::lowMhz;
using IdleClock::mayLower;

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
}

TEST(IdleClock, WifiKeepsTheFullClockEverywhere) {
  EXPECT_FALSE(mayLower(C3, false, {true, false, false}));
  EXPECT_FALSE(mayLower(S3, false, {true, false, false}));
}

TEST(IdleClock, ABluetoothRemoteOnlyNeedsTheBusClock) {
  EXPECT_FALSE(mayLower(C3, false, {false, true, false}));
  EXPECT_TRUE(mayLower(S3, false, {false, true, false}));
}

TEST(IdleClock, ARefreshIsAWaitUnlessTheHostRunsIt) {
  EXPECT_TRUE(mayLower(C3, false, {false, false, true}));
  EXPECT_TRUE(mayLower(S3, false, {false, false, true}));
  // The T5S3: its display task computes each line while the waveform runs.
  EXPECT_FALSE(mayLower(S3, true, {false, false, true}));
}

}  // namespace
