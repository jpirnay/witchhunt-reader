// LightSleepGate: what keeps the idle loop from halting the chip.
#include <gtest/gtest.h>

#include "LightSleepGate.h"

namespace {

using LightSleepGate::frontLightAllows;
using LightSleepGate::PanelHold;
using LightSleepGate::panelHold;

TEST(LightSleepGate, AnIdlePanelLetsTheChipSleep) {
  EXPECT_EQ(panelHold(/*lockHeld=*/false, /*refreshPending=*/false), PanelHold::None);
}

TEST(LightSleepGate, ARefreshNothingHasFinishedKeepsTheChipAwake) {
  // The busy indicator or a popup shipped without waiting, Calibre's status screen: no pass holds a Lock for them.
  EXPECT_EQ(panelHold(/*lockHeld=*/false, /*refreshPending=*/true), PanelHold::RefreshPending);
}

TEST(LightSleepGate, ARenderPassKeepsTheChipAwakeAsBefore) {
  EXPECT_EQ(panelHold(/*lockHeld=*/true, /*refreshPending=*/false), PanelHold::RenderLock);
}

TEST(LightSleepGate, APassThatFinishesItsOwnRefreshIsCountedAsALock) {
  // renderContents() triggers, then collects with the Lock still held: counted as before the guard.
  EXPECT_EQ(panelHold(/*lockHeld=*/true, /*refreshPending=*/true), PanelHold::RenderLock);
}

// {pwm, lit, litThroughSleep, hasTouch, touchWakes}
TEST(LightSleepGate, ALightTheChipDoesNotDriveNeverKeepsItAwake) {
  // No light at all (the X4), or an LED driver on the I2C bus (the Picco) whose touch cannot wake the chip.
  EXPECT_TRUE(frontLightAllows({false, false, false, false, false}));
  EXPECT_TRUE(frontLightAllows({false, true, false, true, false}));
}

TEST(LightSleepGate, ALitLightThatWouldFlickerKeepsTheChipAwake) {
  // A build without FREEINK_FRONTLIGHT_LS: touch wakes the chip, but sleep stops the PWM. Dark, it may sleep.
  EXPECT_FALSE(frontLightAllows({true, true, false, true, true}));
  EXPECT_TRUE(frontLightAllows({true, false, false, true, true}));
}

TEST(LightSleepGate, ALightThatShinesOnLetsTheChipSleep) {
  // The X4 Pro and the Murphy, built with FREEINK_FRONTLIGHT_LS. The X4 Pro's touch needs FREEINK_GT911_INT_WAKE too.
  EXPECT_TRUE(frontLightAllows({true, true, true, true, true}));
}

TEST(LightSleepGate, ATouchThatCannotWakeTheChipKeepsItAwakeLitOrDark) {
  // The T5S3, and an X4 Pro whose GT911 stopped answering on the bus.
  EXPECT_FALSE(frontLightAllows({true, false, true, true, false}));
  EXPECT_FALSE(frontLightAllows({true, true, true, true, false}));
}

}  // namespace
