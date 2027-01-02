// What FileBrowserModel holds on the heap for a folder of many entries. The device is built with
// -fno-exceptions, so a std::vector or std::string that cannot grow aborts and reboots it: a folder
// must cost the browser a bounded amount however many books it holds.
//
// Runs the real model over a real directory tree through the stdio storage shim, with the SD index
// replaced by a fake (FileIndex.h here) that keeps nothing per entry. Every operator new in the
// process is counted, so a test can ask what the model kept and what it needed at its peak. The
// shim lists a whole directory into RAM when it is opened, which the model's own peak is measured
// against: the same listing read by a plain loop.
#include <Arduino.h>
#include <BookDetails.h>
#include <CooperativeAbort.h>
#include <FileBrowserModel.h>
#include <FsHelpers.h>
#include <HalStorage.h>
#include <LibraryBuilder.h>
#include <LibraryFreshness.h>
#include <LibraryOrder.h>
#include <RecentBooksStore.h>
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <new>
#include <set>
#include <string>
#include <vector>

#include "test/shims/HostTempDir.h"

namespace fs = std::filesystem;

// ---- Heap accounting --------------------------------------------------------------------------

namespace heap {
long long live = 0;
long long peak = 0;

void* take(const size_t bytes) {
  auto* block = static_cast<std::max_align_t*>(std::malloc(bytes + sizeof(std::max_align_t)));
  if (block == nullptr) return nullptr;
  *reinterpret_cast<size_t*>(block) = bytes;
  live += static_cast<long long>(bytes);
  if (live > peak) peak = live;
  return block + 1;
}

void give(void* p) {
  if (p == nullptr) return;
  auto* block = static_cast<std::max_align_t*>(p) - 1;
  live -= static_cast<long long>(*reinterpret_cast<size_t*>(block));
  std::free(block);
}

// What was allocated and still held, and the high-water mark, since it was opened.
class Window {
 public:
  Window() : start(live) { peak = live; }
  [[nodiscard]] long long retained() const { return live - start; }
  [[nodiscard]] long long peakAbove() const { return peak - start; }

 private:
  long long start;
};
}  // namespace heap

void* operator new(const size_t bytes) {
  if (void* p = heap::take(bytes)) return p;
  throw std::bad_alloc();
}
void* operator new[](const size_t bytes) {
  if (void* p = heap::take(bytes)) return p;
  throw std::bad_alloc();
}
void* operator new(const size_t bytes, const std::nothrow_t&) noexcept { return heap::take(bytes); }
void* operator new[](const size_t bytes, const std::nothrow_t&) noexcept { return heap::take(bytes); }
void operator delete(void* p) noexcept { heap::give(p); }
void operator delete[](void* p) noexcept { heap::give(p); }
void operator delete(void* p, size_t) noexcept { heap::give(p); }
void operator delete[](void* p, size_t) noexcept { heap::give(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { heap::give(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { heap::give(p); }

// ---- What the model reaches beyond this test ----------------------------------------------------

CrossPointSettings CrossPointSettings::instance;
RecentBooksStore RecentBooksStore::instance;
// The recent-books list a test sets: newest first, each row's seq below the one before. And the most rows any one call
// was asked for, which is what the Library holds of it.
std::vector<RecentBooksStore::Row> g_recents;
size_t g_recentRowsAsked = 0;
void RecentBooksStore::rowsBefore(const uint32_t before, const size_t max, std::vector<Row>& out) {
  g_recentRowsAsked = std::max(g_recentRowsAsked, max);
  size_t added = 0;
  for (const Row& row : g_recents) {
    if (added == max) break;
    if (row.seq >= before) continue;
    out.push_back(row);
    ++added;
  }
}
size_t RecentBooksStore::count() { return g_recents.size(); }

namespace {
// Entries a Books listing compared with the book index.
size_t listedEntryChecks = 0;
}  // namespace

namespace LibraryFreshness {
void checkListedEntry(uint32_t) { ++listedEntryChecks; }
void checkListedBook(const char*, uint32_t) {}
void listingDone() {}
}  // namespace LibraryFreshness

namespace BookDetailsLookup {
bool cached(const std::string&, uint32_t, BookDetails&) { return false; }
}  // namespace BookDetailsLookup

namespace LibraryOrder {
bool sortBySeries(uint16_t*, size_t, BuildArena&, KeyFn, void*) { return false; }
}  // namespace LibraryOrder

// ---- Tests --------------------------------------------------------------------------------------

namespace {

class FileBrowserModelTest : public ::testing::Test {
 protected:
  void SetUp() override {
    const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
    root = (hostTempDir() / ("file_browser_model_" + std::string(info->name()))).generic_string();
    fs::remove_all(root);
    fs::create_directories(root);
    // The card's own folder, .crosspoint, beside what is listed: the searches keep what they find there.
    work = root + "_card";
    fs::remove_all(work);
    fs::create_directories(work);
    before = fs::current_path();
    fs::current_path(work);
    FileIndex::failOpen = false;
    FileIndex::written.clear();
    listedEntryChecks = 0;
  }
  void TearDown() override {
    HalFile::failWritesFrom = -1;
    HalFile::cutListings.clear();
    fs::current_path(before);
    fs::remove_all(root);
    fs::remove_all(work);
    FileIndex::failOpen = false;
    ESP.setFreeHeap(200 * 1024);
    ESP.setMaxAllocHeap(100 * 1024);
  }

  void file(const std::string& rel) const {
    const fs::path path = fs::path(root) / rel;
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << "x";
  }

  // `count` books with names the length a library's run to (40-odd bytes): long enough that each
  // std::string keeps its name in a heap block of its own, as on the device.
  void books(const size_t count) const {
    char name[96];
    for (size_t i = 0; i < count; ++i) {
      snprintf(name, sizeof(name), "Some Author - A Title Of Ordinary Length %04zu.epub", i);
      file(name);
    }
  }

  // Builds the book index of what is under `root`. `says` gives a book's title, author and series by its filename.
  using Says = std::map<std::string, std::string>;
  void buildIndex(const Says& says, const uint16_t maxBooks = library::MAX_BOOKS) const {
    LibraryBuilder::Config config;
    config.root = root;
    config.maxBooks = maxBooks;
    config.resolveAll = true;  // `says` counts, not what an index before gave
    config.isBook = &FileBrowserModel::isBookName;
    config.resolve = [](void* user, const std::string& path, uint32_t, LibraryBuilder::Details& out, BuildArena*) {
      const auto& texts = *static_cast<const Says*>(user);
      const auto text = texts.find(path.substr(path.rfind('/') + 1));
      if (text != texts.end()) out.searchText = text->second;
      return true;
    };
    config.resolveUser = const_cast<Says*>(&says);
    LibraryBuilder builder(std::move(config));
    BuildArena framebuffer(48000);
    while (!builder.finished()) builder.step(&framebuffer);
    ASSERT_EQ(builder.phase(), LibraryBuilder::Phase::Done);
  }

  static std::vector<std::string> rowsOf(FileBrowserModel& model) {
    std::vector<std::string> rows;
    for (size_t i = 0; i < model.entryCount(); ++i) rows.push_back(model.entryName(i));
    return rows;
  }

  // The peak the shim's own listing of `path` costs: what a loop that only reads the directory needs.
  static long long plainListingPeak(const std::string& path) {
    const heap::Window window;
    {
      auto dir = Storage.open(path.c_str());
      char name[500];
      for (auto entry = dir.openNextFile(); entry; entry = dir.openNextFile()) entry.getName(name, sizeof(name));
    }
    return window.peakAbove();
  }

  static size_t searchFiles() {
    size_t count = 0;
    std::error_code none;
    for (const auto& entry : fs::directory_iterator(".crosspoint/search_0", none)) count += entry.is_regular_file();
    return count;
  }

  std::string root;
  std::string work;
  fs::path before;
};

// The bug: a folder over the index threshold was read whole into RAM first -- every name, size and
// date -- and only then handed to the SD index, which listed it again; the RAM copy was kept for as
// long as the folder was open. On the device that is ~92 bytes a book, and at the 513th the name
// vector asked for one 24 KB block: with ~60 KB free, five hundred books rebooted it.
TEST_F(FileBrowserModelTest, AnIndexedFolderKeepsNoNamesInRam) {
  books(400);
  FileBrowserModel model;
  model.setPath(root);

  const heap::Window window;
  model.load();

  ASSERT_TRUE(model.usesIndex());
  EXPECT_EQ(model.entryCount(), 400u);
  // The index object and what it keeps of the path, nothing per entry.
  EXPECT_LT(window.retained(), 2 * 1024);
}

TEST_F(FileBrowserModelTest, AnIndexedFolderIsNeverHeldWholeOnTheWay) {
  books(400);
  const long long listing = plainListingPeak(root);
  FileBrowserModel model;
  model.setPath(root);

  const heap::Window window;
  model.load();

  ASSERT_TRUE(model.usesIndex());
  // At most the threshold's worth of names before the folder turns out to be large: 64 of them are
  // ~6 KB here. All 400 were ~45 KB.
  EXPECT_LT(window.peakAbove() - listing, 12 * 1024);
}

TEST_F(FileBrowserModelTest, ASmallFolderIsListedInRamAndSorted) {
  file("b book 10.epub");
  file("b book 9.epub");
  file("a folder/x.epub");
  file("cover.jpg");  // not a book
  FileBrowserModel model;
  model.setPath(root);
  model.load();

  ASSERT_FALSE(model.usesIndex());
  ASSERT_EQ(model.entryCount(), 3u);
  EXPECT_EQ(model.entryName(0), "a folder/");  // folders first
  EXPECT_EQ(model.entryName(1), "b book 9.epub");
  EXPECT_EQ(model.entryName(2), "b book 10.epub");

  model.setSort(CrossPointSettings::SORT_BY_NAME, CrossPointSettings::SORT_DESCENDING);
  model.resort();
  EXPECT_EQ(model.entryName(0), "a folder/");
  EXPECT_EQ(model.entryName(1), "b book 10.epub");
  EXPECT_EQ(model.entryName(2), "b book 9.epub");
  EXPECT_EQ(model.findEntry("b book 9.epub"), 2u);
}

// A folder left -- the browser on the activity stack, or the Library switching tabs -- gives back
// what its listing took, capacity included.
TEST_F(FileBrowserModelTest, ClearGivesTheListingBack) {
  books(40);
  {
    // Once first, so the folder string load() keeps for the next one is not counted below.
    FileBrowserModel first;
    first.setPath(root);
    first.load();
  }
  FileBrowserModel model;
  model.setPath(root);

  const heap::Window window;
  model.load();
  ASSERT_EQ(model.entryCount(), 40u);
  model.clear();

  EXPECT_EQ(window.retained(), 0);
}

// Re-sorting moves the names into their new order rather than copying the listing, which held
// every name twice at once.
TEST_F(FileBrowserModelTest, ResortDoesNotCopyTheNames) {
  books(60);
  FileBrowserModel model;
  model.setPath(root);
  model.load();
  ASSERT_FALSE(model.usesIndex());
  ASSERT_EQ(model.entryName(0), "Some Author - A Title Of Ordinary Length 0000.epub");

  model.setSort(CrossPointSettings::SORT_BY_NAME, CrossPointSettings::SORT_DESCENDING);
  const heap::Window window;
  model.resort();

  // The sort's index of rows, nothing per name.
  EXPECT_LT(window.peakAbove(), static_cast<long long>(60 * sizeof(size_t) + 256));
  EXPECT_EQ(window.retained(), 0);
  EXPECT_EQ(model.entryName(0), "Some Author - A Title Of Ordinary Length 0059.epub");
  EXPECT_EQ(model.entryName(59), "Some Author - A Title Of Ordinary Length 0000.epub");
}

// A shuffled order -- cycles of every length -- with each row's size still its own book's.
TEST_F(FileBrowserModelTest, ResortKeepsEachNameWithItsSize) {
  char name[32];
  for (int i = 0; i < 50; ++i) {
    snprintf(name, sizeof(name), "book %02d.epub", i);
    std::ofstream(fs::path(root) / name, std::ios::binary) << std::string((i * 37) % 50 + 1, 'x');
  }
  FileBrowserModel model;
  model.setPath(root);
  model.setSort(CrossPointSettings::SORT_BY_SIZE, CrossPointSettings::SORT_ASCENDING);
  model.load();
  ASSERT_EQ(model.entryCount(), 50u);

  for (size_t row = 0; row < 50; ++row) {
    EXPECT_EQ(model.entrySize(row), row + 1);
    const int book = std::stoi(model.entryName(row).substr(5, 2));
    EXPECT_EQ(static_cast<size_t>((book * 37) % 50 + 1), model.entrySize(row)) << model.entryName(row);
  }
}

// The index could not be built (an SD write error): the folder is listed from RAM, all of it when
// the heap has room.
TEST_F(FileBrowserModelTest, WithoutTheIndexAFolderIsListedInRam) {
  books(300);
  FileIndex::failOpen = true;
  FileBrowserModel model;
  model.setPath(root);
  model.load();

  ASSERT_FALSE(model.usesIndex());
  ASSERT_EQ(model.entryCount(), 300u);
  EXPECT_EQ(model.entryName(0), "Some Author - A Title Of Ordinary Length 0000.epub");
  EXPECT_EQ(model.entryName(299), "Some Author - A Title Of Ordinary Length 0299.epub");
  EXPECT_FALSE(model.cutOffAt().has_value());
}

// ... and as much of it as the heap has room for when it has not, rather than aborting.
TEST_F(FileBrowserModelTest, WithoutTheIndexALowHeapShortensTheList) {
  books(300);
  FileIndex::failOpen = true;
  ESP.setFreeHeap(40 * 1024);
  FileBrowserModel model;
  model.setPath(root);
  model.load();

  ASSERT_FALSE(model.usesIndex());
  EXPECT_GT(model.entryCount(), 0u);
  EXPECT_LT(model.entryCount(), 300u);
  // Still sorted, whatever was left out.
  for (size_t i = 1; i < model.entryCount(); ++i) EXPECT_LT(model.entryName(i - 1), model.entryName(i));
  EXPECT_EQ(model.cutOffAt(), model.entryCount());

  // A search looks through the rows there are, so one that is among them can as well be among the rest.
  model.setFilter("0000");
  ASSERT_EQ(model.entryCount(), 1u);
  EXPECT_EQ(model.cutOffAt(), 1u);
}

TEST_F(FileBrowserModelTest, AFolderListedWholeIsNotCutOffForTheOneBefore) {
  books(300);
  file("small/one.epub");
  FileIndex::failOpen = true;
  ESP.setFreeHeap(40 * 1024);
  FileBrowserModel model;
  model.setPath(root);
  model.load();
  ASSERT_TRUE(model.cutOffAt().has_value());

  model.setPath(root + "/small");
  model.load();
  EXPECT_FALSE(model.cutOffAt().has_value());
}

TEST_F(FileBrowserModelTest, WithoutTheIndexAFragmentedHeapShortensTheList) {
  books(300);
  FileIndex::failOpen = true;
  ESP.setMaxAllocHeap(4 * 1024);  // the names' vector is one block
  FileBrowserModel model;
  model.setPath(root);
  model.load();

  EXPECT_GT(model.entryCount(), 0u);
  EXPECT_LT(model.entryCount(), 4 * 1024 / sizeof(std::string));
}

TEST_F(FileBrowserModelTest, WithoutTheIndexAHeapBelowTheFloorListsNothing) {
  books(300);
  FileIndex::failOpen = true;
  ESP.setFreeHeap(8 * 1024);
  FileBrowserModel model;
  model.setPath(root);
  model.load();

  EXPECT_EQ(model.entryCount(), 0u);
  EXPECT_EQ(model.cutOffAt(), 0u);
}

// It listed 1,024 at most, held in memory: a vector that grew to 4 KB by doubling, without a look at the heap.
TEST_F(FileBrowserModelTest, ASearchInAFolderListsEveryMatch) {
  books(1100);
  file("zz other.epub");
  FileIndex::failOpen = true;  // listed from RAM: the fake index reads the folder for every row
  ESP.setFreeHeap(400 * 1024);
  ESP.setMaxAllocHeap(300 * 1024);
  FileBrowserModel model;
  model.setPath(root);
  model.load();
  ASSERT_EQ(model.entryCount(), 1101u);
  std::vector<std::string> names;
  for (size_t i = 0; i < 1100; ++i) names.push_back(model.entryName(i));

  const heap::Window window;
  model.setFilter("ordinary");
  EXPECT_LT(window.peakAbove(), 4 * 1024) << "the names are read one by one, and the rows are not held";

  ASSERT_EQ(model.entryCount(), 1100u);
  EXPECT_FALSE(model.cutOffAt().has_value());
  for (size_t i = 0; i < 1100; ++i) ASSERT_EQ(model.entryName(i), names[i]);
  EXPECT_EQ(model.findEntry(names[1034]), 1034u);
  EXPECT_EQ(model.entrySize(1099), 1u);

  model.setFilter("");
  EXPECT_EQ(model.entryCount(), 1101u);
  EXPECT_EQ(searchFiles(), 0u);
}

// A full card: as many matches as it took, and the header says that there are more.
TEST_F(FileBrowserModelTest, ASearchInAFolderSaysWhenTheCardTookNoMore) {
  books(300);
  FileIndex::failOpen = true;
  FileBrowserModel model;
  model.setPath(root);
  model.load();
  ASSERT_EQ(model.entryCount(), 300u);

  HalFile::failWritesFrom = 0;
  model.setFilter("ordinary");
  EXPECT_EQ(model.entryCount(), FoundRows::kHeld);
  EXPECT_EQ(model.cutOffAt(), FoundRows::kHeld);
  EXPECT_FALSE(model.entryName(FoundRows::kHeld - 1).empty());

  HalFile::failWritesFrom = -1;
  model.setFilter("");
  model.setFilter("ordinary");
  EXPECT_EQ(model.entryCount(), 300u);
  EXPECT_FALSE(model.cutOffAt().has_value());
}

// The filter matches either case in Greek and Cyrillic as in Latin, and a Greek query need not
// carry the name's accents.
TEST_F(FileBrowserModelTest, TheFilterIgnoresCaseInEveryScript) {
  file("Οδύσσεια.epub");
  file("ΙΛΙΑΔΑ.epub");
  file("Война и мир.epub");
  file("ПРЕСТУПЛЕНИЕ И НАКАЗАНИЕ.epub");
  file("The Hobbit.epub");
  FileBrowserModel model;
  model.setPath(root);
  model.load();
  ASSERT_EQ(model.entryCount(), 5u);

  const auto found = [&model](const std::string& query) {
    model.setFilter(query);
    std::vector<std::string> names;
    for (size_t i = 0; i < model.entryCount(); ++i) names.push_back(model.entryName(i));
    return names;
  };
  EXPECT_EQ(found("ΟΔΥΣΣ"), std::vector<std::string>{"Οδύσσεια.epub"});
  EXPECT_EQ(found("οδυσσεια"), std::vector<std::string>{"Οδύσσεια.epub"});  // no tonos typed
  EXPECT_EQ(found("ιλιάδα"), std::vector<std::string>{"ΙΛΙΑΔΑ.epub"});
  EXPECT_EQ(found("ВОЙНА"), std::vector<std::string>{"Война и мир.epub"});
  EXPECT_EQ(found("наказание"), std::vector<std::string>{"ПРЕСТУПЛЕНИЕ И НАКАЗАНИЕ.epub"});
  // ASCII as it always was.
  EXPECT_EQ(found("HOBBIT"), std::vector<std::string>{"The Hobbit.epub"});
  EXPECT_EQ(found("hob"), std::vector<std::string>{"The Hobbit.epub"});
  EXPECT_TRUE(found("hobbits").empty());
}

TEST_F(FileBrowserModelTest, SearchingEverywhereIgnoresCaseInEveryScript) {
  file("Ομηρος/Οδύσσεια.epub");
  file("Толстой/ВОЙНА И МИР.epub");
  file("other.epub");
  FileBrowserModel model;
  model.setPath(root);

  model.searchEverywhere("ΟΔΥΣΣΕΙΑ");
  ASSERT_EQ(model.entryCount(), 1u);
  EXPECT_EQ(model.entryName(0), "Ομηρος/Οδύσσεια.epub");

  model.searchEverywhere("война");
  ASSERT_EQ(model.entryCount(), 1u);
  EXPECT_EQ(model.entryName(0), "Толстой/ВОЙНА И МИР.epub");
}

TEST_F(FileBrowserModelTest, SearchingEverywhereFindsBooksInFoldersBelow) {
  file("match one.epub");
  file("A/match two.epub");
  file("A/B/C/match three.epub");
  file("A/other.epub");
  file(".hidden/match hidden.epub");
  FileBrowserModel model;
  model.setPath(root);
  model.searchEverywhere("MATCH");

  ASSERT_TRUE(model.isDeepSearch());
  EXPECT_FALSE(model.cutOffAt().has_value());
  ASSERT_EQ(model.entryCount(), 3u);
  std::vector<std::string> found;
  for (size_t i = 0; i < model.entryCount(); ++i) found.push_back(model.entryName(i));
  std::sort(found.begin(), found.end());
  EXPECT_EQ(found[0], "A/B/C/match three.epub");
  EXPECT_EQ(found[1], "A/match two.epub");
  EXPECT_EQ(found[2], "match one.epub");
}

// A card-wide search queued every folder it had still to visit, a path apiece: started above a
// library of a thousand author folders, that queue alone ran the heap out before a single folder
// below was read. Depth first, it holds one open folder per level.
TEST_F(FileBrowserModelTest, SearchingEverywhereHoldsOneFolderPerLevel) {
  char name[96];
  for (int i = 0; i < 600; ++i) {
    snprintf(name, sizeof(name), "An Author Called Somebody %03d/no match %03d.epub", i, i);
    file(name);
  }
  file("An Author Called Somebody 599/the one.epub");
  const long long listing = plainListingPeak(root);
  FileBrowserModel model;
  model.setPath(root);

  const heap::Window window;
  model.searchEverywhere("the one");

  ASSERT_EQ(model.entryCount(), 1u);
  EXPECT_EQ(model.entryName(0), "An Author Called Somebody 599/the one.epub");
  // 600 queued paths were ~70 KB.
  EXPECT_LT(window.peakAbove() - listing, 8 * 1024);
}

// A subfolder opened by path is searched for in its parent from the first entry: 27 ms apiece, 40 s
// in a folder of 1,800. The entry the listing hands out already is that folder.
TEST_F(FileBrowserModelTest, CountingBooksOpensOnlyTheFolderAskedAboutByPath) {
  file("A/one.epub");
  file("A/B/two.epub");
  file("C/three.epub");
  file("C/cover.jpg");
  HalFile::folderOpens = 0;

  EXPECT_EQ(FileBrowserModel::countBooksBelow(root), 3);

  EXPECT_EQ(HalFile::folderOpens, 1u);
}

// The rows are counted again on a later pass, so a tap need not wait for the walk.
TEST_F(FileBrowserModelTest, ATapStopsTheCountOfAFolderUntilItIsAskedForAgain) {
  file("A/one.epub");
  CooperativeAbort::setTapAbortPredicate([] { return true; });
  EXPECT_LT(FileBrowserModel::countBooksBelow(root), 0);
  CooperativeAbort::setTapAbortPredicate(nullptr);
  EXPECT_EQ(FileBrowserModel::countBooksBelow(root), 1);
}

// A listing is not made again by itself: a folder it did not look into for a tap would stay in the list, empty.
TEST_F(FileBrowserModelTest, ATapDoesNotLeaveAnEmptyFolderInTheList) {
  file("Books/one.epub");
  file("Empty/notes.xyz");
  CooperativeAbort::setTapAbortPredicate([] { return true; });
  FileBrowserModel model(FileBrowserModel::Mode::Books);
  model.setPath(root);
  model.load();
  CooperativeAbort::setTapAbortPredicate(nullptr);
  ASSERT_EQ(model.entryCount(), 1u);
}

TEST_F(FileBrowserModelTest, SearchingEverywhereOpensOnlyTheFolderAskedAboutByPath) {
  file("A/match one.epub");
  file("A/B/match two.epub");
  file("C/match three.epub");
  FileBrowserModel model;
  model.setPath(root);
  HalFile::folderOpens = 0;

  model.searchEverywhere("match");

  EXPECT_EQ(model.entryCount(), 3u);
  EXPECT_EQ(HalFile::folderOpens, 1u);
}

// A folder listed through an index once is read by the index alone the next time: counting it first
// read every entry again, and looked inside every subfolder again (0.2 s and 4.7 s for 300 books and
// 300 author folders on an X3).
TEST_F(FileBrowserModelTest, AnIndexedFolderIsNotCountedAgain) {
  books(80);
  FileBrowserModel model;
  model.setPath(root);
  model.load();
  ASSERT_TRUE(model.usesIndex());

  HalFile::folderOpens = 0;
  listedEntryChecks = 0;
  model.load();

  ASSERT_TRUE(model.usesIndex());
  EXPECT_EQ(model.entryCount(), 80u);
  EXPECT_EQ(HalFile::folderOpens, 1u);  // the index's own scan, not a count before it
  // What the count used to compare with the book index, the index's scan compares now.
  EXPECT_EQ(listedEntryChecks, 80u);
}

// A folder with no index is read only until it turns out large; the index's build reads it whole.
TEST_F(FileBrowserModelTest, AFolderWithoutAnIndexIsReadOnlyToTheThreshold) {
  books(300);
  FileBrowserModel model;
  model.setPath(root);
  listedEntryChecks = 0;
  model.load();

  ASSERT_TRUE(model.usesIndex());
  EXPECT_EQ(model.entryCount(), 300u);
  EXPECT_EQ(listedEntryChecks, 64u + 300u);  // INDEX_THRESHOLD, then the index's own read
}

// The index may take a folder it checked this session on trust only under the same stamp: the
// card's contents and whether hidden entries are listed, which the filters' answers depend on.
TEST_F(FileBrowserModelTest, TheIndexIsTrustedOnlyUnderTheFilterRulesItWasCheckedBy) {
  books(80);
  FileBrowserModel model;
  model.setPath(root);
  model.load();
  ASSERT_TRUE(FileIndex::lastStamp.known);
  const uint32_t shown = FileIndex::lastStamp.value;

  SETTINGS.showHiddenFiles = !SETTINGS.showHiddenFiles;
  model.load();
  SETTINGS.showHiddenFiles = !SETTINGS.showHiddenFiles;
  EXPECT_NE(FileIndex::lastStamp.value, shown);

  model.load();
  EXPECT_EQ(FileIndex::lastStamp.value, shown);
}

// A folder of covers and a few books has an index in All files and none in Books: each view keeps
// its own, so neither visit makes the other rebuild, and Books still lists it from RAM.
TEST_F(FileBrowserModelTest, EachViewOfAFolderKeepsItsOwnIndex) {
  books(10);
  for (int i = 0; i < 70; ++i) file("cover " + std::to_string(i) + ".jpg");
  FileBrowserModel allFiles(FileBrowserModel::Mode::AllFiles);
  allFiles.setPath(root);
  allFiles.load();
  ASSERT_TRUE(allFiles.usesIndex());

  FileBrowserModel books(FileBrowserModel::Mode::Books);
  books.setPath(root);
  books.load();

  EXPECT_FALSE(books.usesIndex());
  EXPECT_EQ(books.entryCount(), 10u);
}

// The Library's busy indicator (#1123): a load says so once, and only when a folder's index is about to be built.
TEST_F(FileBrowserModelTest, ALoadThatBuildsAnIndexSaysSoOnce) {
  books(80);
  FileBrowserModel model;
  model.setPath(root);
  int notices = 0;
  model.setSlowLoadNotice([](void* count) { ++*static_cast<int*>(count); }, &notices);

  model.load();
  EXPECT_EQ(notices, 1);

  model.load();  // the index is there now
  EXPECT_EQ(notices, 1);
}

TEST_F(FileBrowserModelTest, ASmallFolderLoadsWithoutANotice) {
  books(10);
  FileBrowserModel model;
  model.setPath(root);
  int notices = 0;
  model.setSlowLoadNotice([](void* count) { ++*static_cast<int*>(count); }, &notices);

  model.load();

  EXPECT_FALSE(model.usesIndex());
  EXPECT_EQ(notices, 0);
}

// Eight folders down, as far as the folder counts and the book index look.
TEST_F(FileBrowserModelTest, SearchingEverywhereLooksEightFoldersDown) {
  file("1/2/3/4/5/6/7/8/match eight.epub");
  file("1/2/3/4/5/6/7/8/9/match nine.epub");
  FileBrowserModel model;
  model.setPath(root);
  model.searchEverywhere("match");

  ASSERT_EQ(model.entryCount(), 1u);
  EXPECT_EQ(model.entryName(0), "1/2/3/4/5/6/7/8/match eight.epub");
  EXPECT_TRUE(model.cutOffAt().has_value()) << "a folder was left out";
}

// A walk that a card error ends looks like one that has reached the end of the folder: the list then stood there as all
// there is.
TEST_F(FileBrowserModelTest, ASearchThatCouldNotReadAFolderSaysSo) {
  file("A/match one.epub");
  file("B/match two.epub");
  FileBrowserModel model;
  model.setPath(root);
  model.searchEverywhere("match");
  ASSERT_EQ(model.entryCount(), 2u);
  ASSERT_FALSE(model.cutOffAt().has_value());

  HalFile::cutListings[root + "/A"] = 0;
  model.searchEverywhere("match");
  ASSERT_EQ(model.entryCount(), 1u) << "the folders that can be read are searched all the same";
  EXPECT_EQ(model.entryName(0), "B/match two.epub");
  EXPECT_TRUE(model.cutOffAt().has_value());

  HalFile::cutListings.clear();
  model.searchEverywhere("match");
  EXPECT_FALSE(model.cutOffAt().has_value()) << "of the search before";
}

TEST_F(FileBrowserModelTest, AFolderTheCardDidNotReadToItsEndSaysSo) {
  for (const char* name : {"a.epub", "b.epub", "c.epub"}) file(name);
  HalFile::cutListings[root] = 2;
  FileBrowserModel model;
  model.setPath(root);
  model.load();
  ASSERT_EQ(model.entryCount(), 2u);
  EXPECT_TRUE(model.cutOffAt().has_value());

  HalFile::cutListings.clear();
  model.load();
  ASSERT_EQ(model.entryCount(), 3u);
  EXPECT_FALSE(model.cutOffAt().has_value());
}

// The number is kept for the folder's card until the library changes: one from a walk that broke off stood there for
// good.
TEST_F(FileBrowserModelTest, ACountThatBrokeOffIsNotRemembered) {
  file("Author/one.epub");
  file("Author/Series/two.epub");
  file("Author/Series/three.epub");
  FileBrowserModel model;
  model.setPath(root);
  HalFile::cutListings[root + "/Author/Series"] = 1;
  EXPECT_EQ(model.countBooksBelow(root + "/Author"), 2);
  HalFile::cutListings.clear();
  EXPECT_EQ(model.countBooksBelow(root + "/Author"), 3);
}

// The results are the paths the search found: a book deleted or moved from them stayed in the list, and opening its row
// opened nothing.
TEST_F(FileBrowserModelTest, AResultThatWasDeletedLeavesTheList) {
  file("A/match one.epub");
  file("B/match two.epub");
  FileBrowserModel model;
  model.setPath(root);
  model.searchEverywhere("match");
  ASSERT_EQ(model.entryCount(), 2u);
  const std::string gone = model.entryFullPath(0);
  const std::string stays = model.entryFullPath(1);

  model.resultMoved(gone, "");

  ASSERT_EQ(model.entryCount(), 1u);
  EXPECT_EQ(model.entryFullPath(0), stays);
  model.resultMoved(gone, "");  // not in the list any more
  EXPECT_EQ(model.entryCount(), 1u);
}

TEST_F(FileBrowserModelTest, AResultThatWasMovedIsListedWhereItIsNow) {
  file("A/match one.epub");
  file("B/match two.epub");
  FileBrowserModel model;
  model.setPath(root);
  model.searchEverywhere("match");
  ASSERT_EQ(model.entryCount(), 2u);
  const std::string from = model.entryFullPath(0);
  // As the screen makes it. The row's name is a path below the searched folder, and was put behind the new one whole.
  const std::string to = FsHelpers::pathInFolder(root + "/Read", from);
  EXPECT_EQ(to, root + "/Read/" + from.substr(from.rfind('/') + 1));

  model.resultMoved(from, to);

  ASSERT_EQ(model.entryCount(), 2u);
  EXPECT_EQ(model.entryFullPath(0), to);
  EXPECT_EQ(model.resultFolder(0), root + "/Read");
}

// The search was run in a folder: a book moved out of it is not among what the search finds there.
TEST_F(FileBrowserModelTest, AResultMovedOutOfTheSearchedFolderLeavesTheList) {
  file("A/match one.epub");
  file("AB/other.epub");
  FileBrowserModel model;
  model.setPath(root + "/A");
  model.searchEverywhere("match");
  ASSERT_EQ(model.entryCount(), 1u);

  model.resultMoved(root + "/A/match one.epub", root + "/AB/match one.epub");

  EXPECT_EQ(model.entryCount(), 0u);
}

// It ended at the 64th match, held as 64 strings.
TEST_F(FileBrowserModelTest, SearchingEverywhereListsEveryMatch) {
  char name[96];
  for (int i = 0; i < 400; ++i) {
    snprintf(name, sizeof(name), "Some Author %02d/match, a title of ordinary length %03d.epub", i % 20, i);
    file(name);
  }
  file("folder 99/other.epub");
  const long long listing = plainListingPeak(root + "/Some Author 00");
  FileBrowserModel model;
  model.setPath(root);

  {
    const heap::Window window;
    model.searchEverywhere("match");
    EXPECT_LT(window.peakAbove() - 2 * listing, 6 * 1024) << "one folder a level, and no path";
  }

  ASSERT_EQ(model.entryCount(), 400u);
  EXPECT_FALSE(model.cutOffAt().has_value());
  std::set<std::string> found;
  for (size_t i = 0; i < 400; ++i) {
    found.insert(model.entryName(i));
    ASSERT_TRUE(fs::exists(model.entryFullPath(i))) << i;
  }
  EXPECT_EQ(found.size(), 400u);
  EXPECT_EQ(model.findEntry(model.entryName(333)), 333u);

  // A book moved, and one deleted, far down the list.
  const std::string moved = model.entryFullPath(350);
  const std::string after = model.entryName(351);
  model.resultMoved(moved, root + "/Read/moved.epub");
  EXPECT_EQ(model.entryName(350), "Read/moved.epub");
  model.resultMoved(root + "/Read/moved.epub", "");
  EXPECT_EQ(model.entryCount(), 399u);
  EXPECT_EQ(model.entryName(350), after);

  model.clearSearch();
  EXPECT_FALSE(model.isDeepSearch());
  EXPECT_EQ(searchFiles(), 0u);
}

TEST_F(FileBrowserModelTest, SearchingEverywhereSaysWhenTheCardTookNoMore) {
  char name[96];
  for (int i = 0; i < 300; ++i) {
    snprintf(name, sizeof(name), "folder %02d/match, a title of ordinary length %03d.epub", i % 10, i);
    file(name);
  }
  FileBrowserModel model;
  model.setPath(root);

  HalFile::failWritesFrom = 6000;
  model.searchEverywhere("match");
  EXPECT_GT(model.entryCount(), 64u);
  EXPECT_LT(model.entryCount(), 300u);
  EXPECT_EQ(model.cutOffAt(), model.entryCount());
  EXPECT_FALSE(model.resultsLost());
  for (size_t i = 0; i < model.entryCount(); ++i) ASSERT_TRUE(fs::exists(model.entryFullPath(i))) << i;

  HalFile::failWritesFrom = 0;
  model.searchEverywhere("match");
  EXPECT_EQ(model.entryCount(), 0u);
  EXPECT_TRUE(model.resultsLost());

  model.searchEverywhere("nothing of that name");
  EXPECT_EQ(model.entryCount(), 0u);
  EXPECT_FALSE(model.resultsLost()) << "there is nothing, and nothing was lost";
}

// The walk takes half a minute on a card of two thousand books: Back ends it, and what it has found is listed.
TEST_F(FileBrowserModelTest, SearchingEverywhereIsStoppedWhenAsked) {
  char name[64];
  for (int i = 0; i < 40; ++i) {
    snprintf(name, sizeof(name), "folder %02d/match %02d.epub", i, i);
    file(name);
  }
  FileBrowserModel model;
  model.setPath(root);
  int asked = 0;
  EXPECT_TRUE(model.searchEverywhere("match", [](void* count) { return ++*static_cast<int*>(count) > 50; }, &asked));
  const size_t found = model.entryCount();
  EXPECT_GT(found, 0u);
  EXPECT_LT(found, 40u);
  EXPECT_EQ(model.cutOffAt(), found);
  EXPECT_FALSE(model.entryName(found - 1).empty());

  EXPECT_FALSE(model.searchEverywhere("match", [](void*) { return false; }, nullptr));
  EXPECT_EQ(model.entryCount(), 40u);
  EXPECT_FALSE(model.cutOffAt().has_value());
}

// "Move to folder" opens a browser over the one that lists the results, and a search may be run there too.
TEST_F(FileBrowserModelTest, ASearchInTheFolderPickerLeavesTheResultsBelowAlone) {
  char name[64];
  for (int i = 0; i < 200; ++i) {
    snprintf(name, sizeof(name), "folder %03d/match %03d.epub", i, i);
    file(name);
  }
  FileIndex::failOpen = true;
  FileBrowserModel library;
  library.setPath(root);
  library.load();
  library.setFilter("folder");
  ASSERT_EQ(library.entryCount(), 200u);
  const std::string first = library.entryName(0);
  const std::string last = library.entryName(199);
  {
    FileBrowserModel picker(FileBrowserModel::Mode::PickFolder);
    picker.setPath(root);
    picker.load();
    picker.setFilter("folder 1");
    EXPECT_EQ(picker.entryCount(), 100u);
    picker.clear();
  }
  EXPECT_EQ(library.entryCount(), 200u);
  EXPECT_EQ(library.entryName(0), first);
  EXPECT_EQ(library.entryName(199), last);
}

// A book is found by its title or author where its filename tells neither, and its row says what it is.
TEST_F(FileBrowserModelTest, SearchingEverywhereFindsBooksByTitleAndAuthor) {
  file("classics/pg1342.epub");
  file("classics/pg768.epub");
  file("letters/Austen, Jane - Letters.epub");
  buildIndex({{"pg1342.epub", "Pride and Prejudice\nJane Austen"},
              {"pg768.epub", "Wuthering Heights\nEmily Brontë"},
              {"Austen, Jane - Letters.epub", "Letters\nJane Austen"}});
  FileBrowserModel model;
  model.setPath(root);
  model.load();
  model.searchEverywhere("austen");
  EXPECT_EQ(rowsOf(model), (std::vector<std::string>{"classics/pg1342.epub", "letters/Austen, Jane - Letters.epub"}))
      << "each book once";
  EXPECT_EQ(model.foundAs(0), "Pride and Prejudice \u00b7 Jane Austen");
  EXPECT_EQ(model.foundAs(1), "") << "its name says it";
  EXPECT_EQ(model.entryFullPath(0), root + "/classics/pg1342.epub");
  EXPECT_EQ(model.findEntry("classics/pg1342.epub"), 0u);
  EXPECT_EQ(model.findEntry("letters/Austen, Jane - Letters.epub"), 1u);
  EXPECT_EQ(model.findEntry("nowhere.epub"), 2u);
  EXPECT_FALSE(model.cutOffAt().has_value());

  model.searchEverywhere("bronte heights");
  EXPECT_EQ(rowsOf(model), (std::vector<std::string>{"classics/pg768.epub"}));
  model.clearSearch();
  EXPECT_EQ(searchFiles(), 0u);
  EXPECT_FALSE(model.index().isOpen());
}

TEST_F(FileBrowserModelTest, ASearchByTitleStaysBelowTheFolderItWasRunIn) {
  file("a/one.epub");
  file("ab/two.epub");
  file("a/deep/three.epub");
  buildIndex({{"one.epub", "Match"}, {"two.epub", "Match"}, {"three.epub", "Match"}});
  FileBrowserModel model;
  model.setPath(root + "/a");
  model.load();
  model.searchEverywhere("match");
  const auto rows = rowsOf(model);
  EXPECT_EQ(std::set<std::string>(rows.begin(), rows.end()), (std::set<std::string>{"one.epub", "deep/three.epub"}));
}

// The index may be older than the card.
TEST_F(FileBrowserModelTest, ABookDeletedSinceTheIndexWasBuiltIsNotFound) {
  file("a/one.epub");
  file("a/two.epub");
  buildIndex({{"one.epub", "Match"}, {"two.epub", "Match"}});
  fs::remove(fs::path(root) / "a/one.epub");
  FileBrowserModel model;
  model.setPath(root);
  model.load();
  model.searchEverywhere("match");
  EXPECT_EQ(rowsOf(model), (std::vector<std::string>{"a/two.epub"}));
}

// The Library builds a stale index again while the results show, and they take what it has then.
TEST_F(FileBrowserModelTest, ASearchTakesUpAnIndexBuiltWhileItShows) {
  file("a/one.epub");
  file("a/a match by name.epub");
  FileBrowserModel model;
  model.setPath(root);
  model.load();
  model.searchEverywhere("match");
  EXPECT_EQ(rowsOf(model), (std::vector<std::string>{"a/a match by name.epub"})) << "there is no index yet";
  EXPECT_TRUE(model.searchesIndex());
  model.releaseIndex();
  buildIndex({{"one.epub", "Match"}});
  model.refreshSearch();
  EXPECT_EQ(rowsOf(model), (std::vector<std::string>{"a/one.epub", "a/a match by name.epub"}));
  model.refreshSearch();
  EXPECT_EQ(model.entryCount(), 2u);

  model.clearSearch();
  model.setFilter("match");
  EXPECT_EQ(model.entryCount(), 0u) << "neither book is in this folder itself";
  model.setPath(root + "/a");
  model.load();
  EXPECT_FALSE(model.searchesIndex());
  model.setFilter("match");
  EXPECT_EQ(model.entryCount(), 2u);

  // The same for a search in the folder, which has nothing to do for an index that finds no other books here.
  model.releaseIndex();
  file("a/two.epub");
  file("b/three.epub");
  model.load();
  buildIndex({{"one.epub", "Match"}, {"three.epub", "Match"}});
  model.refreshSearch();
  EXPECT_EQ(rowsOf(model), (std::vector<std::string>{"a match by name.epub", "one.epub"}));
  model.releaseIndex();
  buildIndex({{"one.epub", "Match"}, {"two.epub", "Match"}, {"three.epub", "Match"}});
  model.refreshSearch();
  EXPECT_EQ(rowsOf(model), (std::vector<std::string>{"a match by name.epub", "one.epub", "two.epub"}));
  model.releaseIndex();
  buildIndex({});
  model.refreshSearch();
  EXPECT_EQ(rowsOf(model), (std::vector<std::string>{"a match by name.epub"}));
}

// A folder's rows keep their order, whichever way each was found, across more of them than are compared at a time.
TEST_F(FileBrowserModelTest, ASearchInAFolderFindsBooksByTitleInTheFoldersOrder) {
  Says says;
  char name[64];
  for (int i = 0; i < 300; ++i) {
    snprintf(name, sizeof(name), i % 50 == 7 ? "b%03d match.epub" : "b%03d.epub", i);
    file(name);
    if (i % 3 == 0) says[name] = "Match " + std::to_string(i);
  }
  file("match folder/b001.epub");
  file("match folder/other.epub");
  says["other.epub"] = "Match in another folder";
  buildIndex(says);
  for (const bool indexed : {false, true}) {
    FileIndex::failOpen = !indexed;
    FileBrowserModel model;
    model.setPath(root);
    model.load();
    model.setFilter("match");
    std::vector<std::string> expected = {"match folder/"};
    for (int i = 0; i < 300; ++i) {
      const bool byName = i % 50 == 7;
      snprintf(name, sizeof(name), byName ? "b%03d match.epub" : "b%03d.epub", i);
      if (byName || i % 3 == 0) expected.emplace_back(name);
    }
    auto rows = rowsOf(model);
    if (indexed) {  // the fake index keeps the order the host's folder has
      std::sort(rows.begin(), rows.end());
      std::sort(expected.begin(), expected.end());
    }
    EXPECT_EQ(rows, expected) << "indexed " << indexed;
    model.setFilter("");
    EXPECT_EQ(model.entryCount(), 301u);
    EXPECT_FALSE(model.index().isOpen());
  }
}

// All files and the pickers list files, not books.
// A folder is opened as its path is written in a book's record or a download setting, which need not be the card's own
// spelling. The index has that one.
TEST_F(FileBrowserModelTest, ASearchByTitleTakesAFolderInAnyCase) {
  Says says;
  says["pg1342.epub"] = "Pride and Prejudice";
  file("Shelf/pg1342.epub");
  file("Shelf/pg11.epub");
  buildIndex(says);
  fs::rename(root + "/Shelf", root + "/shelf");
  fs::create_directory_symlink(root + "/shelf", root + "/Shelf");  // the card has one folder under both names

  FileBrowserModel model;
  model.setPath(root + "/shelf");
  model.load();
  model.setFilter("prejudice");
  EXPECT_EQ(rowsOf(model), std::vector<std::string>{"pg1342.epub"});

  ASSERT_FALSE(model.searchEverywhere("prejudice"));
  EXPECT_EQ(rowsOf(model), std::vector<std::string>{"pg1342.epub"});
}

TEST_F(FileBrowserModelTest, OnlyTheLibrarySearchesByTitle) {
  file("one.epub");
  buildIndex({{"one.epub", "Match"}});
  FileBrowserModel model(FileBrowserModel::Mode::AllFiles);
  model.setPath(root);
  model.load();
  model.setFilter("match");
  EXPECT_EQ(model.entryCount(), 0u);
  model.setFilter("");
  model.searchEverywhere("match");
  EXPECT_EQ(model.entryCount(), 0u);
  EXPECT_FALSE(model.searchesIndex());
}

TEST_F(FileBrowserModelTest, ABookFoundByTitleIsFollowedWhenItMovesAndGoesWhenItIsDeleted) {
  file("a/one.epub");
  file("a/two.epub");
  buildIndex({{"one.epub", "Match one\nSomebody"}, {"two.epub", "Match two\nSomebody"}});
  FileBrowserModel model;
  model.setPath(root);
  model.load();
  model.searchEverywhere("match");
  ASSERT_EQ(model.entryCount(), 2u);
  const size_t one = model.findEntry("a/one.epub");
  model.resultMoved(root + "/a/one.epub", root + "/done/one.epub");
  EXPECT_EQ(model.entryName(one), "done/one.epub");
  EXPECT_EQ(model.foundAs(one), "Match one \u00b7 Somebody");
  model.resultMoved(root + "/a/two.epub", "");
  EXPECT_EQ(rowsOf(model), (std::vector<std::string>{"done/one.epub"}));
}

// More books than the index holds: one it left out may match.
TEST_F(FileBrowserModelTest, ASearchSaysWhenTheIndexLeftBooksOut) {
  for (int i = 0; i < 5; ++i) file("a/b" + std::to_string(i) + ".epub");
  Says says;
  for (int i = 0; i < 5; ++i) says["b" + std::to_string(i) + ".epub"] = "Match";
  buildIndex(says, /*maxBooks=*/3);
  FileBrowserModel model;
  model.setPath(root);
  model.load();
  model.searchEverywhere("match");
  EXPECT_EQ(model.entryCount(), 3u);
  EXPECT_EQ(model.cutOffAt(), 3u);
  model.clearSearch();
  model.setPath(root + "/a");
  model.load();
  EXPECT_FALSE(model.cutOffAt().has_value());
  model.setFilter("match");
  EXPECT_EQ(model.cutOffAt(), 3u);
}

TEST_F(FileBrowserModelTest, ASearchByTitleIsStoppedWhenAsked) {
  Says says;
  for (int i = 0; i < 20; ++i) {
    const std::string name = "b" + std::to_string(i) + ".epub";
    file("a/" + name);
    says[name] = "Match";
  }
  file("a/match by name.epub");
  buildIndex(says);
  FileBrowserModel model;
  model.setPath(root);
  model.load();
  int asked = 0;
  EXPECT_TRUE(model.searchEverywhere("match", [](void* count) { return ++*static_cast<int*>(count) > 5; }, &asked));
  EXPECT_EQ(model.entryCount(), 5u);
  EXPECT_EQ(model.cutOffAt(), 5u);
}

// New and Authors list the books of the index, and that holds no more than library::MAX_BOOKS of them.
TEST_F(FileBrowserModelTest, NewAndAuthorsSayWhenTheIndexLeftBooksOut) {
  const auto writeIndex = [](const uint8_t flags) {
    library::Header header{};
    std::memcpy(header.magic, library::MAGIC, sizeof(header.magic));
    header.version = library::VERSION;
    header.flags = flags;
    header.bookCount = 2;
    header.authorCount = 1;
    header.recordsOff = header.newOff = header.authorBooksOff = header.blobOff = sizeof(header);
    header.authorsOff = sizeof(header) + header.bookCount * sizeof(library::BookRecord);
    const library::AuthorRecord author{.hash = 1, .nameOff = 0, .firstBook = 0, .count = 1};
    fs::create_directories(library::DIR);
    std::ofstream out(library::INDEX_PATH, std::ios::binary);
    out.write(reinterpret_cast<const char*>(&header), sizeof(header));
    out << std::string(header.bookCount * sizeof(library::BookRecord), '\0');
    out.write(reinterpret_cast<const char*>(&author), sizeof(author));
  };
  for (const auto mode : {FileBrowserModel::Mode::Added, FileBrowserModel::Mode::Authors}) {
    FileBrowserModel model(mode);
    writeIndex(0);
    model.load();
    EXPECT_TRUE(model.index().isOpen());
    EXPECT_FALSE(model.cutOffAt().has_value());
    const bool authors = mode == FileBrowserModel::Mode::Authors;
    if (authors) {
      ASSERT_TRUE(model.openAuthor(0));
      EXPECT_FALSE(model.cutOffAt().has_value());
      model.closeAuthor();
    }

    model.releaseIndex();
    writeIndex(library::FLAG_PARTIAL);
    model.load();
    EXPECT_EQ(model.cutOffAt(), 2u);
    if (authors) {
      ASSERT_TRUE(model.openAuthor(0));
      ASSERT_EQ(model.entryCount(), 1u);
      EXPECT_EQ(model.cutOffAt(), 1u) << "one of the books left out may be this author's";
      model.closeAuthor();
      EXPECT_EQ(model.cutOffAt(), 2u);
    }
    model.releaseIndex();
  }
}

TEST_F(FileBrowserModelTest, NormalFolderCardErrorReportsResultsLostInsteadOfEmpty) {
  FileBrowserModel model;
  model.setPath(root);
  model.load();
  EXPECT_EQ(model.entryCount(), 0u);
  EXPECT_FALSE(model.resultsLost()) << "a genuinely empty folder lost nothing";

  HalFile::cutListings[root] = 0;
  model.load();
  EXPECT_EQ(model.entryCount(), 0u);
  EXPECT_TRUE(model.resultsLost()) << "an unreadable empty folder must report an SD card error";
  HalFile::cutListings.clear();
}

TEST_F(FileBrowserModelTest, MacOsMetadataStaysHiddenEvenWhenShowHiddenFilesIsOn) {
  file("Novel.epub");
  file("._Novel.epub");
  file(".DS_Store");
  file(".Trashes/Deleted.epub");
  file("firmware.bin");
  file("._firmware.bin");
  file(".secret/Inside.epub");

  const uint8_t prev = SETTINGS.showHiddenFiles;
  SETTINGS.showHiddenFiles = 1;

  FileBrowserModel books(FileBrowserModel::Mode::Books);
  books.setPath(root);
  books.load();
  EXPECT_NE(books.findEntry("Novel.epub"), books.entryCount());
  EXPECT_NE(books.findEntry(".secret/"), books.entryCount());
  EXPECT_EQ(books.findEntry("._Novel.epub"), books.entryCount());
  EXPECT_EQ(books.findEntry(".DS_Store"), books.entryCount());
  EXPECT_EQ(books.findEntry(".Trashes/"), books.entryCount());

  FileBrowserModel fw(FileBrowserModel::Mode::PickFirmware);
  fw.setPath(root);
  fw.load();
  EXPECT_NE(fw.findEntry("firmware.bin"), fw.entryCount());
  EXPECT_EQ(fw.findEntry("._firmware.bin"), fw.entryCount());

  SETTINGS.showHiddenFiles = prev;
}

}  // namespace

// Recents are streamed from recent-books.bin a window at a time: rows read as they are reached, forwards or back, and a
// name found, while no call asks for more than one window of a hundred books.
TEST(FileBrowserModelRecents, AreStreamedAWindowAtATime) {
  g_recents.clear();
  for (uint32_t i = 0; i < 100; ++i) g_recents.push_back({"/books/b" + std::to_string(i) + ".epub", 100 - i});
  g_recentRowsAsked = 0;
  FileBrowserModel model(FileBrowserModel::Mode::Recents);
  model.load();
  ASSERT_EQ(100u, model.entryCount());
  EXPECT_EQ("books/b0.epub", model.entryName(0));
  EXPECT_EQ("books/b17.epub", model.entryName(17));
  EXPECT_EQ("books/b99.epub", model.entryName(99));
  EXPECT_EQ("books/b3.epub", model.entryName(3)) << "back to the first window";
  EXPECT_EQ("/books/b42.epub", model.entryFullPath(42));
  EXPECT_EQ(64u, model.findEntry("books/b64.epub"));
  EXPECT_EQ(100u, model.findEntry("books/none.epub"));
  EXPECT_EQ("", model.entryName(100));
  EXPECT_LE(g_recentRowsAsked, 16u);
  g_recents.clear();
}
