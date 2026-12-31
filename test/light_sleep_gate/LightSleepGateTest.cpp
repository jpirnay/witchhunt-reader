// LightSleepGate: what keeps the idle loop from halting the chip.
#include <gtest/gtest.h>

#include "LightSleepGate.h"

namespace {

using LightSleepGate::frontLightAllows;
using LightSleepGate::PanelHold;
using LightSleepGate::panelHold;

TEST(LightSleepGate, AnIdlePanelLetsTheChipSleep) {
  EXPECT_EQ(panelHold(/*lockHeld=*/false, /*refreshPending=*/false, /*panelNeedsChip=*/false), PanelHold::None);
}

TEST(LightSleepGate, ARefreshNothingHasFinishedKeepsTheChipAwake) {
  // The busy indicator or a popup shipped without waiting, Calibre's status screen: no pass holds a Lock for them.
  EXPECT_EQ(panelHold(/*lockHeld=*/false, /*refreshPending=*/true, /*panelNeedsChip=*/false),
            PanelHold::RefreshPending);
  // The T5S3 needs the chip for its panel then as well: one reason is counted.
  EXPECT_EQ(panelHold(/*lockHeld=*/false, /*refreshPending=*/true, /*panelNeedsChip=*/true), PanelHold::RefreshPending);
}

TEST(LightSleepGate, ARenderPassKeepsTheChipAwakeAsBefore) {
  EXPECT_EQ(panelHold(/*lockHeld=*/true, /*refreshPending=*/false, /*panelNeedsChip=*/false), PanelHold::RenderLock);
}

TEST(LightSleepGate, APassThatFinishesItsOwnRefreshIsCountedAsALock) {
  // renderContents() triggers, then collects with the Lock still held: counted as before the guard.
  EXPECT_EQ(panelHold(/*lockHeld=*/true, /*refreshPending=*/true, /*panelNeedsChip=*/true), PanelHold::RenderLock);
}

TEST(LightSleepGate, APanelTheChipScansKeepsItAwakeBetweenRefreshes) {
  // The T5S3 after a refresh: its rest at 0 V, or its supply still up. The controllers of the other boards go on alone.
  EXPECT_EQ(panelHold(/*lockHeld=*/false, /*refreshPending=*/false, /*panelNeedsChip=*/true), PanelHold::PanelOn);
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
  // The X4 Pro, the Murphy and the T5S3, built with FREEINK_FRONTLIGHT_LS. A GT911 needs FREEINK_GT911_INT_WAKE too.
  EXPECT_TRUE(frontLightAllows({true, true, true, true, true}));
}

TEST(LightSleepGate, ATouchThatCannotWakeTheChipKeepsItAwakeLitOrDark) {
  // An X4 Pro or a T5S3 whose GT911 stopped answering on the bus.
  EXPECT_FALSE(frontLightAllows({true, false, true, true, false}));
  EXPECT_FALSE(frontLightAllows({true, true, true, true, false}));
}

}  // namespace
