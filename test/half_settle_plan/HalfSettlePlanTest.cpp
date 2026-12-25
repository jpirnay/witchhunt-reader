#include <gtest/gtest.h>

#include "HalfSettlePlan.h"

using HalfSettlePlan::halfSettlePasses;

TEST(HalfSettlePlan, PlainHalfArmsNothing) { EXPECT_EQ(halfSettlePasses(true, false, false, 0), 0); }

TEST(HalfSettlePlan, HalfAfterBeginKeepsOnePass) { EXPECT_EQ(halfSettlePasses(true, true, false, 0), 1); }

TEST(HalfSettlePlan, FastAfterBeginArmsNothing) { EXPECT_EQ(halfSettlePasses(false, true, false, 0), 0); }

TEST(HalfSettlePlan, RequestedSyncOnAnyMode) {
  EXPECT_EQ(halfSettlePasses(true, false, false, 1), 1);
  EXPECT_EQ(halfSettlePasses(false, false, false, 1), 1);
}

TEST(HalfSettlePlan, LargerRequestWins) { EXPECT_EQ(halfSettlePasses(true, true, false, 2), 2); }

// The Thorough full refresh setting: every HALF keeps the full sync and one pass, as up to 2.55.
TEST(HalfSettlePlan, EveryHalfKeepsOnePassWhenAsked) { EXPECT_EQ(halfSettlePasses(true, false, true, 0), 1); }

// The setting is about HALFs: a FAST still goes out as it was given.
TEST(HalfSettlePlan, EveryHalfLeavesFastAlone) { EXPECT_EQ(halfSettlePasses(false, false, true, 0), 0); }

TEST(HalfSettlePlan, EveryHalfKeepsALargerRequest) { EXPECT_EQ(halfSettlePasses(true, false, true, 2), 2); }
