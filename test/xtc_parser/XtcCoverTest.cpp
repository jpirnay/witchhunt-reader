// The cover and the thumbnails Xtc makes of a book's first page. A power cut or a full card leaves such a file cut
// short; it was there, so it counted as made, and the cover stayed cut on every screen until the cache was deleted.

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

#include "HalStorage.h"
#include "Xtc.h"
#include "XtcTestBook.h"

namespace fs = std::filesystem;

namespace {

constexpr uint16_t kPageWidth = 160;
constexpr uint16_t kPageHeight = 240;

class XtcCoverTest : public ::testing::TestWithParam<uint32_t> {
 protected:
  void SetUp() override {
    work = fs::temp_directory_path() / ("xtc_cover_" + std::to_string(GetParam()) + "_" +
                                        std::to_string(::testing::UnitTest::GetInstance()->random_seed()) +
                                        ::testing::UnitTest::GetInstance()->current_test_info()->name()[0]);
    fs::remove_all(work);
    fs::create_directories(work / "cache");
    const std::string name = (work.filename() / "book.xtc").string();
    path = xtc_test::writeBook(name, xtc::XTC_MAGIC, GetParam(), kPageWidth, kPageHeight);
  }
  void TearDown() override {
    std::error_code ec;
    fs::remove_all(work, ec);
  }

  std::unique_ptr<Xtc> open() const {
    auto book = std::make_unique<Xtc>(path, (work / "cache").string());
    EXPECT_TRUE(book->load());
    return book;
  }

  static std::string bytesOf(const std::string& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  }
  static void cutShort(const std::string& file) { fs::resize_file(file, fs::file_size(file) / 2); }

  fs::path work;
  std::string path;
};

TEST_P(XtcCoverTest, ACoverCutShortIsMadeAgain) {
  const auto book = open();
  ASSERT_TRUE(book->generateCoverBmp());
  EXPECT_TRUE(book->coverBmpReady());
  const std::string whole = bytesOf(book->getCoverBmpPath());
  cutShort(book->getCoverBmpPath());
  EXPECT_FALSE(book->coverBmpReady());
  EXPECT_TRUE(book->generateCoverBmp());
  EXPECT_TRUE(bytesOf(book->getCoverBmpPath()) == whole);
}

TEST_P(XtcCoverTest, AThumbnailCutShortIsMadeAgain) {
  const auto book = open();
  ASSERT_TRUE(book->generateThumbBmp(60, 100));
  const std::string whole = bytesOf(book->getThumbBmpPath(60, 100));
  cutShort(book->getThumbBmpPath(60, 100));
  EXPECT_TRUE(book->generateThumbBmp(60, 100));
  EXPECT_TRUE(bytesOf(book->getThumbBmpPath(60, 100)) == whole);
}

TEST_P(XtcCoverTest, AThumbnailByHeightCutShortIsMadeAgain) {
  const auto book = open();
  ASSERT_TRUE(book->generateThumbBmp(100));
  const std::string whole = bytesOf(book->getThumbBmpPath(100));
  cutShort(book->getThumbBmpPath(100));
  EXPECT_TRUE(book->generateThumbBmp(100));
  EXPECT_TRUE(bytesOf(book->getThumbBmpPath(100)) == whole);
}

// A whole one is not made again: a sleep or a Home screen would wait for it each time.
TEST_P(XtcCoverTest, AWholeThumbnailIsKept) {
  const auto book = open();
  ASSERT_TRUE(book->generateThumbBmp(60, 100));
  const size_t writes = HalFile::writes;
  EXPECT_TRUE(book->generateThumbBmp(60, 100));
  EXPECT_EQ(HalFile::writes, writes);
}

// A full card takes less than it is given; that is no thumbnail.
TEST_P(XtcCoverTest, AThumbnailTheCardHasNoRoomForIsNotReportedAsMade) {
  const auto book = open();
  HalFile::failWritesFrom = 200;
  EXPECT_FALSE(book->generateThumbBmp(60, 100));
  HalFile::failWritesFrom = -1;
  EXPECT_FALSE(fs::exists(book->getThumbBmpPath(60, 100)));
}

INSTANTIATE_TEST_SUITE_P(Depths, XtcCoverTest, ::testing::Values(xtc::XTG_MAGIC, xtc::XTH_MAGIC));

}  // namespace
