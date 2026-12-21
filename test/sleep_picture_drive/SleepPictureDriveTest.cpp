// What a 16-level sleep picture owes the panel, kept on the card across deep sleep and handed back once before the next
// one (src/activities/boot_sleep/SleepPictureDrive.h).

#include <gtest/gtest.h>

#include <string>

#include "HalDisplay.h"
#include "HalStorage.h"
#include "SleepPictureDrive.h"

HalDisplay display;

namespace {

constexpr char FILE_PATH[] = "/.crosspoint/sleep_drive.bin";

class SleepPictureDriveTest : public ::testing::Test {
 protected:
  void SetUp() override {
    Storage.reset();
    display = HalDisplay{};
    display.stateSize = FIRST.size();
  }
  // A wake: the driver has lost what it knew.
  void wake() {
    display = HalDisplay{};
    display.stateSize = FIRST.size();
  }
  static inline const std::string FIRST = std::string("G16S first ") + std::string(300, 'a');
  static inline const std::string SECOND = std::string("G16S secnd ") + std::string(300, 'b');
};

TEST_F(SleepPictureDriveTest, EachPictureIsGivenBackOnceBeforeTheNext) {
  display.owed = FIRST;
  SleepPictureDrive::keepOverSleep();
  EXPECT_EQ(Storage.content(FILE_PATH), FIRST);

  wake();
  SleepPictureDrive::giveBackWithNextFrame();
  EXPECT_EQ(display.imported, FIRST);
  EXPECT_FALSE(Storage.exists(FILE_PATH));  // before the panel is driven, so a cut never returns it twice

  display.owed = SECOND;
  SleepPictureDrive::keepOverSleep();
  EXPECT_EQ(Storage.content(FILE_PATH), SECOND);
  wake();
  SleepPictureDrive::giveBackWithNextFrame();
  EXPECT_EQ(display.imported, SECOND);
}

TEST_F(SleepPictureDriveTest, ASleepWithoutA16LevelPictureLeavesTheLastOneOwed) {
  display.owed = FIRST;
  SleepPictureDrive::keepOverSleep();
  wake();
  SleepPictureDrive::keepOverSleep();  // Quick Resume, a 4-level picture: nothing on the panel owes
  EXPECT_EQ(Storage.content(FILE_PATH), FIRST);
}

TEST_F(SleepPictureDriveTest, NothingKeptHandsNothingBack) {
  SleepPictureDrive::giveBackWithNextFrame();
  EXPECT_EQ(display.imports, 0);
}

TEST_F(SleepPictureDriveTest, AFileOfAnotherSizeIsDroppedUnread) {
  for (const std::string& content : {FIRST.substr(1), FIRST + "x", std::string()}) {
    Storage.put(FILE_PATH, content);
    SleepPictureDrive::giveBackWithNextFrame();
    EXPECT_EQ(display.imports, 0);
    EXPECT_FALSE(Storage.exists(FILE_PATH));
  }
}

TEST_F(SleepPictureDriveTest, AStateTheDriverRefusesIsDropped) {
  Storage.put(FILE_PATH, FIRST);
  display.refuses = true;
  SleepPictureDrive::giveBackWithNextFrame();
  EXPECT_EQ(display.imports, 1);
  EXPECT_FALSE(Storage.exists(FILE_PATH));
}

TEST_F(SleepPictureDriveTest, AShortWriteLeavesNoFile) {
  display.owed = FIRST;
  Storage.writeBudget = 100;
  SleepPictureDrive::keepOverSleep();
  EXPECT_FALSE(Storage.exists(FILE_PATH));
}

TEST_F(SleepPictureDriveTest, APanelThatOwesNothingThisWayTouchesNoFile) {
  display.stateSize = 0;
  Storage.put(FILE_PATH, FIRST);  // the card came from another reader
  SleepPictureDrive::giveBackWithNextFrame();
  SleepPictureDrive::keepOverSleep();
  EXPECT_EQ(display.imports, 0);
  EXPECT_EQ(Storage.content(FILE_PATH), FIRST);
}

}  // namespace
