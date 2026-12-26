// BookMetadataCache::readLanguage: the book's language and its spine's direction from book.bin without a load(). The
// reader asks it before the book opens, so a Noto CJK reader font is installed once as the sibling the book's language
// asks for (SdCardFontSystem::effectiveReaderFamily) instead of once as the configured face and again as the sibling,
// and so the settings of the book come from the reading profile that is its default (bookReaderSettings()).

#include <HalStorage.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "BigSpineBook.h"
#include "BookMetadataCache.h"

namespace fs = std::filesystem;

namespace {

class BookLanguageTest : public testing::Test {
 protected:
  void SetUp() override {
    dir_ = (fs::temp_directory_path() / ("book_language_" + std::to_string(getpid()))).string();
    fs::remove_all(dir_);
    fs::create_directories(dir_);
    cacheDir_ = dir_ + "/cache";
    fs::create_directories(cacheDir_);
    book_ = big_spine_book::write(dir_ + "/book.epub", 3, 0);
  }

  void TearDown() override {
    std::error_code ec;
    fs::remove_all(dir_, ec);
  }

  // book.bin as Epub::load builds it, with `metadata`.
  void build(const BookMetadataCache::BookMetadata& metadata) {
    BookMetadataCache cache(cacheDir_);
    ASSERT_TRUE(cache.beginWrite());
    ASSERT_TRUE(cache.beginContentOpfPass());
    for (const std::string& href : book_.spineHrefs) cache.createSpineEntry(href);
    ASSERT_TRUE(cache.endContentOpfPass());
    ASSERT_TRUE(cache.beginTocPass());
    ASSERT_TRUE(cache.endTocPass());
    ASSERT_TRUE(cache.endWrite());
    ASSERT_TRUE(cache.buildBookBin(book_.path, metadata));
  }

  std::string bookBin() const {
    std::ifstream in(cacheDir_ + "/book.bin", std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  }
  void setBookBin(const std::string& bytes) const { std::ofstream(cacheDir_ + "/book.bin", std::ios::binary) << bytes; }

  // Where book.bin has the direction's byte: after the version, the LUT's offset, the two counts and the TOC's flag,
  // and eight strings with their lengths.
  static size_t directionAt(const BookMetadataCache::BookMetadata& m) {
    size_t at = 1 + 4 + 2 + 2 + 1;
    for (const std::string* text : {&m.title, &m.author, &m.language, &m.coverItemHref, &m.textReferenceHref, &m.series,
                                    &m.seriesIndex, &m.description}) {
      at += sizeof(uint32_t) + text->size();
    }
    return at;
  }

  static BookMetadataCache::BookMetadata chineseBook() {
    BookMetadataCache::BookMetadata metadata;
    metadata.title = "北京故事";
    metadata.author = "作者";
    metadata.language = "zh-Hant";
    metadata.coverItemHref = "OEBPS/cover.jpg";
    metadata.textReferenceHref = "OEBPS/ch1.xhtml";
    metadata.series = "Series";
    metadata.seriesIndex = "2";
    metadata.description = std::string(300, 'd');
    metadata.pageProgression = PageProgression::Rtl;
    return metadata;
  }

  std::string dir_;
  std::string cacheDir_;
  big_spine_book::Book book_;
};

TEST_F(BookLanguageTest, ReadsTheLanguageAndTheDirectionLoadReads) {
  BookMetadataCache::BookMetadata metadata;
  metadata.title = "北京故事";
  metadata.author = std::string(3000, 'a');  // a long string before the language must be skipped whole
  metadata.language = "zh-Hant";
  metadata.description = std::string(9000, 'd');  // longer than a string load() takes, and before the direction
  for (const PageProgression direction : {PageProgression::Rtl, PageProgression::Ltr, PageProgression::Default}) {
    metadata.pageProgression = direction;
    build(metadata);

    std::string language;
    bool rightToLeft = direction != PageProgression::Rtl;
    ASSERT_TRUE(BookMetadataCache::readLanguage(cacheDir_, language, rightToLeft));
    BookMetadataCache loaded(cacheDir_);
    ASSERT_TRUE(loaded.load());
    EXPECT_EQ(loaded.coreMetadata.language, "zh-Hant");
    EXPECT_EQ(language, loaded.coreMetadata.language);
    EXPECT_EQ(loaded.coreMetadata.pageProgression, direction);
    EXPECT_EQ(rightToLeft, direction == PageProgression::Rtl);
  }
}

TEST_F(BookLanguageTest, ABookWithoutALanguageReadsEmpty) {
  BookMetadataCache::BookMetadata metadata;
  metadata.title = "Untagged";
  build(metadata);

  std::string language = "stale";
  bool rightToLeft = true;
  ASSERT_TRUE(BookMetadataCache::readLanguage(cacheDir_, language, rightToLeft));
  EXPECT_EQ(language, "");
  EXPECT_FALSE(rightToLeft);
}

TEST_F(BookLanguageTest, ACutBookBinIsNoLanguageUnlessBothAreThere) {
  const auto metadata = chineseBook();
  build(metadata);
  const std::string whole = bookBin();
  const size_t direction = directionAt(metadata);
  ASSERT_EQ(whole[direction], static_cast<char>(PageProgression::Rtl));
  for (size_t length = whole.size(); length-- > 0;) {
    fs::resize_file(cacheDir_ + "/book.bin", length);
    std::string language;
    bool rightToLeft = false;
    const bool found = BookMetadataCache::readLanguage(cacheDir_, language, rightToLeft);
    ASSERT_EQ(found, length > direction) << length << " of " << whole.size() << " bytes";
    if (found) {
      ASSERT_EQ(language, "zh-Hant") << length;
      ASSERT_TRUE(rightToLeft) << length;
    }
  }
}

TEST_F(BookLanguageTest, AStringLongerThanTheFileIsNoLanguage) {
  const auto metadata = chineseBook();
  build(metadata);
  const std::string whole = bookBin();
  const size_t direction = directionAt(metadata);
  const size_t descriptionLength = direction - metadata.description.size() - sizeof(uint32_t);
  // One byte more than there is, and one that would wrap round to a place inside the file.
  const uint32_t tooLong = static_cast<uint32_t>(whole.size() - descriptionLength - sizeof(uint32_t)) + 1;
  for (const uint32_t length : {tooLong, uint32_t{0xFFFFFFF0}, uint32_t{0xFFFFFFFF}}) {
    std::string damaged = whole;
    for (size_t i = 0; i < sizeof(length); ++i) {
      damaged[descriptionLength + i] = static_cast<char>(length >> (8 * i));
    }
    setBookBin(damaged);
    std::string language;
    bool rightToLeft = false;
    EXPECT_FALSE(BookMetadataCache::readLanguage(cacheDir_, language, rightToLeft)) << length;
  }
}

TEST_F(BookLanguageTest, AnUnknownDirectionIsNotRightToLeft) {
  const auto metadata = chineseBook();
  build(metadata);
  std::string damaged = bookBin();
  damaged[directionAt(metadata)] = 7;
  setBookBin(damaged);
  std::string language;
  bool rightToLeft = true;
  ASSERT_TRUE(BookMetadataCache::readLanguage(cacheDir_, language, rightToLeft));
  EXPECT_EQ(language, "zh-Hant");
  EXPECT_FALSE(rightToLeft);
  BookMetadataCache loaded(cacheDir_);
  ASSERT_TRUE(loaded.load());
  EXPECT_EQ(loaded.coreMetadata.pageProgression, PageProgression::Default);
}

TEST_F(BookLanguageTest, NoBookBinIsNoLanguage) {
  std::string language;
  bool rightToLeft = false;
  EXPECT_FALSE(BookMetadataCache::readLanguage(cacheDir_, language, rightToLeft));
}

TEST_F(BookLanguageTest, ABookBinOfAnotherVersionIsNoLanguage) {
  // load() rebuilds such a book.bin, so the language it would read is not the book's yet.
  BookMetadataCache::BookMetadata metadata;
  metadata.language = "ja";
  build(metadata);
  {
    std::fstream f(cacheDir_ + "/book.bin", std::ios::in | std::ios::out | std::ios::binary);
    f.put(static_cast<char>(0xFF));
  }
  std::string language;
  bool rightToLeft = false;
  EXPECT_FALSE(BookMetadataCache::readLanguage(cacheDir_, language, rightToLeft));
}

}  // namespace
