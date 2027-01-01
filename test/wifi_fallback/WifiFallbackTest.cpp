// The saved networks tried when the last one could not be joined (src/network/WifiFallback.h): saved, heard, one
// entry per name, strongest first, and the one just tried last or not at all.
#include <gtest/gtest.h>

#include "network/WifiFallback.h"

using Again = WifiFallback::Again;
using Names = std::vector<std::string>;

TEST(WifiFallback, NothingHeardNothingToTry) {
  EXPECT_TRUE(WifiFallback("home", Again::AfterOthers).candidates().empty());
}

TEST(WifiFallback, TheNetworkJustTriedComesAfterTheOthersHoweverStrong) {
  WifiFallback fallback("home", Again::AfterOthers);
  fallback.hear("home", -40, true);
  fallback.hear("cabin", -80, true);
  fallback.hear("office", -70, true);
  EXPECT_EQ(fallback.candidates(), Names({"office", "cabin", "home"}));
}

TEST(WifiFallback, TheNetworkJustTriedIsTriedAgainWhenItIsTheOnlyOneHeard) {
  WifiFallback fallback("home", Again::AfterOthers);
  fallback.hear("home", -72, true);
  EXPECT_EQ(fallback.candidates(), Names({"home"}));
}

TEST(WifiFallback, LeavesOutANetworkThatGetsNoOtherTry) {
  WifiFallback fallback("home", Again::No);
  fallback.hear("home", -40, true);
  fallback.hear("office", -70, true);
  EXPECT_EQ(fallback.candidates(), Names({"office"}));
}

TEST(WifiFallback, LeavesOutNetworksWithoutACredential) {
  WifiFallback fallback("home", Again::AfterOthers);
  fallback.hear("cafe", -30, false);
  fallback.hear("office", -70, true);
  EXPECT_EQ(fallback.candidates(), Names({"office"}));
}

TEST(WifiFallback, StrongestFirst) {
  WifiFallback fallback("home", Again::AfterOthers);
  fallback.hear("weak", -85, true);
  fallback.hear("strong", -45, true);
  fallback.hear("middle", -60, true);
  EXPECT_EQ(fallback.candidates(), Names({"strong", "middle", "weak"}));
}

TEST(WifiFallback, AMeshCountsOnceAtItsStrongest) {
  WifiFallback fallback("home", Again::AfterOthers);
  fallback.hear("mesh", -80, true);
  fallback.hear("single", -60, true);
  fallback.hear("mesh", -50, true);
  fallback.hear("mesh", -75, true);
  EXPECT_EQ(fallback.candidates(), Names({"mesh", "single"}));
}

TEST(WifiFallback, SkipsHiddenNetworks) {
  WifiFallback fallback("home", Again::AfterOthers);
  fallback.hear("", -30, true);
  EXPECT_TRUE(fallback.candidates().empty());
}

TEST(WifiFallback, NothingTriedLeavesNothingOut) {
  WifiFallback fallback("", Again::AfterOthers);
  fallback.hear("home", -60, true);
  fallback.hear("office", -50, true);
  EXPECT_EQ(fallback.candidates(), Names({"office", "home"}));
}
