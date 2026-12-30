// The "Locked" row of System Information and `chipLock` of GET /api/status (lib/hal/ChipLock.h).

#include <gtest/gtest.h>

#include "ChipLock.h"

TEST(ChipLock, AnOpenChipListsNothing) { EXPECT_EQ(ChipLock{}.list(), ""); }

TEST(ChipLock, OneLockStandsAlone) {
  ChipLock lock;
  lock.secureBoot = true;
  EXPECT_EQ(lock.list(), "Secure Boot");
}

// The X4 seen with its USB off (2026-12-30).
TEST(ChipLock, UsbOffAndNoFlashingOverIt) {
  ChipLock lock;
  lock.usbSerial = true;
  lock.usbFlashing = true;
  EXPECT_EQ(lock.list(), "USB serial, USB flashing");
}

TEST(ChipLock, EveryLockIsNamed) {
  const ChipLock lock{true, true, true, true, true, true, true};
  EXPECT_EQ(lock.list(),
            "USB serial, USB Drive, USB flashing, all flashing, secure download, Secure Boot, flash encryption");
}
