// The chapter each spine item belongs to, as book.bin records it: the first TOC entry that names the item, else the
// chapter of the item before it. The build looks the entries up for a window of spine items at a time, so what it holds
// does not grow with the book. It kept two bytes a spine item in blocks the heap could refuse only by a restart, which
// is why a text ends at 8,000 spine items (TextBook.cpp).

#include <HalStorage.h>
#include <esp_heap_caps.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "AllocationRefusal.h"
#include "BookMetadataCache.h"
#include "TxtRange.h"

namespace fs = std::filesystem;

namespace {

constexpr uint32_t kSpineBytes = 100;
constexpr int kNoSpine = -1;  // an entry whose link leads nowhere

class BookBinChapterTest : public testing::Test {
 protected:
  void SetUp() override {
    dir_ = (fs::temp_directory_path() / ("book_bin_chapter_" + std::to_string(getpid()))).string();
    fs::remove_all(dir_);
    fs::create_directories(dir_);
  }
  void TearDown() override {
    std::error_code ec;
    fs::remove_all(dir_, ec);
  }

  // A text's spine item: it needs no archive, so a book of any length is quick to make.
  static std::string href(const int spine) {
    txt_source::Range range{};
    range.begin = static_cast<uint32_t>(spine) * kSpineBytes;
    range.end = range.begin + kSpineBytes;
    return txt_source::hrefOf("txt", range);
  }

  // `toc` names the spine item of each entry. The heap is as the stubs report it by default, or, with `largestBlock`,
  // one that refuses every larger block.
  bool build(const int spines, const std::vector<int>& toc, const size_t largestBlock = 0) {
    BookMetadataCache cache(dir_);
    EXPECT_TRUE(cache.beginWrite());
    EXPECT_TRUE(cache.beginContentOpfPass());
    for (int i = 0; i < spines; i++) cache.createSpineEntry(href(i));
    EXPECT_TRUE(cache.endContentOpfPass());
    EXPECT_TRUE(cache.beginTocPass());
    for (size_t i = 0; i < toc.size(); i++) {
      cache.createTocEntry("Chapter", toc[i] == kNoSpine ? "nowhere.html" : href(toc[i]), "", 1);
    }
    EXPECT_TRUE(cache.endTocPass());
    EXPECT_TRUE(cache.endWrite());

    BookMetadataCache::BookMetadata metadata;
    metadata.title = "A Text";
    std::unique_ptr<HostLargestFreeBlock> largest;
    std::unique_ptr<AllocationRefusal> refusal;
    if (largestBlock > 0) {
      largest = std::make_unique<HostLargestFreeBlock>(largestBlock);
      refusal = std::make_unique<AllocationRefusal>(largestBlock + 1);
    }
    const size_t live = heapLiveBytes();
    resetHeapPeak();
    const bool built = cache.buildBookBin(dir_ + "/book.txt", metadata, nullptr, BookFormat::Txt);
    heapPeak_ = heapPeakBytes() - live;
    return built;
  }

  void expectChapters(const int spines, const std::vector<int>& toc, const char* what) const {
    std::vector<int> expected(static_cast<size_t>(spines), -1);
    int named = 0;
    for (size_t i = 0; i < toc.size(); i++) {
      if (toc[i] == kNoSpine || expected[toc[i]] != -1) continue;
      expected[toc[i]] = static_cast<int>(i);
      named++;
    }
    for (int i = 1; i < spines; i++) {
      if (expected[i] == -1) expected[i] = expected[i - 1];
    }
    BookMetadataCache cache(dir_);
    ASSERT_TRUE(cache.load()) << what;
    ASSERT_EQ(cache.getSpineCount(), spines) << what;
    for (int i = 0; i < spines; i++) {
      ASSERT_EQ(cache.getSpineEntry(i).tocIndex, expected[i]) << what << ", spine item " << i;
    }
    EXPECT_EQ(cache.isTocReliable(), named * 4 >= spines) << what << ", " << named << " spine items named";
  }

  std::string dir_;
  size_t heapPeak_ = 0;
};

TEST_F(BookBinChapterTest, EachSpineItemHasItsFirstTocEntryWhateverTheirOrder) {
  constexpr int kSpines = 5000;
  std::mt19937 rng(161);

  std::vector<int> inOrder;
  for (int i = 0; i < kSpines; i++) inOrder.push_back(i);
  const std::vector<int> reversed(inOrder.rbegin(), inOrder.rend());
  // Several entries in one item, items no entry names, entries that lead nowhere, in no order.
  std::vector<int> mixed;
  std::uniform_int_distribution<int> any(0, kSpines - 1);
  for (int i = 0; i < 6000; i++) mixed.push_back(i % 7 == 0 ? kNoSpine : any(rng));
  // One in five, so the TOC names too little to be relied on, and none in the first items.
  std::vector<int> sparse;
  for (int i = 4; i < kSpines; i += 5) sparse.push_back(i);

  const std::pair<const char*, const std::vector<int>*> tocs[] = {
      {"in order", &inOrder}, {"reversed", &reversed}, {"mixed", &mixed}, {"sparse", &sparse}};
  for (const auto& [name, toc] : tocs) {
    ASSERT_TRUE(build(kSpines, *toc)) << name;
    expectChapters(kSpines, *toc, name);
    // The smallest heap this build is known to have met has far larger blocks than this one.
    ASSERT_TRUE(build(kSpines, *toc, 1024)) << name << ", 1 KB blocks";
    expectChapters(kSpines, *toc, name);
  }
}

// Spine items in one window, at its edges and one past it.
TEST_F(BookBinChapterTest, ABookOfAnyLengthHasItsChapters) {
  for (const int spines : {1, 2, 1023, 1024, 1025, 2048, 2049}) {
    std::vector<int> toc;
    for (int i = spines - 1; i >= 0; i--) toc.push_back(i);
    ASSERT_TRUE(build(spines, toc)) << spines;
    BookMetadataCache cache(dir_);
    ASSERT_TRUE(cache.load()) << spines;
    for (int i = 0; i < spines; i++) ASSERT_EQ(cache.getSpineEntry(i).tocIndex, spines - 1 - i) << spines << ", " << i;
  }
}

TEST_F(BookBinChapterTest, TheHeapItTakesDoesNotGrowWithTheBook) {
  const auto peakFor = [this](const int spines) {
    std::vector<int> toc;
    for (int i = 0; i < spines; i++) toc.push_back(i);
    EXPECT_TRUE(build(spines, toc)) << spines;
    return heapPeak_;
  };
  const size_t shorter = peakFor(2000);
  const size_t longer = peakFor(20000);
  std::printf("[ chapters ] heap peak: %zu B for 2,000 spine items, %zu B for 20,000\n", shorter, longer);
  EXPECT_LE(longer, shorter + 256);
}

}  // namespace
