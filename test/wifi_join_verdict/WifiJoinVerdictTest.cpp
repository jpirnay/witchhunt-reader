// When the network picker ends a join that has no link yet (src/network/WifiJoinVerdict.h): what ends it early, how
// long each kind of network gets, and what the reader is told.
#include <gtest/gtest.h>

#include "network/WifiJoinVerdict.h"

using wifi_join::judge;
using wifi_join::Progress;
using wifi_join::Target;
using wifi_join::Verdict;

namespace {

constexpr Target kTargets[] = {Target::Last, Target::Fallback, Target::Picked};

// A join under way: the status stays WL_DISCONNECTED while the radio sweeps and signs in.
Progress joining(const unsigned long elapsedMs) {
  return {.begun = true, .status = 6, .missing = false, .associated = false, .elapsedMs = elapsedMs};
}

}  // namespace

TEST(WifiJoinVerdict, StatusValuesAreTheCores) { EXPECT_EQ(wifi_join::STATUS_CONNECT_FAILED, 4); }

TEST(WifiJoinVerdict, AnOrdinaryJoinIsWaitedFor) {
  for (const Target target : kTargets) EXPECT_EQ(judge(target, joining(3500)), Verdict::Wait);
}

TEST(WifiJoinVerdict, AFailureTheCoreReportsEndsTheJoin) {
  for (const Target target : kTargets) {
    Progress now = joining(3000);
    now.status = wifi_join::STATUS_CONNECT_FAILED;
    EXPECT_EQ(judge(target, now), Verdict::Failed);
  }
}

TEST(WifiJoinVerdict, AJoinTheRadioDidNotTakeIsNotWaitedFor) {
  for (const Target target : kTargets) {
    Progress now = joining(0);
    now.begun = false;
    EXPECT_EQ(judge(target, now), Verdict::Failed);
  }
}

TEST(WifiJoinVerdict, TheLastNetworkIsGivenUpOnceItIsMissing) {
  Progress now = joining(5800);
  now.missing = true;
  EXPECT_EQ(judge(Target::Last, now), Verdict::NotFound);
}

TEST(WifiJoinVerdict, TheLastNetworkAndAPickedOneGetFifteenSeconds) {
  for (const Target target : {Target::Last, Target::Picked}) {
    EXPECT_EQ(judge(target, joining(15000)), Verdict::Wait);
    EXPECT_EQ(judge(target, joining(15001)), Verdict::TimedOut);
  }
}

// Two sweeps of 1.94 s that missed it, then the 2.57 s a join without a miss took.
TEST(WifiJoinVerdict, AFallbackNetworkMayMissTwoSweeps) {
  EXPECT_EQ(judge(Target::Fallback, joining(2 * 1940 + 2570)), Verdict::Wait);
}

TEST(WifiJoinVerdict, AFallbackNetworkThatDoesNotLetTheReaderInIsLeftAfterSevenSeconds) {
  EXPECT_EQ(judge(Target::Fallback, joining(7000)), Verdict::Wait);
  EXPECT_EQ(judge(Target::Fallback, joining(7001)), Verdict::TimedOut);
}

TEST(WifiJoinVerdict, AFallbackNetworkThatLetTheReaderInGetsTimeForTheAddress) {
  Progress now = joining(15000);
  now.associated = true;
  EXPECT_EQ(judge(Target::Fallback, now), Verdict::Wait);
  now.elapsedMs = 15001;
  EXPECT_EQ(judge(Target::Fallback, now), Verdict::TimedOut);
}

// WL_NO_SSID_AVAIL, which the loop can read on a board with two cores before the core's reconnect hides it.
TEST(WifiJoinVerdict, OneMissedSweepEndsNoJoin) {
  for (const Target target : kTargets) {
    Progress now = joining(1950);
    now.status = 1;
    EXPECT_EQ(judge(target, now), Verdict::Wait);
  }
}

TEST(WifiJoinVerdict, ANetworkFromTheScanKeepsItsTimeThoughItIsMissing) {
  for (const Target target : {Target::Fallback, Target::Picked}) {
    Progress now = joining(5800);
    now.missing = true;
    EXPECT_EQ(judge(target, now), Verdict::Wait);
    now.elapsedMs = 15001;
    EXPECT_EQ(judge(target, now), Verdict::NotFound);
  }
}
