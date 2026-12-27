// An update on trial (src/UpdateTrial.h): it stays only once its first screen is drawn. Every test makes an update as
// the updaters do, then starts and stops the reader through BootModel.h and asks which firmware runs.

#include <gtest/gtest.h>

#include "BootModel.h"
#include "UpdateTrial.h"

namespace {

using boot_model::entry;

constexpr int kOld = 0;
constexpr int kUpdate = 1;

// The slot the reader starts after `stop`, with the start of setup() done.
int startAfter(int (*stop)()) {
  const int slot = stop();
  update_trial::begin();
  return slot;
}

class UpdateTrial : public ::testing::Test {
 protected:
  void SetUp() override {
    boot_model::factoryFresh();
    ASSERT_EQ(startAfter(boot_model::coldStart), kOld);
    ASSERT_FALSE(update_trial::running());
  }

  // The new firmware is in the other slot and the boot record names it, as after an SD card, web or OTA update.
  static void update() { ASSERT_TRUE(ota_boot::switchTo(ota_boot::idleAppPartition())); }
};

TEST_F(UpdateTrial, AnUpdateThatDrawsItsFirstScreenStays) {
  update();
  ASSERT_EQ(startAfter(boot_model::plannedRestart), kUpdate);
  EXPECT_TRUE(update_trial::running());
  update_trial::confirm();
  EXPECT_FALSE(update_trial::running());
  EXPECT_EQ(startAfter(boot_model::crash), kUpdate);
  EXPECT_FALSE(update_trial::running());
  EXPECT_EQ(startAfter(boot_model::coldStart), kUpdate);
}

TEST_F(UpdateTrial, AnUpdateThatCrashesBeforeItsFirstScreenGivesWayToTheOldFirmware) {
  update();
  ASSERT_EQ(startAfter(boot_model::plannedRestart), kUpdate);
  EXPECT_EQ(startAfter(boot_model::crash), kOld);
  EXPECT_FALSE(update_trial::running());
  EXPECT_EQ(startAfter(boot_model::crash), kOld);
}

TEST_F(UpdateTrial, TheFirmwareThatCameBackCanBeUpdatedAgain) {
  update();
  startAfter(boot_model::plannedRestart);
  ASSERT_EQ(startAfter(boot_model::crash), kOld);
  update();
  ASSERT_EQ(startAfter(boot_model::plannedRestart), kUpdate);
  update_trial::confirm();
  EXPECT_EQ(startAfter(boot_model::crash), kUpdate);
}

// Emergency restarts and the sleep the reader enters when a wake turns out to be nothing are its own doing, no sign of
// a bad update. An X3 or X4 cuts its power in that sleep, so the next start is a cold one.
TEST_F(UpdateTrial, ARestartOfItsOwnBeforeTheFirstScreenIsNotAFailure) {
  update();
  ASSERT_EQ(startAfter(boot_model::plannedRestart), kUpdate);
  ASSERT_EQ(startAfter(boot_model::plannedRestart), kUpdate);
  EXPECT_TRUE(update_trial::running());
  update_trial::confirm();
  EXPECT_EQ(startAfter(boot_model::crash), kUpdate);
}

TEST_F(UpdateTrial, ASleepBeforeTheFirstScreenIsNotAFailure) {
  update();
  ASSERT_EQ(startAfter(boot_model::plannedRestart), kUpdate);
  update_trial::beforeSleep();
  ASSERT_EQ(startAfter(boot_model::coldStart), kUpdate);
  update_trial::confirm();
  EXPECT_EQ(startAfter(boot_model::crash), kUpdate);
}

// A wake from deep sleep does not pass the bootloader's choice, so the state is still the one the sleep left.
TEST_F(UpdateTrial, AWakeFromThatSleepIsStillATrial) {
  update();
  ASSERT_EQ(startAfter(boot_model::plannedRestart), kUpdate);
  update_trial::beforeSleep();
  ASSERT_EQ(startAfter(boot_model::wakeFromDeepSleep), kUpdate);
  EXPECT_TRUE(update_trial::running());
  update_trial::confirm();
  EXPECT_EQ(startAfter(boot_model::crash), kUpdate);
}

TEST_F(UpdateTrial, ACrashAfterARestartOfItsOwnStillBringsTheOldFirmwareBack) {
  update();
  ASSERT_EQ(startAfter(boot_model::plannedRestart), kUpdate);
  ASSERT_EQ(startAfter(boot_model::plannedRestart), kUpdate);
  EXPECT_EQ(startAfter(boot_model::crash), kOld);
}

// An update that takes every start for a mistake (a board whose power button it misreads) would sleep or restart for
// ever: its own stops are forgiven a limited number of times.
TEST_F(UpdateTrial, AnUpdateThatOnlyEverRestartsGivesWayToo) {
  update();
  int starts = 0;
  while (startAfter(boot_model::plannedRestart) == kUpdate) ASSERT_LT(++starts, 50);
  EXPECT_EQ(starts, 1 + update_trial::kForgivenStops);
  EXPECT_FALSE(update_trial::running());
}

TEST_F(UpdateTrial, AnUpdateThatOnlyEverSleepsGivesWayToo) {
  update();
  int starts = 0;
  int slot = startAfter(boot_model::plannedRestart);
  while (slot == kUpdate) {
    ASSERT_LT(++starts, 50);
    update_trial::beforeSleep();
    slot = startAfter(boot_model::coldStart);
  }
  EXPECT_EQ(starts, 1 + update_trial::kForgivenStops);
}

TEST_F(UpdateTrial, TheNextUpdateHasItsFullTrial) {
  update();
  startAfter(boot_model::plannedRestart);
  startAfter(boot_model::plannedRestart);
  update_trial::confirm();
  update();  // into slot 0
  int starts = 0;
  while (startAfter(boot_model::plannedRestart) == kOld) ASSERT_LT(++starts, 50);
  EXPECT_EQ(starts, 1 + update_trial::kForgivenStops);
}

// Without a readable card there is no repair from the reader either: the old firmware gets the next start at once.
TEST_F(UpdateTrial, GivingUpBringsTheOldFirmwareBackWithTheNextRestart) {
  update();
  ASSERT_EQ(startAfter(boot_model::plannedRestart), kUpdate);
  EXPECT_TRUE(update_trial::giveUp());
  EXPECT_EQ(startAfter(boot_model::plannedRestart), kOld);
}

TEST_F(UpdateTrial, GivingUpAfterAForgivenSleepBringsTheOldFirmwareBackToo) {
  update();
  ASSERT_EQ(startAfter(boot_model::plannedRestart), kUpdate);
  update_trial::beforeSleep();
  ASSERT_EQ(startAfter(boot_model::wakeFromDeepSleep), kUpdate);
  EXPECT_TRUE(update_trial::giveUp());
  EXPECT_EQ(startAfter(boot_model::plannedRestart), kOld);
}

TEST_F(UpdateTrial, AFirmwareNotOnTrialHasNothingToGiveUp) {
  EXPECT_FALSE(update_trial::giveUp());
  EXPECT_EQ(startAfter(boot_model::plannedRestart), kOld);
}

// Without a place for its handler a restart of its own would count as a failure: confirmed at once, as before.
TEST_F(UpdateTrial, WithoutRoomForTheHandlerTheUpdateIsConfirmedAtOnce) {
  update();
  ASSERT_EQ(boot_model::plannedRestart(), kUpdate);
  boot_model::setNoRoomForHandlers(true);
  update_trial::begin();
  EXPECT_FALSE(update_trial::running());
  EXPECT_EQ(startAfter(boot_model::crash), kUpdate);
}

// Every ordinary start: nothing is written, nothing registered.
TEST_F(UpdateTrial, AnOrdinaryStartWritesNothing) {
  const int writes = fake_flash::chip().writes;
  const int erases = fake_flash::chip().erases;
  startAfter(boot_model::coldStart);
  update_trial::beforeSleep();
  update_trial::confirm();
  EXPECT_FALSE(update_trial::gaveWay());
  EXPECT_EQ(boot_model::shutdownHandlers(), 0);
  EXPECT_EQ(fake_flash::chip().writes, writes);
  EXPECT_EQ(fake_flash::chip().erases, erases);
}

TEST_F(UpdateTrial, AConfirmedUpdateLeavesNoHandlerBehind) {
  update();
  startAfter(boot_model::plannedRestart);
  EXPECT_EQ(boot_model::shutdownHandlers(), 1);
  update_trial::confirm();
  EXPECT_EQ(boot_model::shutdownHandlers(), 0);
}

// On a C3 the app, the UI language and the reader's font share the flash MMU's 128 pages, and a font laid out under the
// firmware before can hold the last one from Home on: ESP-IDF's own confirmation, which maps the record, then fails.
TEST_F(UpdateTrial, AnUpdateIsConfirmedWithoutAFreeMapPage) {
  update();
  ASSERT_EQ(startAfter(boot_model::plannedRestart), kUpdate);
  fake_flash::chip().freeMapPages = 0;
  update_trial::confirm();
  EXPECT_FALSE(update_trial::running());
  EXPECT_EQ(startAfter(boot_model::crash), kUpdate) << "the reset undid an update that ran";
}

// Unconfirmed, each sleep of a reader in use counted as one more start without a first screen.
TEST_F(UpdateTrial, AnUpdateInUseIsNotUndoneByItsSleeps) {
  update();
  fake_flash::chip().freeMapPages = 0;
  int slot = startAfter(boot_model::plannedRestart);
  for (int day = 0; day < 3 * update_trial::kForgivenStops; ++day) {
    ASSERT_EQ(slot, kUpdate) << "after " << day << " sleeps";
    update_trial::confirm();
    update_trial::beforeSleep();
    slot = startAfter(boot_model::coldStart);
  }
}

// Not tried again and again in the same start, where every pass of the loop would erase flash.
TEST_F(UpdateTrial, AConfirmationThatCouldNotBeWrittenIsMadeAtTheNextStart) {
  update();
  startAfter(boot_model::plannedRestart);
  fake_flash::chip().writesFail = true;
  update_trial::confirm();
  EXPECT_FALSE(update_trial::running());
  fake_flash::chip().writesFail = false;
  update_trial::beforeSleep();
  ASSERT_EQ(startAfter(boot_model::coldStart), kUpdate);
  EXPECT_TRUE(update_trial::running());
  update_trial::confirm();
  EXPECT_EQ(startAfter(boot_model::crash), kUpdate);
}

// The bootloader starts the other slot itself then, and the record still names the update.
TEST_F(UpdateTrial, ADamagedUpdateNeverPutsTheOldFirmwareOnTrial) {
  update();
  fake_flash::chip().damaged[kUpdate] = true;
  ASSERT_EQ(startAfter(boot_model::plannedRestart), kOld);
  EXPECT_FALSE(update_trial::running());
  EXPECT_FALSE(update_trial::giveUp());
  EXPECT_TRUE(update_trial::gaveWay());
  update_trial::forgetGivenWay();
  EXPECT_FALSE(update_trial::gaveWay());
  EXPECT_EQ(startAfter(boot_model::coldStart), kOld);
}

// A table with one app slot: every sequence number names it, also the even ones.
TEST_F(UpdateTrial, OnATableWithOneSlotTheTrialIsTheSame) {
  fake_flash::chip().appCount = 1;
  boot_model::setEntry(0, 1, boot_model::kValid);
  boot_model::setEntry(1, 2, boot_model::kNew);
  ASSERT_EQ(startAfter(boot_model::coldStart), 0);
  EXPECT_TRUE(update_trial::running());
  update_trial::confirm();
  EXPECT_EQ(entry(1).ota_state, boot_model::kValid);
  EXPECT_FALSE(update_trial::gaveWay());
}

// What the notice at the next start asks: did an update give way to this firmware?
TEST_F(UpdateTrial, TheOldFirmwareKnowsOnceThatAnUpdateGaveWay) {
  EXPECT_FALSE(update_trial::gaveWay());
  update();
  startAfter(boot_model::plannedRestart);
  EXPECT_FALSE(update_trial::gaveWay());
  startAfter(boot_model::crash);
  EXPECT_TRUE(update_trial::gaveWay());
  update_trial::forgetGivenWay();
  EXPECT_FALSE(update_trial::gaveWay());
  EXPECT_EQ(startAfter(boot_model::coldStart), kOld);
  EXPECT_FALSE(update_trial::gaveWay());
}

TEST_F(UpdateTrial, AnUpdateThatStaysIsNoReasonForANotice) {
  update();
  startAfter(boot_model::plannedRestart);
  update_trial::confirm();
  EXPECT_FALSE(update_trial::gaveWay());
  startAfter(boot_model::coldStart);
  EXPECT_FALSE(update_trial::gaveWay());
}

}  // namespace
