// The stand-in thumbnail Txt draws for a book without a cover: as XtcCoverTest, one cut short is made again and one
// the card had no room for is not reported as made.

#include <ImageToBmp.h>
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

#include "HalStorage.h"
#include "Txt.h"
#include "test/shims/HostTempDir.h"

namespace fs = std::filesystem;

// The converters of a cover picture beside the book: none here.
bool ImageToBmp::convertFile(const char*, const std::string&, const std::string&, const Target&) { return false; }

namespace {

class TxtCoverTest : public ::testing::Test {
 protected:
  void SetUp() override {
    work =
        hostTempDir() / (std::string("txt_cover_") + ::testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work / "cache");
  }
  void TearDown() override {
    HalFile::failWritesFrom = -1;
    std::error_code ec;
    fs::remove_all(work, ec);
  }
  Txt book() const { return Txt((work / "book.txt").string(), (work / "cache").string()); }

  static std::string bytesOf(const std::string& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  }
  static void cutShort(const std::string& file) { fs::resize_file(file, fs::file_size(file) / 2); }

  fs::path work;
};

TEST_F(TxtCoverTest, AThumbnailCutShortIsMadeAgain) {
  const Txt txt = book();
  ASSERT_TRUE(txt.generateThumbBmp(120, 200));
  const std::string path = txt.getThumbBmpPath(120, 200);
  const std::string whole = bytesOf(path);
  cutShort(path);
  EXPECT_TRUE(txt.generateThumbBmp(120, 200));
  EXPECT_TRUE(bytesOf(path) == whole);
}

TEST_F(TxtCoverTest, AThumbnailByHeightCutShortIsMadeAgain) {
  const Txt txt = book();
  ASSERT_TRUE(txt.generateThumbBmp(200));
  const std::string path = txt.getThumbBmpPath(200);
  const std::string whole = bytesOf(path);
  cutShort(path);
  EXPECT_TRUE(txt.generateThumbBmp(200));
  EXPECT_TRUE(bytesOf(path) == whole);
}

TEST_F(TxtCoverTest, AThumbnailTheCardHasNoRoomForIsNotReportedAsMade) {
  const Txt txt = book();
  HalFile::failWritesFrom = 200;
  EXPECT_FALSE(txt.generateThumbBmp(120, 200));
  HalFile::failWritesFrom = -1;
  EXPECT_FALSE(fs::exists(txt.getThumbBmpPath(120, 200)));
}

}  // namespace
