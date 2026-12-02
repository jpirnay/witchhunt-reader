#include <gtest/gtest.h>

#include "HalfSettlePlan.h"

using HalfSettlePlan::halfSettlePasses;

TEST(HalfSettlePlan, PlainHalfArmsNothing) { EXPECT_EQ(halfSettlePasses(true, false, 0), 0); }

TEST(HalfSettlePlan, HalfAfterBeginKeepsOnePass) { EXPECT_EQ(halfSettlePasses(true, true, 0), 1); }

TEST(HalfSettlePlan, FastAfterBeginArmsNothing) { EXPECT_EQ(halfSettlePasses(false, true, 0), 0); }

TEST(HalfSettlePlan, RequestedSyncOnAnyMode) {
  EXPECT_EQ(halfSettlePasses(true, false, 1), 1);
  EXPECT_EQ(halfSettlePasses(false, false, 1), 1);
}

TEST(HalfSettlePlan, LargerRequestWins) { EXPECT_EQ(halfSettlePasses(true, true, 2), 2); }
