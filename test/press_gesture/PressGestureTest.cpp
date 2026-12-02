// PressGesture (src/util/PressGesture.h): one button's Short, Double and Long from its edges and their times, as
// ButtonEventManager feeds it. Times are the sampler's; nothing here reads a clock.

#include <gtest/gtest.h>

#include "util/PressGesture.h"

namespace {

using Kind = PressGesture::Kind;
using Policy = PressGesture::DoublePolicy;

constexpr unsigned long WINDOW = PressGesture::DOUBLE_WINDOW_MS;
constexpr unsigned long LONG = PressGesture::LONG_PRESS_MS;

// A press at `down` and its release at `up`; the release's event, if any.
PressGesture::Emit tap(PressGesture& g, const unsigned long down, const unsigned long up, const Policy policy) {
  EXPECT_FALSE(g.onEdge(true, down, policy).fired) << "a press decides nothing";
  return g.onEdge(false, up, policy);
}

}  // namespace

TEST(PressGesture, WithoutADoubleActionTheShortComesAtTheRelease) {
  PressGesture g;
  const auto e = tap(g, 1000, 1080, Policy::None);
  ASSERT_TRUE(e.fired);
  EXPECT_EQ(e.kind, Kind::Short);
  EXPECT_EQ(e.pressMs, 1000u);
  EXPECT_FALSE(g.midGesture());
}

TEST(PressGesture, WithADoubleActionTheShortWaitsOutTheWindow) {
  PressGesture g;
  EXPECT_FALSE(tap(g, 1000, 1080, Policy::WaitForDouble).fired);
  EXPECT_TRUE(g.shortPending());
  EXPECT_TRUE(g.midGesture());
  EXPECT_FALSE(g.onTime(1080 + WINDOW - 1, false).fired);
  const auto e = g.onTime(1080 + WINDOW, false);
  ASSERT_TRUE(e.fired);
  EXPECT_EQ(e.kind, Kind::Short);
  EXPECT_EQ(e.pressMs, 1000u);
  EXPECT_FALSE(g.midGesture());
}

TEST(PressGesture, ASecondPressInsideTheWindowMakesADouble) {
  for (const unsigned long gap : {100ul, WINDOW - 1}) {
    PressGesture g;
    EXPECT_FALSE(tap(g, 1000, 1080, Policy::WaitForDouble).fired);
    EXPECT_FALSE(g.onEdge(true, 1080 + gap, Policy::WaitForDouble).fired);
    EXPECT_FALSE(g.shortPending());
    EXPECT_FALSE(g.onTime(1080 + gap + WINDOW, true).fired) << "the window no longer applies";
    const auto e = g.onEdge(false, 1080 + gap + 70, Policy::WaitForDouble);
    ASSERT_TRUE(e.fired) << gap;
    EXPECT_EQ(e.kind, Kind::Double);
    EXPECT_EQ(e.pressMs, 1080 + gap) << "the second press's time";
    EXPECT_FALSE(e.shortWentAhead);
    EXPECT_FALSE(g.midGesture());
  }
}

// The loop task was busy past the window, so the second press reaches the gesture before any onTime() could end it.
TEST(PressGesture, ASecondPressAfterTheWindowIsAShortOfItsOwn) {
  PressGesture g;
  EXPECT_FALSE(tap(g, 1000, 1080, Policy::WaitForDouble).fired);
  const auto first = g.onEdge(true, 1080 + WINDOW + 1, Policy::WaitForDouble);
  ASSERT_TRUE(first.fired);
  EXPECT_EQ(first.kind, Kind::Short);
  EXPECT_EQ(first.pressMs, 1000u);
  EXPECT_FALSE(g.onEdge(false, 1080 + WINDOW + 60, Policy::WaitForDouble).fired) << "the second waits in its turn";
  const auto second = g.onTime(1080 + WINDOW + 60 + WINDOW, false);
  ASSERT_TRUE(second.fired);
  EXPECT_EQ(second.kind, Kind::Short);
  EXPECT_EQ(second.pressMs, 1080 + WINDOW + 1);
}

TEST(PressGesture, ALongFiresWhileTheKeyIsStillHeldAndItsReleaseGivesNothing) {
  PressGesture g;
  EXPECT_FALSE(g.onEdge(true, 1000, Policy::WaitForDouble).fired);
  EXPECT_FALSE(g.onTime(1000 + LONG - 1, true).fired);
  const auto e = g.onTime(1000 + LONG, true);
  ASSERT_TRUE(e.fired);
  EXPECT_EQ(e.kind, Kind::Long);
  EXPECT_EQ(e.pressMs, 1000u);
  EXPECT_FALSE(g.onEdge(false, 1000 + LONG + 200, Policy::WaitForDouble).fired);
  EXPECT_FALSE(g.onTime(1000 + LONG + 200 + WINDOW, false).fired);
}

// Both edges were drained in one update: the hold is read from their times.
TEST(PressGesture, AHoldSeenOnlyAtItsReleaseIsStillALong) {
  PressGesture g;
  const auto e = tap(g, 1000, 1000 + LONG, Policy::WaitForDouble);
  ASSERT_TRUE(e.fired);
  EXPECT_EQ(e.kind, Kind::Long);
}

TEST(PressGesture, ResetForgetsAGestureInFlight) {
  PressGesture g;
  EXPECT_FALSE(tap(g, 1000, 1080, Policy::WaitForDouble).fired);
  g.reset();
  EXPECT_FALSE(g.midGesture());
  EXPECT_FALSE(g.onTime(1080 + WINDOW, false).fired);
}

// ShortAhead: the double carries on from the Short (the ten-page jump on a key that turns one page), so the page turns
// at the release, and a second press inside the window still makes the Double that jumps the rest.
TEST(PressGesture, AShortThatGoesAheadFiresAtTheReleaseAndTheWindowEndsQuietly) {
  PressGesture g;
  const auto e = tap(g, 1000, 1080, Policy::ShortAhead);
  ASSERT_TRUE(e.fired);
  EXPECT_EQ(e.kind, Kind::Short);
  EXPECT_EQ(e.pressMs, 1000u);
  EXPECT_FALSE(g.shortPending()) << "nothing pending: the Short is out";
  EXPECT_TRUE(g.midGesture()) << "a Double may still follow";
  EXPECT_FALSE(g.onTime(1080 + WINDOW - 1, false).fired);
  EXPECT_FALSE(g.onTime(1080 + WINDOW, false).fired) << "no second Short";
  EXPECT_FALSE(g.midGesture());
}

TEST(PressGesture, ADoubleAfterAShortThatWentAheadSaysSo) {
  for (const unsigned long gap : {100ul, WINDOW - 1}) {
    PressGesture g;
    ASSERT_TRUE(tap(g, 1000, 1080, Policy::ShortAhead).fired);
    EXPECT_FALSE(g.onEdge(true, 1080 + gap, Policy::ShortAhead).fired);
    const auto e = g.onEdge(false, 1080 + gap + 70, Policy::ShortAhead);
    ASSERT_TRUE(e.fired) << gap;
    EXPECT_EQ(e.kind, Kind::Double);
    EXPECT_TRUE(e.shortWentAhead);
    EXPECT_EQ(e.pressMs, 1080 + gap);
    EXPECT_FALSE(g.midGesture());
    // The next press is a gesture of its own.
    const auto next = tap(g, 2000, 2080, Policy::ShortAhead);
    ASSERT_TRUE(next.fired);
    EXPECT_EQ(next.kind, Kind::Short);
  }
}

// A second press that reaches the gesture after the window (the loop task was busy) is a press of its own, and the
// first, already out, is not reported again.
TEST(PressGesture, ASecondPressAfterTheWindowDoesNotRepeatAShortThatWentAhead) {
  PressGesture g;
  ASSERT_TRUE(tap(g, 1000, 1080, Policy::ShortAhead).fired);
  EXPECT_FALSE(g.onEdge(true, 1080 + WINDOW + 1, Policy::ShortAhead).fired);
  const auto second = g.onEdge(false, 1080 + WINDOW + 60, Policy::ShortAhead);
  ASSERT_TRUE(second.fired);
  EXPECT_EQ(second.kind, Kind::Short);
  EXPECT_EQ(second.pressMs, 1080 + WINDOW + 1);
}

TEST(PressGesture, ALongIsALongWhateverTheDoublePolicy) {
  PressGesture g;
  EXPECT_FALSE(g.onEdge(true, 1000, Policy::ShortAhead).fired);
  const auto e = g.onTime(1000 + LONG, true);
  ASSERT_TRUE(e.fired);
  EXPECT_EQ(e.kind, Kind::Long);
  EXPECT_FALSE(g.onEdge(false, 1000 + LONG + 100, Policy::ShortAhead).fired) << "no Short after the Long";
}
