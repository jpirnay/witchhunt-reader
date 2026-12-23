// What the bookmark lists show for a bookmark with no name: the chapter it is in, read from book.bin.

#include <HalStorage.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <string>

#include "BigSpineBook.h"
#include "BookMetadataCache.h"
#include "src/BookmarkLabel.h"

namespace fs = std::filesystem;

namespace {

// Four spine items; the TOC names the second and the third.
class BookmarkLabelTest : public testing::Test {
 protected:
  void SetUp() override {
    dir_ = (fs::temp_directory_path() / ("bookmark_label_" + std::to_string(getpid()))).string();
    fs::remove_all(dir_);
    fs::create_directories(dir_ + "/cache");
    const auto book = big_spine_book::write(dir_ + "/book.epub", 4, 0);
    BookMetadataCache cache(dir_ + "/cache");
    ASSERT_TRUE(cache.beginWrite());
    ASSERT_TRUE(cache.beginContentOpfPass());
    for (const std::string& href : book.spineHrefs) cache.createSpineEntry(href);
    ASSERT_TRUE(cache.endContentOpfPass());
    ASSERT_TRUE(cache.beginTocPass());
    cache.createTocEntry("Loomings", book.spineHrefs[1], "", 1);
    cache.createTocEntry("The Carpet-Bag", book.spineHrefs[2], "", 1);
    ASSERT_TRUE(cache.endTocPass());
    ASSERT_TRUE(cache.endWrite());
    ASSERT_TRUE(cache.buildBookBin(book.path, {}));
  }
  void TearDown() override {
    std::error_code ec;
    fs::remove_all(dir_, ec);
  }

  std::string label(const uint16_t spine, const uint16_t page) {
    BookMetadataCache book(dir_ + "/cache");
    EXPECT_TRUE(book.load());
    return BookmarkLabel::inChapter(BookmarkLabel::chapterTitle(book, spine), Bookmark{spine, page, {}});
  }

  std::string dir_;
};

TEST_F(BookmarkLabelTest, NamesTheChapter) {
  EXPECT_EQ(label(1, 11), "Loomings - STR_PAGE_PREFIX12");
  EXPECT_EQ(label(2, 0), "The Carpet-Bag - STR_PAGE_PREFIX1");
}

TEST_F(BookmarkLabelTest, AnItemWithNoEntryOfItsOwnIsInTheChapterBefore) {
  EXPECT_EQ(label(3, 4), "The Carpet-Bag - STR_PAGE_PREFIX5");
}

TEST_F(BookmarkLabelTest, WithoutAChapterItIsTheSpineItem) {
  EXPECT_EQ(label(0, 4), "STR_SECTION_PREFIX1, STR_PAGE_PREFIX5");
  EXPECT_EQ(label(40, 4), "STR_SECTION_PREFIX41, STR_PAGE_PREFIX5") << "a bookmark of a longer book, since replaced";
  BookMetadataCache none(dir_ + "/elsewhere");
  EXPECT_EQ(BookmarkLabel::chapterTitle(none, 1), "");
}

}  // namespace
