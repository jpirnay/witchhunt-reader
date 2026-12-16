#include <gtest/gtest.h>

#include <vector>

#include "BootPhaseOrder.h"

namespace {

std::vector<int> ordered(const std::vector<uint16_t>& stampMs, const uint16_t reached) {
  std::vector<uint8_t> order(stampMs.size(), 0xFF);
  const uint8_t used =
      BootDiag::orderPhases(stampMs.data(), reached, static_cast<uint8_t>(stampMs.size()), order.data());
  return std::vector<int>(order.begin(), order.begin() + used);
}

}  // namespace

TEST(BootPhaseOrder, PhasesInTheEnumsOrderStayThere) {
  EXPECT_EQ(ordered({65, 66, 66, 324, 825}, 0b11111), (std::vector<int>{0, 1, 2, 3, 4}));
}

TEST(BootPhaseOrder, APhaseReachedLateIsListedWhereItWasReached) {
  // The gate (2) decided after the hardware start (3), and the log (4) opened after the card (5).
  EXPECT_EQ(ordered({20, 21, 406, 95, 620, 500}, 0b111111), (std::vector<int>{0, 1, 3, 2, 5, 4}));
}

TEST(BootPhaseOrder, EqualStampsKeepTheEnumsOrder) {
  EXPECT_EQ(ordered({7, 7, 7, 7}, 0b1111), (std::vector<int>{0, 1, 2, 3}));
  EXPECT_EQ(ordered({9, 7, 9, 7}, 0b1111), (std::vector<int>{1, 3, 0, 2}));
}

TEST(BootPhaseOrder, APhaseNotReachedIsLeftOut) {
  EXPECT_EQ(ordered({20, 0, 30, 0, 25}, 0b10101), (std::vector<int>{0, 4, 2}));
  EXPECT_TRUE(ordered({20, 21}, 0).empty());
}

TEST(BootPhaseOrder, NoCostIsNegativeWhateverTheOrder) {
  const std::vector<uint16_t> stamps{300, 10, 200, 65535, 0, 200, 40};
  uint16_t previous = 0;
  for (const int phase : ordered(stamps, 0b1111111)) {
    EXPECT_GE(stamps[phase], previous);
    previous = stamps[phase];
  }
}
