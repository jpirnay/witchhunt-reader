// book.bin is loaded only when all of it is there. Its first byte, the version, was the one check, so a build that ran
// out of card left a file that loaded on every later open: spine items and TOC entries read from past its end.

#include <HalStorage.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "BigSpineBook.h"
#include "BookMetadataCache.h"

namespace fs = std::filesystem;

namespace {

class BookBinIntegrityTest : public testing::Test {
 protected:
  void SetUp() override {
    dir_ = (fs::temp_directory_path() / ("book_bin_integrity_" + std::to_string(getpid()))).string();
    fs::remove_all(dir_);
    fs::create_directories(dir_);
    cacheDir_ = dir_ + "/cache";
    fs::create_directories(cacheDir_);
    book_ = big_spine_book::write(dir_ + "/book.epub", 3, 0);
  }

  void TearDown() override {
    HalFile::failWritesFrom = -1;
    HalFile::failReadIn = -1;
    std::error_code ec;
    fs::remove_all(dir_, ec);
  }

  std::string bookBin() const { return cacheDir_ + "/book.bin"; }

  // The temp files of both passes, with `tocEntries` chapters.
  void writePasses(BookMetadataCache& cache, const int tocEntries) {
    ASSERT_TRUE(cache.beginWrite());
    ASSERT_TRUE(cache.beginContentOpfPass());
    for (const std::string& href : book_.spineHrefs) cache.createSpineEntry(href);
    ASSERT_TRUE(cache.endContentOpfPass());
    ASSERT_TRUE(cache.beginTocPass());
    for (int i = 0; i < tocEntries; i++) {
      cache.createTocEntry("Chapter " + std::to_string(i), book_.spineHrefs[i % book_.spineHrefs.size()],
                           /*anchor=*/"here", /*level=*/1);
    }
    ASSERT_TRUE(cache.endTocPass());
    ASSERT_TRUE(cache.endWrite());
  }

  static BookMetadataCache::BookMetadata metadata() {
    BookMetadataCache::BookMetadata m;
    m.title = "A Title";
    m.author = "An Author";
    m.language = "en";
    m.description = std::string(5000, 'd');  // longer than a string load() takes: skipped, the rest still read
    return m;
  }

  bool build(const int tocEntries) {
    BookMetadataCache cache(cacheDir_);
    writePasses(cache, tocEntries);
    return cache.buildBookBin(book_.path, metadata());
  }

  bool loads() const { return BookMetadataCache(cacheDir_).load(); }

  std::string bytes() const {
    std::ifstream in(bookBin(), std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  }
  void setBytes(const std::string& content) const {
    std::ofstream(bookBin(), std::ios::binary | std::ios::trunc) << content;
  }

  std::string dir_;
  std::string cacheDir_;
  big_spine_book::Book book_;
};

// An entry is numbered in 16 bits, with a sign, where a spine item names its chapter. A Markdown file of more headings
// than that had wrong names behind them, and of 65,536 on only the last few. Past the last number none is written.
TEST_F(BookBinIntegrityTest, MoreTocEntriesThanCanBeNumberedAreLeftOut) {
  constexpr int kMost = 32767;
  for (const int tocEntries : {kMost, kMost + 1, 65536 + 5}) {
    SCOPED_TRACE(tocEntries);
    ASSERT_TRUE(build(tocEntries));
    BookMetadataCache cache(cacheDir_);
    ASSERT_TRUE(cache.load());
    EXPECT_EQ(cache.getTocCount(), kMost);
    EXPECT_EQ(cache.getTocEntry(kMost - 1).title, "Chapter " + std::to_string(kMost - 1));
    for (int i = 0; i < 3; i++) EXPECT_EQ(cache.getSpineEntry(i).tocIndex, i) << "the first entry in it";
  }
}

TEST_F(BookBinIntegrityTest, OneCutShortAnywhereIsNotLoaded) {
  for (const int tocEntries : {0, 4}) {
    ASSERT_TRUE(build(tocEntries));
    const std::string whole = bytes();
    ASSERT_FALSE(whole.empty());
    EXPECT_TRUE(loads()) << tocEntries << " TOC entries";
    for (size_t length = 0; length < whole.size(); length++) {
      setBytes(whole.substr(0, length));
      ASSERT_FALSE(loads()) << tocEntries << " TOC entries, " << length << " of " << whole.size() << " bytes";
    }
    setBytes(whole);
    EXPECT_TRUE(loads()) << tocEntries << " TOC entries";
  }
}

TEST_F(BookBinIntegrityTest, OneTheCardHasNoRoomForIsNotKept) {
  ASSERT_TRUE(build(4));
  const long whole = static_cast<long>(bytes().size());
  for (const long room : {0L, 10L, 100L, whole / 2, whole - 1}) {
    BookMetadataCache cache(cacheDir_);
    writePasses(cache, 4);
    HalFile::failWritesFrom = room;
    EXPECT_FALSE(cache.buildBookBin(book_.path, metadata())) << room << " of " << whole << " bytes";
    HalFile::failWritesFrom = -1;
    EXPECT_FALSE(fs::exists(bookBin())) << room << " of " << whole << " bytes";
  }
}

TEST_F(BookBinIntegrityTest, OneWhoseBookCannotBeOpenedIsNotKept) {
  BookMetadataCache cache(cacheDir_);
  writePasses(cache, 4);
  EXPECT_FALSE(cache.buildBookBin(dir_ + "/missing.epub", metadata()));
  EXPECT_FALSE(fs::exists(bookBin()));
}

// One read of the build fails, each in its turn. What it brought is a name, a chapter or a size, and book.bin is used
// as it is on every later open: it is the same as ever, or there is none.
TEST_F(BookBinIntegrityTest, OneMadeWithoutAFailedReadsBytesIsNotKept) {
  BookMetadataCache cache(cacheDir_);
  writePasses(cache, 1500);  // more spine numbers and TOC records than one read of each brings
  ASSERT_TRUE(cache.buildBookBin(book_.path, metadata()));
  const std::string whole = bytes();
  int refused = 0;
  long read = 1;
  for (;; read++) {
    SCOPED_TRACE(read);
    fs::remove(bookBin());
    HalFile::failReadIn = read;
    const bool built = cache.buildBookBin(book_.path, metadata());
    const bool failed = HalFile::failReadIn < 0;
    HalFile::failReadIn = -1;
    if (built) {
      EXPECT_TRUE(bytes() == whole);
    } else {
      refused++;
      EXPECT_FALSE(fs::exists(bookBin()));
    }
    if (!failed) break;  // there are not that many
  }
  std::printf("[ bookbin  ] %ld reads, %d of them needed\n", read - 1, refused);
  EXPECT_GT(refused, 10);
}

// What book.bin is made from: a spine or a TOC the card took half of is a book with chapters missing.
TEST_F(BookBinIntegrityTest, APassTheCardHasNoRoomForFails) {
  {
    BookMetadataCache cache(cacheDir_);
    ASSERT_TRUE(cache.beginWrite());
    ASSERT_TRUE(cache.beginContentOpfPass());
    for (const std::string& href : book_.spineHrefs) cache.createSpineEntry(href);
    HalFile::failWritesFrom = 20;
    EXPECT_FALSE(cache.endContentOpfPass());
    HalFile::failWritesFrom = -1;
  }
  BookMetadataCache cache(cacheDir_);
  ASSERT_TRUE(cache.beginWrite());
  ASSERT_TRUE(cache.beginContentOpfPass());
  for (const std::string& href : book_.spineHrefs) cache.createSpineEntry(href);
  ASSERT_TRUE(cache.endContentOpfPass());
  ASSERT_TRUE(cache.beginTocPass());
  for (const std::string& href : book_.spineHrefs) cache.createTocEntry("Chapter", href, "", 1);
  HalFile::failWritesFrom = 20;
  EXPECT_FALSE(cache.endTocPass());
}

// One bad write in the middle of a pass, with every later one taken: the last flush alone would say all is well.
TEST_F(BookBinIntegrityTest, APassWithOneRefusedWriteFails) {
  BookMetadataCache cache(cacheDir_);
  ASSERT_TRUE(cache.beginWrite());
  ASSERT_TRUE(cache.beginContentOpfPass());
  HalFile::failWritesFrom = 0;
  for (int i = 0; i < 200; i++) cache.createSpineEntry("OEBPS/a/longer/path/to/chapter" + std::to_string(i));
  HalFile::failWritesFrom = -1;
  for (const std::string& href : book_.spineHrefs) cache.createSpineEntry(href);
  EXPECT_FALSE(cache.endContentOpfPass());
}

// One screen shows the description, and the book is open for hours: it stays on the card until it is asked for.
TEST_F(BookBinIntegrityTest, TheDescriptionIsReadWhenItIsAskedFor) {
  const std::string text = std::string(4000, 'd') + "end";
  {
    BookMetadataCache cache(cacheDir_);
    writePasses(cache, 4);
    BookMetadataCache::BookMetadata m = metadata();
    m.description = text;
    m.pageProgression = PageProgression::Rtl;  // the field behind it
    ASSERT_TRUE(cache.buildBookBin(book_.path, m));
  }
  BookMetadataCache cache(cacheDir_);
  EXPECT_EQ(cache.readDescription(), "") << "nothing loaded";
  ASSERT_TRUE(cache.load());
  EXPECT_TRUE(cache.coreMetadata.description.empty());
  EXPECT_EQ(cache.coreMetadata.pageProgression, PageProgression::Rtl);
  EXPECT_EQ(cache.readDescription(), text);
  EXPECT_EQ(cache.getTocEntry(3).title, "Chapter 3") << "the open book's own reads go on where they were";

  std::error_code ec;
  fs::remove(bookBin(), ec);
  if (!ec) {
    EXPECT_EQ(cache.readDescription(), "");
  }
}

}  // namespace
