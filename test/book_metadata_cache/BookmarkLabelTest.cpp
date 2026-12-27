// What the bookmark lists show for a bookmark with no name: the chapter it is in, read from book.bin.

#include <HalStorage.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "BigSpineBook.h"
#include "BookMetadataCache.h"
#include "src/BookmarkFile.h"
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
    build(book, {{"Loomings", 1}, {"The Carpet-Bag", 2}});
  }
  // The book's cache, with a TOC of these titles, each at a spine item.
  void build(const big_spine_book::Book& book, const std::vector<std::pair<std::string, int>>& toc) {
    BookMetadataCache cache(dir_ + "/cache");
    ASSERT_TRUE(cache.beginWrite());
    ASSERT_TRUE(cache.beginContentOpfPass());
    for (const std::string& href : book.spineHrefs) cache.createSpineEntry(href);
    ASSERT_TRUE(cache.endContentOpfPass());
    ASSERT_TRUE(cache.beginTocPass());
    for (const auto& [title, spine] : toc) cache.createTocEntry(title, book.spineHrefs[spine], "", 1);
    ASSERT_TRUE(cache.endTocPass());
    ASSERT_TRUE(cache.endWrite());
    ASSERT_TRUE(cache.buildBookBin(book.path, {}));
  }
  void TearDown() override {
    std::error_code ec;
    fs::remove_all(dir_, ec);
  }

  std::string label(const uint16_t spine, const uint16_t page, const bool sectionsForPoorToc = true) {
    BookMetadataCache book(dir_ + "/cache");
    EXPECT_TRUE(book.load());
    const Bookmark bookmark{spine, page, {}};
    return BookmarkLabel::asName(
        BookmarkLabel::chapter(BookmarkLabel::chapterTitle(book, spine, sectionsForPoorToc), bookmark), bookmark);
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

// Of a file with several chapters it is the last one that goes on in the next file, not the first.
TEST_F(BookmarkLabelTest, AnItemWithNoEntryOfItsOwnIsInTheLastChapterOfTheItemBefore) {
  build(big_spine_book::write(dir_ + "/several.epub", 7, 0),
        {{"One", 1}, {"Two", 1}, {"Three", 1}, {"Four", 4}, {"Five", 6}});
  EXPECT_EQ(label(1, 0), "One - STR_PAGE_PREFIX1");
  EXPECT_EQ(label(2, 0), "Three - STR_PAGE_PREFIX1");
  EXPECT_EQ(label(3, 0), "Three - STR_PAGE_PREFIX1") << "and in the one after that";
  EXPECT_EQ(label(4, 0), "Four - STR_PAGE_PREFIX1");
  EXPECT_EQ(label(5, 0), "Four - STR_PAGE_PREFIX1");
  EXPECT_EQ(label(6, 0), "Five - STR_PAGE_PREFIX1");
}

TEST_F(BookmarkLabelTest, WithoutAChapterItIsTheSpineItem) {
  EXPECT_EQ(label(0, 4), "STR_SECTION_PREFIX1 - STR_PAGE_PREFIX5");
  EXPECT_EQ(label(40, 4), "STR_SECTION_PREFIX41 - STR_PAGE_PREFIX5") << "a bookmark of a longer book, since replaced";
  BookMetadataCache none(dir_ + "/elsewhere");
  EXPECT_EQ(BookmarkLabel::chapterTitle(none, 1, true), "");
}

// Every item after "Cover" inherits its entry, so the TOC would name the cover for the whole book.
TEST_F(BookmarkLabelTest, ATocThatNamesTooLittleGivesSectionsAsTheListInTheBookDoes) {
  build(big_spine_book::write(dir_ + "/poor.epub", 50, 0), {{"Cover", 0}});
  EXPECT_EQ(label(30, 4), "STR_SECTION_PREFIX31 - STR_PAGE_PREFIX5");
  EXPECT_EQ(label(30, 4, false), "Cover - STR_PAGE_PREFIX5") << "the setting is off";
}

// Its number only names it until the chapter is laid out (BookmarkStore::moveUnlaid).
TEST_F(BookmarkLabelTest, ABookmarkWithNoPageYetShowsNone) {
  EXPECT_EQ(BookmarkLabel::page(Bookmark{1, Bookmark::kFirstUnlaid, {}}), "");
  EXPECT_EQ(label(1, Bookmark::kFirstUnlaid), "Loomings");
  EXPECT_EQ(label(0, UINT16_MAX), "STR_SECTION_PREFIX1");
  EXPECT_EQ(label(1, Bookmark::kFirstUnlaid - 1), "Loomings - STR_PAGE_PREFIX64512");
  const std::string longTitle(bookmark_file::kMaxNameBytes + 5, 'x');
  EXPECT_EQ(BookmarkLabel::asName(longTitle, Bookmark{1, Bookmark::kFirstUnlaid, {}}).size(),
            bookmark_file::kMaxNameBytes);
}

TEST_F(BookmarkLabelTest, ANameFromALongTitleKeepsThePageAndWholeCharacters) {
  const Bookmark bookmark{0, 11, {}};
  const std::string suffix = " - STR_PAGE_PREFIX12";
  // One byte more each time, so that the limit falls at every place in a three-byte character.
  for (const std::string lead : {"", "a", "ab"}) {
    std::string title = lead;
    for (int i = 0; i < 45; i++) title += "\u7ae0";
    const std::string name = BookmarkLabel::asName(title, bookmark);
    EXPECT_LE(name.size(), bookmark_file::kMaxNameBytes);
    EXPECT_GT(name.size(), bookmark_file::kMaxNameBytes - 3) << "no more is cut than has to be";
    ASSERT_TRUE(name.ends_with(suffix)) << name;
    EXPECT_EQ((name.size() - suffix.size() - lead.size()) % 3, 0u) << name;
  }
  const std::string fits(bookmark_file::kMaxNameBytes - suffix.size(), 'x');
  EXPECT_EQ(BookmarkLabel::asName(fits, bookmark), fits + suffix);
}

}  // namespace
