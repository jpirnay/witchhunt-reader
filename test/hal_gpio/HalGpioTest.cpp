// HalGPIO::hasPendingInput(): what makes long work on the loop task stop for the user. Before the sampler runs,
// update() samples and hands over in one pass, so an input is put in the queue the way the sampler's own pass leaves
// it: sampled, not yet handed over.
#include <HalGPIO.h>
#include <gtest/gtest.h>

namespace {

constexpr bool TOUCH_ON = true;
constexpr bool TOUCH_OFF = false;

struct HalGpioTest : testing::Test {
  HalGpioTest() { hostNextInput = {}; }
  HalGPIO gpio;
};

TEST_F(HalGpioTest, NothingWaitsAtFirst) {
  EXPECT_FALSE(gpio.hasPendingInput(TOUCH_ON));
  EXPECT_FALSE(gpio.hasPendingInput(TOUCH_OFF));
}

// A tap made while the reader prepared the pictures of the next pages waited up to 8.9 s, and a fourth one was
// dropped from the full queue (Murphy, 2026-12-29). Only keys were asked for.
TEST_F(HalGpioTest, AWaitingTapCounts) {
  gpio.injectTouch(0.9f, 0.5f);
  EXPECT_TRUE(gpio.hasPendingInput(TOUCH_ON));
}

TEST_F(HalGpioTest, AWaitingLongTapCounts) {
  gpio.injectLongTouch(0.9f, 0.5f);
  EXPECT_TRUE(gpio.hasPendingInput(TOUCH_ON));
}

TEST_F(HalGpioTest, AWaitingSwipeCounts) {
  gpio.injectSwipe(0.9f, 0.5f, 0.1f, 0.5f);
  EXPECT_TRUE(gpio.hasPendingInput(TOUCH_ON));
}

// With the touch lock on, or Touch Navigation off, nobody takes the tap: a sleeve on the glass stops no work.
TEST_F(HalGpioTest, ATapDoesNotCountWhileTouchIsOff) {
  gpio.injectTouch(0.9f, 0.5f);
  EXPECT_FALSE(gpio.hasPendingInput(TOUCH_OFF));
}

TEST_F(HalGpioTest, ATapHandedOverWaitsNoMore) {
  gpio.injectTouch(0.9f, 0.5f);
  gpio.injectTouch(0.9f, 0.5f);
  gpio.update();
  EXPECT_TRUE(gpio.hasPendingInput(TOUCH_ON)) << "the second one still waits";
  gpio.update();
  EXPECT_FALSE(gpio.hasPendingInput(TOUCH_ON));
}

// update() does not empty the two-finger queue, and GestureEventManager leaves it alone while no gesture is bound.
// Counted, a pinch would then hold back Home's covers for good.
TEST_F(HalGpioTest, AWaitingPinchDoesNotCount) {
  hostNextInput.pinch = true;
  gpio.update();
  EXPECT_FALSE(gpio.hasPendingInput(TOUCH_ON));
  HalGPIO::TouchGesture gesture;
  EXPECT_TRUE(gpio.popTouchGesture(gesture)) << "there was no pinch in the queue to begin with";
}

TEST_F(HalGpioTest, AWaitingKeyCountsWithTouchOnOrOff) {
  gpio.injectPress(HalGPIO::BTN_DOWN, /*longPress=*/false, /*atMs=*/0);
  EXPECT_TRUE(gpio.hasPendingInput(TOUCH_ON));
  EXPECT_TRUE(gpio.hasPendingInput(TOUCH_OFF));
}

}  // namespace
