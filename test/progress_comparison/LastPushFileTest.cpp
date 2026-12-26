// Our last push of a book on the card (src/activities/reader/LastPushFile): what the next sync knows our own record by.
#include <gtest/gtest.h>

#include <filesystem>
#include <string>

#include "LastPushFile.h"

namespace fs = std::filesystem;

namespace {

constexpr const char* kHash = "0123456789abcdef0123456789abcdef";
constexpr const char* kXPath = "/body/DocFragment[30]/body/div[1]/p[5]/text()[1].467";
constexpr ProgressPpb kShare(420000000);

class LastPushFileTest : public ::testing::Test {
 protected:
  void SetUp() override {
    const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
    dir_ = (fs::path(LAST_PUSH_ROOT) / info->name()).generic_string();
    fs::remove_all(dir_);
    fs::create_directories(dir_);
  }
  void TearDown() override { fs::remove_all(dir_); }

  std::string dir_;
};

}  // namespace

TEST_F(LastPushFileTest, TheRecordOfThePushIsKnownAgain) {
  EXPECT_FALSE(LastPushFile::matching(dir_, kHash, kXPath, kShare)) << "nothing pushed yet";
  LastPushFile::save(dir_, LastPush::make(kHash, kXPath, kShare, 29, 3, 848, true));
  const auto own = LastPushFile::matching(dir_, kHash, kXPath, kShare);
  ASSERT_TRUE(own);
  EXPECT_EQ(own->spineIndex, 29);
  EXPECT_EQ(own->page, 3);
  EXPECT_EQ(own->visibleOffset, 848u);
  EXPECT_TRUE(own->hasVisibleOffset);
  EXPECT_FALSE(LastPushFile::matching(dir_, kHash, "/body/DocFragment[31]/body/p[1]/text().0", kShare))
      << "another device's";
  EXPECT_FALSE(LastPushFile::matching(dir_, "fedcba9876543210fedcba9876543210", kXPath, kShare))
      << "another document id";
}

// A silent push knows no content offset, and its record is ours all the same.
TEST_F(LastPushFileTest, APushWithoutAnOffsetIsKnownToo) {
  LastPushFile::save(dir_, LastPush::make(kHash, kXPath, kShare, 29, 3, 0, false));
  const auto own = LastPushFile::matching(dir_, kHash, kXPath, kShare);
  ASSERT_TRUE(own);
  EXPECT_FALSE(own->hasVisibleOffset);
}

// A page of a comic: its record names the chapter alone.
TEST_F(LastPushFileTest, APushFromAChapterWithoutTextIsKnownByItsPercentage) {
  const char* const chapter = "/body/DocFragment[30]/body";
  LastPushFile::save(dir_, LastPush::make(kHash, chapter, kShare, 29, 3, 0, true));
  EXPECT_TRUE(LastPushFile::matching(dir_, kHash, chapter, kShare));
  EXPECT_FALSE(LastPushFile::matching(dir_, kHash, chapter, ProgressPpb(430000000))) << "another reader, further on";
  EXPECT_FALSE(LastPushFile::matching(dir_, kHash, chapter, std::nullopt));
}

TEST_F(LastPushFileTest, OnlyTheLastPushIsOurs) {
  LastPushFile::save(dir_, LastPush::make(kHash, kXPath, kShare, 29, 3, 848, true));
  const char* const later = "/body/DocFragment[31]/body/p[1]/text().0";
  LastPushFile::save(dir_, LastPush::make(kHash, later, kShare, 30, 0, 0, false));
  EXPECT_FALSE(LastPushFile::matching(dir_, kHash, kXPath, kShare));
  EXPECT_TRUE(LastPushFile::matching(dir_, kHash, later, kShare));

  // One that cannot be kept leaves none, rather than the one before it.
  LastPushFile::save(dir_,
                     LastPush::make(kHash, std::string(LastPush::kMaxXPath, 'x').c_str(), kShare, 1, 1, 0, false));
  EXPECT_FALSE(LastPushFile::matching(dir_, kHash, later, kShare));
}

// A book opened without a saved place stands at its start, which must not win over the server's record.
TEST_F(LastPushFileTest, ForgottenItIsNobodysRecord) {
  LastPushFile::save(dir_, LastPush::make(kHash, kXPath, kShare, 29, 3, 848, true));
  LastPushFile::save(dir_, std::nullopt);
  EXPECT_FALSE(LastPushFile::matching(dir_, kHash, kXPath, kShare));
  EXPECT_TRUE(fs::is_empty(dir_));
}
