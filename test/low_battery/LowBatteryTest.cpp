#include <gtest/gtest.h>

#include <vector>

#include "LowBattery.h"

namespace {

using Step = LowBattery::Step;

LowBattery::Reading at(const uint16_t percent, const uint16_t millivolts = 0) {
  LowBattery::Reading reading;
  reading.percentKnown = true;
  reading.percent = percent;
  reading.millivolts = millivolts;
  return reading;
}

// The steps `count` readings of the same battery ask for, the empty answers left out.
std::vector<Step> stepsOf(LowBattery& watch, const LowBattery::Reading& reading, const int count) {
  std::vector<Step> steps;
  for (int i = 0; i < count; i++) {
    const Step step = watch.step(reading);
    if (step != Step::None) steps.push_back(step);
  }
  return steps;
}

TEST(LowBattery, SaysNothingAboveTheFirstLevel) {
  LowBattery watch;
  for (uint16_t percent = 100; percent > LowBattery::kLowPercent; percent--) {
    EXPECT_TRUE(stepsOf(watch, at(percent, 3800), 3).empty()) << percent;
  }
}

TEST(LowBattery, WarnsOnceAtEachLevelOnTheWayDownAndThenSleeps) {
  LowBattery watch;
  std::vector<Step> steps;
  for (int percent = 20; percent >= 0; percent--) {
    // 3610 mV at 15 %, 3370 mV at 0.
    const auto millivolts = static_cast<uint16_t>(3370 + percent * 16);
    for (const Step step : stepsOf(watch, at(static_cast<uint16_t>(percent), millivolts), 3)) steps.push_back(step);
  }
  ASSERT_GE(steps.size(), 3u);
  EXPECT_EQ(Step::WarnLow, steps[0]);
  EXPECT_EQ(Step::WarnCritical, steps[1]);
  for (size_t i = 2; i < steps.size(); i++) EXPECT_EQ(Step::Sleep, steps[i]) << i;
}

TEST(LowBattery, OneReadingIsNotBelieved) {
  LowBattery watch;
  EXPECT_EQ(Step::None, watch.step(at(4, 3600)));
  EXPECT_EQ(Step::None, watch.step(at(60, 3850)));
  EXPECT_EQ(Step::None, watch.step(at(4, 3600)));
  EXPECT_EQ(Step::WarnCritical, watch.step(at(4, 3600)));
}

TEST(LowBattery, AVoltageDipDoesNotPutItToSleep) {
  LowBattery watch;
  for (int i = 0; i < LowBattery::kReadingsToSleep - 1; i++) EXPECT_NE(Step::Sleep, watch.step(at(40, 3380)));
  EXPECT_EQ(Step::None, watch.step(at(40, 3750)));
  EXPECT_NE(Step::Sleep, watch.step(at(40, 3380)));
}

TEST(LowBattery, AnEmptyOneIsWarnedOfFirst) {
  LowBattery watch;
  EXPECT_EQ(Step::None, watch.step(at(0, 3390)));
  EXPECT_EQ(Step::WarnCritical, watch.step(at(0, 3390)));
  EXPECT_EQ(Step::None, watch.step(at(0, 3390)));
  EXPECT_EQ(Step::Sleep, watch.step(at(0, 3390)));
  // Asked for again while something holds the sleep off.
  EXPECT_EQ(Step::Sleep, watch.step(at(0, 3390)));
}

TEST(LowBattery, AZeroPercentTheVoltageContradictsNeverSleeps) {
  // A gauge that lost its learned capacity on a full cell, and a board that has no voltage to check the word with.
  for (const uint16_t millivolts : {uint16_t{4100}, uint16_t{3501}, uint16_t{0}}) {
    LowBattery watch;
    EXPECT_EQ(std::vector<Step>{Step::WarnCritical}, stepsOf(watch, at(0, millivolts), 50)) << millivolts;
  }
}

TEST(LowBattery, WarnsAgainOnlyAfterAClearRecovery) {
  LowBattery watch;
  EXPECT_EQ(std::vector<Step>{Step::WarnLow}, stepsOf(watch, at(15, 3700), 5));
  // It flickers around the level.
  for (int i = 0; i < 5; i++) {
    EXPECT_TRUE(stepsOf(watch, at(17, 3710), 3).empty());
    EXPECT_TRUE(stepsOf(watch, at(15, 3700), 3).empty());
  }
  EXPECT_TRUE(stepsOf(watch, at(19, 3720), 3).empty());
  EXPECT_EQ(std::vector<Step>{Step::WarnLow}, stepsOf(watch, at(15, 3700), 5));
}

TEST(LowBattery, TheFirstWarningIsNotGivenAfterTheSecond) {
  LowBattery watch;
  EXPECT_EQ(std::vector<Step>{Step::WarnCritical}, stepsOf(watch, at(5, 3600), 5));
  EXPECT_TRUE(stepsOf(watch, at(7, 3610), 5).empty());
  EXPECT_TRUE(stepsOf(watch, at(12, 3650), 5).empty());
  // The second again, once its level was clearly left.
  EXPECT_EQ(std::vector<Step>{Step::WarnCritical}, stepsOf(watch, at(5, 3600), 5));
}

TEST(LowBattery, PowerComingInStartsItAfresh) {
  LowBattery watch;
  EXPECT_EQ(std::vector<Step>{Step::WarnCritical}, stepsOf(watch, at(3, 3550), 3));
  LowBattery::Reading charging = at(3, 3300);
  charging.charging = true;
  EXPECT_TRUE(stepsOf(watch, charging, 20).empty());
  EXPECT_EQ(std::vector<Step>{Step::WarnCritical}, stepsOf(watch, at(3, 3550), 3));
}

TEST(LowBattery, AGaugeThatDoesNotAnswerIsNotEmpty) {
  LowBattery watch;
  EXPECT_TRUE(stepsOf(watch, LowBattery::Reading{}, 50).empty());
  // Nor does it end what the readings before it counted.
  EXPECT_EQ(Step::None, watch.step(at(10, 3650)));
  EXPECT_EQ(Step::None, watch.step(LowBattery::Reading{}));
  EXPECT_EQ(Step::WarnLow, watch.step(at(10, 3650)));
}

}  // namespace
