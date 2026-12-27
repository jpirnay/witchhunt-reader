// What a lookup answers when the card does not give the archive's directory. "Not in the archive" is kept for good by
// those who ask (a picture becomes its alt text, a protected book is recorded as plain), so a read error must not say
// it.
#include <gtest/gtest.h>
#include <unistd.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "HalStorage.h"
#include "TestZip.h"
#include "ZipFile.h"

namespace {

using Lookup = ZipFile::Lookup;

struct ZipCardError : testing::Test {
  std::string path;
  uint32_t directory = 0;  // where the central directory starts
  uint32_t size = 0;       // of the archive

  void SetUp() override {
    noFaults();
    path = (std::filesystem::temp_directory_path() / ("zip_card_error_" + std::to_string(getpid()) + ".zip")).string();
    // 60 entries of 56 bytes: the directory is longer than one read window (1 KB of heap).
    std::vector<test_zip::EntrySpec> entries;
    for (int i = 10; i < 70; ++i) entries.push_back({"img/" + std::to_string(i) + ".png", "data"});
    test_zip::writeZip(path, entries);
    ZipFile zip{path};
    ASSERT_NE(zip.loadDetails(), nullptr);
    directory = zip.details().centralDirOffset;
    size = zip.details().fileSize;
  }
  void TearDown() override {
    noFaults();
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
  }
  static void noFaults() {
    HalFile::failReadsFrom = -1;
    HalFile::failOneReadFrom = -1;
    HalFile::failReadAt = -1;
    HalFile::failReadAtTimes = -1;
    HalFile::failSeekAt = -1;
    HalStorage::failReadOpens = false;
  }
  Lookup ask(const char* name) const {
    ZipFile zip{path};
    ZipFile::FileStatSlim stat = {};
    return zip.lookUp(name, &stat);
  }
};

TEST_F(ZipCardError, WithoutOneAnEntryIsThereOrNot) {
  EXPECT_EQ(ask("img/69.png"), Lookup::Found);
  EXPECT_EQ(ask("img/70.png"), Lookup::NotThere);
}

TEST_F(ZipCardError, ACardThatDoesNotAnswerIsNoMissingEntry) {
  HalFile::failReadsFrom = 0;
  EXPECT_EQ(ask("img/69.png"), Lookup::Unreadable) << "no end record";
  noFaults();
  HalStorage::failReadOpens = true;
  EXPECT_EQ(ask("img/69.png"), Lookup::Unreadable) << "the archive does not open";
}

TEST_F(ZipCardError, NorIsADirectoryCutShortByIt) {
  // The end record is read in one window that holds the whole of this small archive, the directory anew from its start.
  // Every read there fails, then only those of its second kilobyte.
  for (const uint32_t at : {directory, directory + 1024}) {
    HalFile::failReadAt = static_cast<long>(at);
    EXPECT_EQ(ask("img/69.png"), Lookup::Unreadable) << at - directory;
    EXPECT_EQ(ask("img/70.png"), Lookup::Unreadable) << at - directory;
  }
  EXPECT_EQ(ask("img/10.png"), Lookup::Found) << "before the part that cannot be read";
}

TEST_F(ZipCardError, NorIsASeekThatFails) {
  HalFile::failSeekAt = static_cast<long>(directory);
  EXPECT_EQ(ask("img/69.png"), Lookup::Unreadable);
}

TEST_F(ZipCardError, OneFailedReadIsTriedAgain) {
  for (const uint32_t at : {directory, directory + 1024}) {
    HalFile::failReadAt = static_cast<long>(at);
    HalFile::failReadAtTimes = 1;
    EXPECT_EQ(ask("img/69.png"), Lookup::Found) << at - directory;
  }
}

// The lookup starts after the entry found last and wraps: an error on either way.
TEST_F(ZipCardError, AnErrorAfterTheWrapCountsToo) {
  ZipFile zip{path};
  ZipFile::FileStatSlim stat = {};
  ASSERT_EQ(zip.lookUp("img/69.png", &stat), Lookup::Found);
  HalFile::failReadAt = static_cast<long>(directory);
  EXPECT_EQ(zip.lookUp("img/10.png", &stat), Lookup::Unreadable);
  noFaults();
  EXPECT_EQ(zip.lookUp("img/10.png", &stat), Lookup::Found) << "the card answers again";
}

// A damaged archive is not a card error: what a caller keeps about it is right at every open.
TEST_F(ZipCardError, ADamagedArchiveHasNoSuchEntry) {
  std::filesystem::resize_file(path, size - 30);  // its end record is gone
  EXPECT_EQ(ask("img/69.png"), Lookup::NotThere);
  std::filesystem::resize_file(path, 10);
  EXPECT_EQ(ask("img/69.png"), Lookup::NotThere);
}

TEST_F(ZipCardError, ACutWalkSaysSo) {
  ZipFile zip{path};
  int names = 0;
  EXPECT_TRUE(zip.streamCentralDirectoryNames([&](std::string_view) { ++names; }));
  EXPECT_EQ(names, 60);
  uint64_t whole = 0, cut = 0;
  EXPECT_TRUE(zip.contentFingerprint(&whole));
  // That walk reads 4 KB at a time: past the directory's end record, so the first read is the only one.
  HalFile::failReadAt = static_cast<long>(directory);
  EXPECT_FALSE(zip.streamCentralDirectoryNames([](std::string_view) {}));
  EXPECT_FALSE(zip.contentFingerprint(&cut)) << "the fingerprint of a part is another book's";
}

// Cut between two entries it looks like the directory's end.
TEST_F(ZipCardError, NorIsAFingerprintMadeOfWholeEntriesOnly) {
  std::vector<test_zip::EntrySpec> entries;
  // 64 bytes each in the directory, so an entry begins where the walk's second read of 4 KB does.
  for (int i = 100; i < 200; ++i) entries.push_back({"chapter-number-" + std::to_string(i), "data"});
  test_zip::writeZip(path, entries);
  ZipFile zip{path};
  uint64_t whole = 0, cut = 0;
  ASSERT_TRUE(zip.contentFingerprint(&whole));
  HalFile::failReadAt = static_cast<long>(zip.details().centralDirOffset + 4096);
  EXPECT_FALSE(zip.contentFingerprint(&cut));
}

}  // namespace
