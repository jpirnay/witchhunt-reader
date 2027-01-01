// details.bin: the Details view's record of a never-opened EPUB's metadata. It must come back
// exactly as written, and must refuse to answer for a different book or an edited sidecar.

#include <BookDetails.h>
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

#include "test/shims/HostTempDir.h"

namespace fs = std::filesystem;

namespace {

class BookDetailsCacheTest : public ::testing::Test {
 protected:
  void SetUp() override {
    const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
    dir_ = hostTempDir() / ("book_details_test_" + std::string(info->name()));
    fs::remove_all(dir_);
    fs::create_directories(dir_);
    path_ = (dir_ / "details.bin").string();
  }
  void TearDown() override { fs::remove_all(dir_); }

  static BookDetails sample() {
    BookDetails d;
    d.title = "Der Zauberberg";
    d.author = "Thomas Mann";
    d.primaryAuthor = "Thomas Mann";
    d.authorSort = "Mann, Thomas";
    d.series = "Werke";
    d.seriesIndex = "3";
    d.isbn = "9783596294336";
    d.asin = "B004OL2JMS";
    return d;
  }

  fs::path dir_;
  std::string path_;
};

TEST_F(BookDetailsCacheTest, RoundTrips) {
  ASSERT_TRUE(BookDetailsCache::write(path_, 12345, 77, sample()));
  BookDetails out;
  ASSERT_TRUE(BookDetailsCache::read(path_, 12345, 77, out));
  EXPECT_EQ(out.title, "Der Zauberberg");
  EXPECT_EQ(out.author, "Thomas Mann");
  EXPECT_EQ(out.primaryAuthor, "Thomas Mann");
  EXPECT_EQ(out.authorSort, "Mann, Thomas");
  EXPECT_EQ(out.series, "Werke");
  EXPECT_EQ(out.seriesIndex, "3");
  EXPECT_EQ(out.isbn, "9783596294336");
  EXPECT_EQ(out.asin, "B004OL2JMS");
}

TEST_F(BookDetailsCacheTest, EmptyRecordOfAFailedParseIsStillAnAnswer) {
  ASSERT_TRUE(BookDetailsCache::write(path_, 10, 0, BookDetails{}));
  BookDetails out = sample();
  ASSERT_TRUE(BookDetailsCache::read(path_, 10, 0, out));
  EXPECT_TRUE(out.title.empty());
  EXPECT_TRUE(out.author.empty());
}

TEST_F(BookDetailsCacheTest, ADifferentBookSizeIsNotAnswered) {
  ASSERT_TRUE(BookDetailsCache::write(path_, 12345, 0, sample()));
  BookDetails out;
  EXPECT_FALSE(BookDetailsCache::read(path_, 54321, 0, out));
  EXPECT_TRUE(out.title.empty());
}

TEST_F(BookDetailsCacheTest, AnUnknownBookSizeSkipsTheSizeCheck) {
  ASSERT_TRUE(BookDetailsCache::write(path_, 12345, 0, sample()));
  BookDetails out;
  EXPECT_TRUE(BookDetailsCache::read(path_, 0, 0, out));
}

TEST_F(BookDetailsCacheTest, AnEditedSidecarIsNotAnswered) {
  ASSERT_TRUE(BookDetailsCache::write(path_, 12345, 77, sample()));
  BookDetails out;
  EXPECT_FALSE(BookDetailsCache::read(path_, 12345, 78, out));
  EXPECT_FALSE(BookDetailsCache::read(path_, 12345, 0, out));  // sidecar since removed
}

TEST_F(BookDetailsCacheTest, MissingOrTruncatedFileIsNotAnswered) {
  BookDetails out;
  EXPECT_FALSE(BookDetailsCache::read(path_, 1, 0, out));

  ASSERT_TRUE(BookDetailsCache::write(path_, 1, 0, sample()));
  fs::resize_file(path_, fs::file_size(path_) - 3);
  EXPECT_FALSE(BookDetailsCache::read(path_, 1, 0, out));
}

// Any other format version is parsed again. Version 1 has no primary author (answering from it
// would group the book under "Unknown author" for good), version 2 no ISBN or ASIN (KOReader sync
// would go without them until the book changed), 99 is a record from the future.
TEST_F(BookDetailsCacheTest, AnotherFormatVersionIsNotAnswered) {
  for (const int version : {1, 2, 99}) {
    ASSERT_TRUE(BookDetailsCache::write(path_, 1, 0, sample()));
    {
      std::fstream f(path_, std::ios::in | std::ios::out | std::ios::binary);
      f.put(static_cast<char>(version));
    }
    BookDetails out;
    EXPECT_FALSE(BookDetailsCache::read(path_, 1, 0, out)) << "version " << version;
  }
}

}  // namespace
