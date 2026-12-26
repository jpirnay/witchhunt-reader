// Our last push of a book on the card (src/activities/reader/LastPushFile): what the next sync knows our own record by.
#include <HalStorage.h>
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
  EXPECT_EQ(LastPushFile::matching(dir_, kHash, kXPath, kShare).owner, RecordOwner::AnotherReader)
      << "nothing pushed yet";
  LastPushFile::save(dir_, LastPush::make(kHash, kXPath, kShare, 29, 3, 848, true));
  const auto own = LastPushFile::matching(dir_, kHash, kXPath, kShare).push;
  ASSERT_TRUE(own);
  EXPECT_EQ(own->spineIndex, 29);
  EXPECT_EQ(own->page, 3);
  EXPECT_EQ(own->visibleOffset, 848u);
  EXPECT_TRUE(own->hasVisibleOffset);
  EXPECT_EQ(LastPushFile::matching(dir_, kHash, "/body/DocFragment[31]/body/p[1]/text().0", kShare).owner,
            RecordOwner::AnotherReader)
      << "another device's";
  EXPECT_EQ(LastPushFile::matching(dir_, "fedcba9876543210fedcba9876543210", kXPath, kShare).owner,
            RecordOwner::AnotherReader)
      << "another document id";
}

// A silent push knows no content offset, and its record is ours all the same.
TEST_F(LastPushFileTest, APushWithoutAnOffsetIsKnownToo) {
  LastPushFile::save(dir_, LastPush::make(kHash, kXPath, kShare, 29, 3, 0, false));
  const auto own = LastPushFile::matching(dir_, kHash, kXPath, kShare).push;
  ASSERT_TRUE(own);
  EXPECT_FALSE(own->hasVisibleOffset);
}

// A page of a comic: its record names the chapter alone.
TEST_F(LastPushFileTest, APushFromAChapterWithoutTextIsKnownByItsPercentage) {
  const char* const chapter = "/body/DocFragment[30]/body";
  LastPushFile::save(dir_, LastPush::make(kHash, chapter, kShare, 29, 3, 0, true));
  EXPECT_EQ(LastPushFile::matching(dir_, kHash, chapter, kShare).owner, RecordOwner::Us);
  EXPECT_EQ(LastPushFile::matching(dir_, kHash, chapter, ProgressPpb(430000000)).owner, RecordOwner::AnotherReader)
      << "another reader, further on";
  EXPECT_EQ(LastPushFile::matching(dir_, kHash, chapter, std::nullopt).owner, RecordOwner::AnotherReader);
}

TEST_F(LastPushFileTest, OnlyTheLastPushIsOurs) {
  LastPushFile::save(dir_, LastPush::make(kHash, kXPath, kShare, 29, 3, 848, true));
  const char* const later = "/body/DocFragment[31]/body/p[1]/text().0";
  LastPushFile::save(dir_, LastPush::make(kHash, later, kShare, 30, 0, 0, false));
  EXPECT_EQ(LastPushFile::matching(dir_, kHash, kXPath, kShare).owner, RecordOwner::AnotherReader);
  EXPECT_EQ(LastPushFile::matching(dir_, kHash, later, kShare).owner, RecordOwner::Us);

  // One that cannot be kept leaves none, rather than the one before it.
  LastPushFile::save(dir_,
                     LastPush::make(kHash, std::string(LastPush::kMaxXPath, 'x').c_str(), kShare, 1, 1, 0, false));
  EXPECT_EQ(LastPushFile::matching(dir_, kHash, later, kShare).owner, RecordOwner::AnotherReader);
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
  EXPECT_EQ(LastPushFile::matching(dir_, kHash, kXPath, kShare).owner, RecordOwner::AnotherReader);
  EXPECT_TRUE(fs::is_empty(dir_));
}

// One error of the card, and our own record was another reader's: a reader who had gone back was moved to it.
TEST_F(LastPushFileTest, AfterACardErrorItIsNotKnownWhoseTheRecordIs) {
  LastPushFile::save(dir_, LastPush::make(kHash, kXPath, kShare, 29, 3, 848, true));
  Storage.failReadOpens = true;
  EXPECT_EQ(LastPushFile::matching(dir_, kHash, kXPath, kShare).owner, RecordOwner::NotKnown);
  Storage.failReadOpens = false;
  Storage.failLookups = -1;
  EXPECT_EQ(LastPushFile::matching(dir_, kHash, kXPath, kShare).owner, RecordOwner::NotKnown);
  Storage.failLookups = 1;
  EXPECT_EQ(LastPushFile::matching(dir_, kHash, kXPath, kShare).owner, RecordOwner::Us) << "asked a second time";
  Storage.failLookups = 0;
}

TEST_F(LastPushFileTest, AFileThatIsNoRecordSaysNothingOfTheServers) {
  LastPushFile::save(dir_, LastPush::make(kHash, kXPath, kShare, 29, 3, 848, true));
  const fs::path file = fs::path(dir_) / "kosync_push.bin";
  fs::resize_file(file, fs::file_size(file) - 1);
  EXPECT_EQ(LastPushFile::matching(dir_, kHash, kXPath, kShare).owner, RecordOwner::NotKnown);
  // A push that went through puts it right.
  LastPushFile::save(dir_, LastPush::make(kHash, kXPath, kShare, 29, 3, 848, true));
  EXPECT_EQ(LastPushFile::matching(dir_, kHash, kXPath, kShare).owner, RecordOwner::Us);
}

// The next push has a shorter XPath: nothing of the one before may stay behind it.
TEST_F(LastPushFileTest, AShorterRecordGoesOverALongerOne) {
  LastPushFile::save(dir_, LastPush::make(kHash, kXPath, kShare, 29, 3, 848, true));
  constexpr const char* shorter = "/body/DocFragment[2]/body/p[1]/text().0";
  LastPushFile::save(dir_, LastPush::make(kHash, shorter, kShare, 1, 0, 0, true));
  EXPECT_EQ(LastPushFile::matching(dir_, kHash, shorter, kShare).owner, RecordOwner::Us);
}

// exists() says no after a card error, and the push before stayed for the last one.
TEST_F(LastPushFileTest, ARecordTheCardDidNotShowIsRemovedAllTheSame) {
  LastPushFile::save(dir_, LastPush::make(kHash, kXPath, kShare, 29, 3, 848, true));
  Storage.failLookups = 1;
  LastPushFile::save(dir_, std::nullopt);
  Storage.failLookups = 0;
  EXPECT_EQ(LastPushFile::matching(dir_, kHash, kXPath, kShare).owner, RecordOwner::AnotherReader);
}

// The push reached the server and could not be noted: by the note of the one before, our own record was another
// reader's.
TEST_F(LastPushFileTest, APushThatCannotBeNotedLeavesItOpenWhoseTheRecordIs) {
  LastPushFile::save(dir_, LastPush::make(kHash, kXPath, kShare, 29, 3, 848, true));
  constexpr const char* later = "/body/DocFragment[31]/body/p[1]/text().0";
  HalFile::failWritesFrom = 1;  // no room for a whole record
  LastPushFile::save(dir_, LastPush::make(kHash, later, kShare, 30, 0, 0, true));
  HalFile::failWritesFrom = -1;
  EXPECT_EQ(LastPushFile::matching(dir_, kHash, later, kShare).owner, RecordOwner::NotKnown);
}
