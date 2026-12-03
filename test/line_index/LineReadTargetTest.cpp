#include <gtest/gtest.h>

#include <vector>

#include "LineReadTarget.h"

TEST(LineReadTargetTest, TheSevenByteRecordGivesItsOffset) {
  const uint8_t rec[7] = {5, 0, 0x10, 0x27, 0, 0, 42};  // page 5, offset 10000, 42 %
  const auto t = LineReadTarget::fromProgress(rec, 7, 20000);
  EXPECT_EQ(t.kind, LineReadTarget::Kind::Offset);
  EXPECT_EQ(t.value, 10000u);
}

TEST(LineReadTargetTest, ABookmarkJumpGivesItsPage) {
  const uint8_t rec[6] = {7, 0, 0, 0, 0, 0};
  const auto t = LineReadTarget::fromProgress(rec, 6, 20000);
  EXPECT_EQ(t.kind, LineReadTarget::Kind::Page);
  EXPECT_EQ(t.value, 7u);
}

TEST(LineReadTargetTest, AnOlderFourByteRecordGivesItsPage) {
  const uint8_t rec[4] = {3, 1, 0, 0};
  const auto t = LineReadTarget::fromProgress(rec, 4, 20000);
  EXPECT_EQ(t.kind, LineReadTarget::Kind::Page);
  EXPECT_EQ(t.value, 259u);
}

TEST(LineReadTargetTest, AnOffsetPastTheEndGivesThePage) {
  const uint8_t rec[7] = {5, 0, 0x30, 0x75, 0, 0, 42};  // offset 30000 in a 20000-byte file
  const auto t = LineReadTarget::fromProgress(rec, 7, 20000);
  EXPECT_EQ(t.kind, LineReadTarget::Kind::Page);
  EXPECT_EQ(t.value, 5u);
}

TEST(LineReadTargetTest, NoRecordStartsAtTheTop) {
  const uint8_t rec[1] = {9};
  for (size_t n : {size_t{0}, size_t{1}}) {
    const auto t = LineReadTarget::fromProgress(rec, n, 20000);
    EXPECT_EQ(t.kind, LineReadTarget::Kind::Offset);
    EXPECT_EQ(t.value, 0u);
  }
}

namespace {
const std::vector<size_t> kOffsets = {0, 100, 250, 400};
}

TEST(LineReadTargetTest, AnOffsetResolvesToThePageHoldingIt) {
  const size_t size = 5000;
  EXPECT_EQ(resolveReadTarget(LineReadTarget::atOffset(0), kOffsets, size, true), 0);
  EXPECT_EQ(resolveReadTarget(LineReadTarget::atOffset(99), kOffsets, size, true), 0);
  EXPECT_EQ(resolveReadTarget(LineReadTarget::atOffset(100), kOffsets, size, true), 1);
  EXPECT_EQ(resolveReadTarget(LineReadTarget::atOffset(399), kOffsets, size, true), 2);
  EXPECT_EQ(resolveReadTarget(LineReadTarget::atOffset(400), kOffsets, size, true), 3);
  EXPECT_EQ(resolveReadTarget(LineReadTarget::atOffset(5000), kOffsets, size, true), 3);
}

TEST(LineReadTargetTest, AnOffsetWaitsUntilTheBuildPassesIt) {
  EXPECT_EQ(resolveReadTarget(LineReadTarget::atOffset(399), kOffsets, 400, false), 2);
  EXPECT_EQ(resolveReadTarget(LineReadTarget::atOffset(400), kOffsets, 400, false), -1);
  EXPECT_EQ(resolveReadTarget(LineReadTarget::atOffset(10000), kOffsets, 400, false), -1);
}

TEST(LineReadTargetTest, APageWaitsUntilLaidOut) {
  EXPECT_EQ(resolveReadTarget(LineReadTarget::atPage(3), kOffsets, 400, false), 3);
  EXPECT_EQ(resolveReadTarget(LineReadTarget::atPage(4), kOffsets, 400, false), -1);
  EXPECT_EQ(resolveReadTarget(LineReadTarget::atPage(9), kOffsets, 5000, true), 3);
}

TEST(LineReadTargetTest, AnEmptyIndexResolvesToZero) {
  const std::vector<size_t> none;
  EXPECT_EQ(resolveReadTarget(LineReadTarget::atOffset(10), none, 0, true), 0);
  EXPECT_EQ(resolveReadTarget(LineReadTarget::atPage(10), none, 0, true), 0);
}
