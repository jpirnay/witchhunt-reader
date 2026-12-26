#include <gtest/gtest.h>

#include <array>
#include <cstdint>

#include "util/PressGesture.h"
#include "util/PressSpacing.h"

namespace {

using Kind = PressGesture::Kind;

constexpr uint8_t LEFT = 2;
constexpr uint8_t RIGHT = 3;

// A release build's CMD:BTN: a press that is taken goes to the key's classifier with its release at the same moment
// (HalGPIO::injectPress). Left and Right turn a page and have the ten-page jump as their double action.
struct Keys {
  PressSpacing spacing;
  std::array<PressGesture, PressSpacing::KEYS> gestures;
  int shorts = 0;
  int doubles = 0;

  bool press(const uint8_t key, const uint32_t t) {
    if (!spacing.take(key, t)) return false;
    count(gestures[key].onEdge(true, t, PressGesture::DoublePolicy::None));
    count(gestures[key].onEdge(false, t, PressGesture::DoublePolicy::ShortAhead));
    return true;
  }

  void count(const PressGesture::Emit& emit) {
    if (!emit.fired) return;
    if (emit.kind == Kind::Short) shorts++;
    if (emit.kind == Kind::Double) doubles++;
  }
};

TEST(PressSpacing, TwoPressesOfAKeyAreNeverADoublePress) {
  for (uint32_t gap = 0; gap <= 2 * PressGesture::DOUBLE_WINDOW_MS; ++gap) {
    Keys keys;
    ASSERT_TRUE(keys.press(RIGHT, 5000));
    keys.press(RIGHT, 5000 + gap);
    ASSERT_EQ(keys.doubles, 0) << "gap " << gap;
  }
}

TEST(PressSpacing, APressIsTakenAsSoonAsTheWindowHasClosed) {
  Keys keys;
  ASSERT_TRUE(keys.press(RIGHT, 5000));
  EXPECT_FALSE(keys.press(RIGHT, 5000 + PressGesture::DOUBLE_WINDOW_MS - 1));
  EXPECT_TRUE(keys.press(RIGHT, 5000 + PressGesture::DOUBLE_WINDOW_MS));
  EXPECT_EQ(keys.shorts, 2);
}

// A script that keeps asking gets through: only a press that was taken starts the wait.
TEST(PressSpacing, ARefusedPressDoesNotLengthenTheWait) {
  Keys keys;
  ASSERT_TRUE(keys.press(RIGHT, 5000));
  EXPECT_FALSE(keys.press(RIGHT, 5200));
  EXPECT_TRUE(keys.press(RIGHT, 5300));
}

TEST(PressSpacing, AnotherKeyIsNotRefused) {
  Keys keys;
  ASSERT_TRUE(keys.press(RIGHT, 5000));
  EXPECT_TRUE(keys.press(LEFT, 5001));
  EXPECT_EQ(keys.shorts, 2);
}

// Each key has its own classifier, so a press of another key in between does not close the window.
TEST(PressSpacing, AnotherKeyInBetweenDoesNotLetTheFirstThroughEarly) {
  Keys keys;
  ASSERT_TRUE(keys.press(RIGHT, 5000));
  ASSERT_TRUE(keys.press(LEFT, 5010));
  EXPECT_FALSE(keys.press(RIGHT, 5020));
  EXPECT_EQ(keys.doubles, 0);
}

TEST(PressSpacing, TheFirstPressAfterBootIsTaken) {
  for (const uint32_t t : {0u, 1u, 100u}) {
    Keys keys;
    EXPECT_TRUE(keys.press(RIGHT, t)) << t;
    EXPECT_FALSE(keys.press(RIGHT, t + 10)) << t;
  }
}

TEST(PressSpacing, TheClockMayWrap) {
  Keys keys;
  ASSERT_TRUE(keys.press(RIGHT, 0xFFFFFFF0u));
  EXPECT_FALSE(keys.press(RIGHT, 0x10u));
  EXPECT_TRUE(keys.press(RIGHT, 0xFFFFFFF0u + PressGesture::DOUBLE_WINDOW_MS));
}

}  // namespace
