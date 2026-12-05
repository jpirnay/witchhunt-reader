// BookMetadataCache::createTocEntry: a TOC title as book.bin stores it, which is what the chapter list, the status
// bar's chapter title, search results, the sleep screen and the KOSync screens draw.

#include <HalStorage.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <string>
#include <vector>

#include "BigSpineBook.h"
#include "BookMetadataCache.h"

namespace fs = std::filesystem;

namespace {

const std::string SHY = "\xC2\xAD";  // U+00AD SOFT HYPHEN

class TocTitleTest : public testing::Test {
 protected:
  void SetUp() override {
    dir_ = (fs::temp_directory_path() / ("toc_title_" + std::to_string(getpid()))).string();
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

  // book.bin as Epub::load builds it, with one TOC entry per title, the i-th on the i-th spine item; then the titles
  // load() reads back.
  std::vector<std::string> storedTitles(const std::vector<std::string>& titles) {
    {
      BookMetadataCache cache(cacheDir_);
      EXPECT_TRUE(cache.beginWrite());
      EXPECT_TRUE(cache.beginContentOpfPass());
      for (const std::string& href : book_.spineHrefs) cache.createSpineEntry(href);
      EXPECT_TRUE(cache.endContentOpfPass());
      EXPECT_TRUE(cache.beginTocPass());
      for (size_t i = 0; i < titles.size(); i++) {
        cache.createTocEntry(titles[i], book_.spineHrefs[i % book_.spineHrefs.size()], /*anchor=*/"", /*level=*/1);
      }
      EXPECT_TRUE(cache.endTocPass());
      EXPECT_TRUE(cache.endWrite());
      EXPECT_TRUE(cache.buildBookBin(book_.path, {}));
    }
    std::vector<std::string> out;
    BookMetadataCache loaded(cacheDir_);
    if (!loaded.load()) {
      ADD_FAILURE() << "book.bin did not load";
      return out;
    }
    for (int i = 0; i < loaded.getTocCount(); i++) out.push_back(loaded.getTocEntry(i).title);
    return out;
  }

  std::string dir_;
  std::string cacheDir_;
  big_spine_book::Book book_;
};

// Books pre-hyphenated by a tool carry U+00AD in the nav document's labels too, and the UI fonts draw it as a hyphen:
// "Ca-pí-tu-lo 1" in the chapter list.
TEST_F(TocTitleTest, ATitleIsStoredWithoutSoftHyphens) {
  const std::vector<std::string> got = storedTitles({
      // Leading, inner and trailing; "í" is C3 AD, whose AD byte is not a soft hyphen.
      SHY + "Ca" + SHY + "p\xC3\xADtu" + SHY + "lo 1" + SHY,
      "Un" + SHY + SHY + "ter",  // two in a row
      SHY,                       // nothing but a soft hyphen
      "Plain title",
  });
  ASSERT_EQ(got.size(), 4u);
  EXPECT_EQ(got[0], "Cap\xC3\xADtulo 1");
  EXPECT_EQ(got[1], "Unter");
  EXPECT_EQ(got[2], "");
  EXPECT_EQ(got[3], "Plain title");
}

}  // namespace
