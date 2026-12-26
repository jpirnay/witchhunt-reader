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

// A book with a record under each of its two document ids: ours, further on, and another reader's from after that push.
// The reader has gone back since. Ours was taken for the live one, and moved nobody.
TEST_F(LastPushFileTest, AnotherReadersLaterRecordCountsBesideOurOwn) {
  using Choice = RemoteRecordChoice;
  using Record = LastPushFile::ServerRecord;
  const std::string ourId = kHash;
  const std::string otherId = "fedcba9876543210fedcba9876543210";
  const std::string ourPlace = kXPath;
  const std::string otherPlace = "/body/DocFragment[20]/body/p[1]/text().0";
  LastPushFile::save(dir_, LastPush::make(kHash, kXPath, kShare, 29, 3, 848, true));
  const auto ours = [&](const int64_t at) { return Record{ourId, ourPlace, kShare, at}; };
  const auto theirs = [&](const int64_t at) { return Record{otherId, otherPlace, ProgressPpb(300000000), at}; };

  EXPECT_EQ(LastPushFile::liveRecord(dir_, Choice::Primary, ours(1000), theirs(1001)), Choice::Alternate);
  EXPECT_EQ(LastPushFile::liveRecord(dir_, Choice::Alternate, theirs(1001), ours(1000)), Choice::Primary);
  // There before our push, or nobody knows when: the further one, as before.
  EXPECT_EQ(LastPushFile::liveRecord(dir_, Choice::Primary, ours(1000), theirs(1000)), Choice::Primary);
  EXPECT_EQ(LastPushFile::liveRecord(dir_, Choice::Primary, ours(1000), theirs(0)), Choice::Primary);
  EXPECT_EQ(LastPushFile::liveRecord(dir_, Choice::Primary, ours(0), theirs(1001)), Choice::Primary);
  // The other reader's is the further one: it is taken however old it is.
  EXPECT_EQ(LastPushFile::liveRecord(dir_, Choice::Alternate, ours(1000), theirs(900)), Choice::Alternate);
  // Neither is our last push.
  LastPushFile::save(dir_, std::nullopt);
  EXPECT_EQ(LastPushFile::liveRecord(dir_, Choice::Primary, ours(1000), theirs(1001)), Choice::Primary);
}

// A book opened without a saved place stands at its start, which must not win over the server's record.
TEST_F(LastPushFileTest, ForgottenItIsNobodysRecord) {
  LastPushFile::save(dir_, LastPush::make(kHash, kXPath, kShare, 29, 3, 848, true));
  LastPushFile::save(dir_, std::nullopt);
  EXPECT_FALSE(LastPushFile::matching(dir_, kHash, kXPath, kShare));
  EXPECT_TRUE(fs::is_empty(dir_));
}
