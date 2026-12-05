// WakeGate: the boot wake gate's press classification, sampled at fixed times.
#include <gtest/gtest.h>

#include "WakeGate.h"

namespace {

using G = WakeGate::Gestures;
using V = WakeGate::Verdict;
constexpr G kLongOnly{};  // the default: long hold only
constexpr G kShort{true, false, true};
constexpr G kDouble{false, true, true};

// Samples every POLL_INTERVAL_MS from `from` to `to`, inclusive; true if any sample decided.
bool feed(WakeGate& g, const bool pressed, const unsigned long from, const unsigned long to) {
  bool decided = false;
  for (unsigned long t = from; t <= to; t += WakeGate::POLL_INTERVAL_MS) decided = g.sample(pressed, t) || decided;
  return decided;
}

TEST(WakeGate, ReleasedAtTheFirstSampleIsNotPressed) {
  WakeGate g(kLongOnly, 300);
  EXPECT_TRUE(g.sample(false, 20));
  EXPECT_TRUE(g.decided());
  EXPECT_EQ(g.verdict(), V::NotPressed);
  EXPECT_EQ(g.decidedAtMs(), 20u);
  EXPECT_EQ(g.heldMs(), 0u);
}

TEST(WakeGate, ShortPressAcceptsAnyPressAtOnce) {
  WakeGate g(kShort, 300);
  EXPECT_TRUE(g.sample(true, 20));
  EXPECT_EQ(g.verdict(), V::ShortPress);
}

TEST(WakeGate, LongHoldCountsFromTheAppsStart) {
  WakeGate g(kLongOnly, 300);
  EXPECT_FALSE(feed(g, true, 20, 290));
  EXPECT_TRUE(g.sample(true, 300));
  EXPECT_EQ(g.verdict(), V::LongHold);
  EXPECT_EQ(g.decidedAtMs(), 300u);
  EXPECT_EQ(g.heldMs(), 280u);
}

TEST(WakeGate, TheHoldBeforeTheAppCounts) {
  WakeGate g(kLongOnly, 400, 1000);
  EXPECT_TRUE(g.sample(true, 20));
  EXPECT_EQ(g.verdict(), V::LongHold);
}

TEST(WakeGate, ReleasedBeforeTheHoldIsRefusedAfterTheBounceTolerance) {
  WakeGate g(kLongOnly, 300);
  EXPECT_FALSE(feed(g, true, 20, 150));
  EXPECT_FALSE(feed(g, false, 160, 250));
  EXPECT_TRUE(g.sample(false, 260));
  EXPECT_EQ(g.verdict(), V::ReleasedEarly);
  EXPECT_EQ(g.heldMs(), 130u);
}

TEST(WakeGate, ABounceShorterThanTheToleranceIsTheSamePress) {
  WakeGate g(kLongOnly, 300);
  EXPECT_FALSE(feed(g, true, 20, 100));
  EXPECT_FALSE(feed(g, false, 110, 150));
  EXPECT_FALSE(feed(g, true, 160, 290));
  EXPECT_TRUE(g.sample(true, 300));
  EXPECT_EQ(g.verdict(), V::LongHold);
}

TEST(WakeGate, ASecondPressAfterTheDebounceIsADoubleClick) {
  WakeGate g(kDouble, 300);
  EXPECT_FALSE(feed(g, true, 20, 100));
  EXPECT_FALSE(feed(g, false, 110, 130));
  EXPECT_TRUE(g.sample(true, 140));
  EXPECT_EQ(g.verdict(), V::DoubleClick);
}

TEST(WakeGate, ASecondPressInsideTheDebounceIsABounce) {
  WakeGate g(kDouble, 300);
  EXPECT_FALSE(feed(g, true, 20, 100));
  EXPECT_FALSE(g.sample(false, 110));
  EXPECT_FALSE(g.sample(true, 130));
  EXPECT_FALSE(feed(g, true, 140, 290));
  EXPECT_TRUE(g.sample(true, 300));
  EXPECT_EQ(g.verdict(), V::LongHold);
}

TEST(WakeGate, NoSecondPressInsideTheWindowIsRefused) {
  WakeGate g(kDouble, 300);
  EXPECT_FALSE(feed(g, true, 20, 100));
  EXPECT_FALSE(feed(g, false, 110, 400));
  EXPECT_TRUE(g.sample(false, 410));
  EXPECT_EQ(g.verdict(), V::NoSecondPress);
}

TEST(WakeGate, AnOriginCountsTheHoldFromThere) {
  WakeGate g(kLongOnly, 300, 0, 5000);
  EXPECT_FALSE(g.sample(true, 5000));
  EXPECT_FALSE(feed(g, true, 5010, 5290));
  EXPECT_TRUE(g.sample(true, 5300));
  EXPECT_EQ(g.verdict(), V::LongHold);
  EXPECT_EQ(g.decidedAtMs(), 5300u);

  // Without an origin the same press counts from the app's start, and is long enough at once.
  WakeGate g0(kLongOnly, 300);
  EXPECT_TRUE(g0.sample(true, 5000));
  EXPECT_EQ(g0.verdict(), V::LongHold);
}

TEST(WakeGate, VerdictsKeepTheirStoredValues) {
  // /.crosspoint/bootdiag.bin stores these values: append only.
  EXPECT_EQ(static_cast<int>(V::NotPressed), 0);
  EXPECT_EQ(static_cast<int>(V::ShortPress), 1);
  EXPECT_EQ(static_cast<int>(V::LongHold), 2);
  EXPECT_EQ(static_cast<int>(V::DoubleClick), 3);
  EXPECT_EQ(static_cast<int>(V::ReleasedEarly), 4);
  EXPECT_EQ(static_cast<int>(V::NoSecondPress), 5);
}

}  // namespace
