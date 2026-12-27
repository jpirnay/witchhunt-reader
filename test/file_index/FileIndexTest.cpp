// The SD folder index, built for real over the stdio storage shim: the order it lists a folder in,
// whichever way the build sorted it -- the whole folder as one run in RAM, or runs merged on the card.
#include <FileIndex.h>
#include <HalStorage.h>
#include <NaturalSort.h>
#include <esp_heap_caps.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

bool notHidden(const char* name, bool /*isDir*/, HalFile& /*entry*/) { return name[0] != '.'; }

// Counts what it is asked: a folder read through it shows here.
int countedAsks = 0;
bool countedNotHidden(const char* name, bool isDir, HalFile& entry) {
  ++countedAsks;
  return notHidden(name, isDir, entry);
}

// Leaves "Late.epub" out the first time it is asked, as if the book arrived between the index's scan
// and its build.
int lateAsked = 0;
bool lateArrival(const char* name, bool isDir, HalFile& entry) {
  if (strcmp(name, "Late.epub") == 0 && lateAsked++ == 0) return false;
  return notHidden(name, isDir, entry);
}

struct Item {
  std::string name;
  bool isDir;
  size_t size;
};

class FileIndexTest : public ::testing::Test {
 protected:
  void SetUp() override {
    const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
    work_ = fs::temp_directory_path() / ("file_index_" + std::to_string(getpid()) + "_" + info->name());
    fs::remove_all(work_);
    fs::create_directories(work_ / "books");
    saved_ = fs::current_path();
    fs::current_path(work_);  // the index and its scratch files go to ./fileindex (FILE_INDEX_DIR)
    folder_ = (work_ / "books").generic_string();
  }
  void TearDown() override {
    HalFile::cutListings.clear();
    fs::current_path(saved_);
    fs::remove_all(work_);
  }

  // The folder's entries, written in a shuffled order. Names cross the sort key's 27 bytes on a
  // shared prefix, so their order there is settled by the full names; numbers make natural order
  // differ from byte order.
  void populate(const size_t books, const size_t folders) {
    for (size_t i = 0; i < books; ++i) {
      items_.push_back({"A Series Whose Name Runs Past The Sort Key - Volume " + std::to_string(i + 1) + ".epub", false,
                        1 + (i * 7919) % 97});
    }
    for (size_t i = 0; i < books / 3; ++i) {
      items_.push_back({"Author " + std::to_string(i * 13 % 101) + " - Title " + std::to_string(i) + ".epub", false,
                        1 + (i * 31) % 97});
    }
    for (size_t i = 0; i < folders; ++i) items_.push_back({"Folder " + std::to_string(i + 1), true, 0});
    std::vector<Item> order = items_;
    std::shuffle(order.begin(), order.end(), std::mt19937(1234));
    for (const Item& item : order) {
      if (item.isDir) {
        fs::create_directories(work_ / "books" / item.name);
      } else {
        std::ofstream(work_ / "books" / item.name, std::ios::binary) << std::string(item.size, 'x');
      }
    }
  }

  // Several series whose names agree past the sort key within a series and not across them: tied
  // groups no larger than the build's chunk, each ordered on its own.
  void populateSeries(const size_t series, const size_t volumes) {
    static const char* const kSeries[] = {"Alpha", "Bravo", "Charlie", "Delta", "Echo", "Foxtrot"};
    for (size_t s = 0; s < series; ++s) {
      for (size_t v = 0; v < volumes; ++v) {
        items_.push_back({std::string("Series ") + kSeries[s] + " Whose Name Is Long Enough - Volume " +
                              std::to_string(v + 1) + ".epub",
                          false, 1 + (s * 31 + v * 7) % 53});
      }
    }
    std::vector<Item> order = items_;
    std::shuffle(order.begin(), order.end(), std::mt19937(99));
    for (const Item& item : order) {
      std::ofstream(work_ / "books" / item.name, std::ios::binary) << std::string(item.size, 'x');
    }
  }

  // What the index should show: folders first, each section by `less`.
  template <typename Less>
  std::vector<std::string> expected(Less less) const {
    std::vector<Item> sorted = items_;
    std::stable_sort(sorted.begin(), sorted.end(), [&less](const Item& a, const Item& b) {
      if (a.isDir != b.isDir) return a.isDir;
      return less(a, b);
    });
    std::vector<std::string> out;
    for (const Item& item : sorted) out.push_back(item.name + (item.isDir ? "/" : ""));
    return out;
  }

  static bool byName(const Item& a, const Item& b) {
    return FsHelpers::naturalCompare(a.name.c_str(), b.name.c_str()) < 0;
  }
  static bool bySize(const Item& a, const Item& b) {
    if (a.size != b.size) return a.size < b.size;
    return byName(a, b);
  }

  // Every row of a freshly built index, in the order it shows them.
  std::vector<std::string> rows(const FileIndex::SortMode mode) {
    fs::remove_all(work_ / "fileindex");
    FileIndex index;
    EXPECT_TRUE(index.open(folder_.c_str(), mode, &notHidden, 0));
    std::vector<std::string> out;
    FileIndex::Entry entry{};
    for (size_t row = 0; row < index.totalCount(); ++row) {
      EXPECT_TRUE(index.entryAt(row, false, entry)) << row;
      out.push_back(std::string(entry.name) + (entry.isDir ? "/" : ""));
    }
    return out;
  }

  // The bytes of the folder's Books index, built afresh.
  std::string builtIndexBytes(const FileIndex::SortMode mode) {
    fs::remove_all(work_ / "fileindex");
    {
      FileIndex index;
      EXPECT_TRUE(index.open(folder_.c_str(), mode, &notHidden, 0));
    }
    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(work_ / "fileindex")) files.push_back(entry.path());
    EXPECT_EQ(files.size(), 1u) << "the index alone, no scratch file left";
    if (files.empty()) return {};
    std::ifstream in(files[0], std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
  }

  fs::path work_;
  fs::path saved_;
  std::string folder_;
  std::vector<Item> items_;
};

}  // namespace

// Room for every key: the folder is sorted as one run, and nothing is merged on the card.
TEST_F(FileIndexTest, AFolderSortedInOneRunListsInNaturalOrder) {
  populate(240, 12);
  EXPECT_EQ(rows(FileIndex::SortMode::Name), expected(&byName));
  EXPECT_EQ(rows(FileIndex::SortMode::Size), expected(&bySize));
}

// Room for half the keys: two runs, one merge pass.
TEST_F(FileIndexTest, AFolderSortedInHalvesListsInTheSameOrder) {
  populate(240, 12);  // 332 entries: 10.6 KB of keys, 5.3 KB a half
  const HostLargestFreeBlock block(6 * 1024);
  EXPECT_EQ(rows(FileIndex::SortMode::Name), expected(&byName));
  EXPECT_EQ(rows(FileIndex::SortMode::Size), expected(&bySize));
}

// No room beyond the build's own 2 KB chunk: runs of 64, merged pass by pass on the card.
TEST_F(FileIndexTest, AFolderSortedInChunksListsInTheSameOrder) {
  populate(240, 12);
  const HostLargestFreeBlock block(1024);
  EXPECT_EQ(rows(FileIndex::SortMode::Name), expected(&byName));
  EXPECT_EQ(rows(FileIndex::SortMode::Size), expected(&bySize));
}

// Any buffer beyond the chunk would leave the rest of the screen less than the 24 KB floor: the
// build does without, though the largest block would hold the whole folder's keys.
TEST_F(FileIndexTest, AHeapNearItsFloorGetsTheSameOrderFromChunks) {
  populate(240, 12);
  const HostFreeHeap free(25 * 1024);  // the smallest buffer tried, 83 keys, is 2.6 KB
  EXPECT_EQ(rows(FileIndex::SortMode::Name), expected(&byName));
}

// Groups of 2 to 64 tied names are ordered in the chunk, by their full names, between two runs of
// other entries' offsets.
TEST_F(FileIndexTest, SmallGroupsOfTiedNamesListInNaturalOrder) {
  populateSeries(5, 30);
  EXPECT_EQ(rows(FileIndex::SortMode::Name), expected(&byName));
  EXPECT_EQ(rows(FileIndex::SortMode::Size), expected(&bySize));
  const HostLargestFreeBlock block(1024);
  EXPECT_EQ(rows(FileIndex::SortMode::Name), expected(&byName));
}

// Held in RAM, sorted in runs on the card, or in chunks with tied names ordered from the card: one
// and the same file.
TEST_F(FileIndexTest, EveryWayOfBuildingWritesTheSameIndex) {
  populate(240, 12);
  for (const FileIndex::SortMode mode : {FileIndex::SortMode::Name, FileIndex::SortMode::Size}) {
    const std::string held = builtIndexBytes(mode);
    ASSERT_FALSE(held.empty());
    {
      const HostLargestFreeBlock block(6 * 1024);
      EXPECT_EQ(builtIndexBytes(mode), held);
    }
    {
      const HostLargestFreeBlock block(1024);
      EXPECT_EQ(builtIndexBytes(mode), held);
    }
  }
}

// Held in RAM, a folder's records and its table reach the card in a few calls, however many entries
// it has: they went out two calls an entry, and the offsets one call each.
TEST_F(FileIndexTest, AFolderHeldInRamIsWrittenInAFewCalls) {
  populate(240, 12);
  fs::remove_all(work_ / "fileindex");
  FileIndex index;
  const size_t before = HalFile::writes;
  ASSERT_TRUE(index.open(folder_.c_str(), FileIndex::SortMode::Name, &notHidden, 0));
  EXPECT_LT(HalFile::writes - before, 10u);
  EXPECT_EQ(index.totalCount(), 332u);
}

// Room for the keys, not for the records: those go out through a window a few sectors at a time, and
// the table in batches. Two writes an entry for the records and one for its offset would be 450.
TEST_F(FileIndexTest, RecordsWithNoRoomInRamGoOutAFewSectorsAtATime) {
  populateSeries(5, 30);  // 150 entries: 4.8 KB of keys, some 10 KB of records
  const HostFreeHeap free(30 * 1024);
  fs::remove_all(work_ / "fileindex");
  FileIndex index;
  const size_t before = HalFile::writes;
  ASSERT_TRUE(index.open(folder_.c_str(), FileIndex::SortMode::Name, &notHidden, 0));
  EXPECT_LT(HalFile::writes - before, 30u);
  EXPECT_EQ(index.totalCount(), 150u);
}

// Held in RAM at the size the scan counted, the build meets one entry more: what it held goes to
// the card, and the folder is sorted there instead.
TEST_F(FileIndexTest, AnEntryArrivingDuringTheBuildIsListedToo) {
  populate(240, 12);
  items_.push_back({"Late.epub", false, 5});
  std::ofstream(work_ / "books" / "Late.epub", std::ios::binary) << std::string(5, 'x');
  fs::remove_all(work_ / "fileindex");
  lateAsked = 0;
  FileIndex index;
  ASSERT_TRUE(index.open(folder_.c_str(), FileIndex::SortMode::Name, &lateArrival, 0));
  EXPECT_EQ(lateAsked, 2);
  std::vector<std::string> listed;
  FileIndex::Entry entry{};
  for (size_t row = 0; row < index.totalCount(); ++row) {
    ASSERT_TRUE(index.entryAt(row, false, entry)) << row;
    listed.push_back(std::string(entry.name) + (entry.isDir ? "/" : ""));
  }
  EXPECT_EQ(listed, expected(&byName));
}

// A build removes only what it made or replaces: each remove searches the index folder on the card.
TEST_F(FileIndexTest, AFirstBuildInRamRemovesNothing) {
  populate(240, 12);
  fs::remove_all(work_ / "fileindex");
  FileIndex index;
  const size_t before = HalStorage::removes;
  ASSERT_TRUE(index.open(folder_.c_str(), FileIndex::SortMode::Name, &notHidden, 0));
  EXPECT_EQ(HalStorage::removes - before, 0u);
}

TEST_F(FileIndexTest, ARebuildRemovesTheIndexItReplaces) {
  populate(240, 12);
  fs::remove_all(work_ / "fileindex");
  {
    FileIndex index;
    ASSERT_TRUE(index.open(folder_.c_str(), FileIndex::SortMode::Name, &notHidden, 0));
  }
  std::ofstream(work_ / "books" / "Late.epub", std::ios::binary) << "x";
  FileIndex index;
  const size_t before = HalStorage::removes;
  ASSERT_TRUE(index.open(folder_.c_str(), FileIndex::SortMode::Name, &notHidden, 0));
  EXPECT_EQ(HalStorage::removes - before, 1u);
  EXPECT_EQ(index.totalCount(), 333u);
}

TEST_F(FileIndexTest, ABuildOnTheCardRemovesItsRunFiles) {
  populate(240, 12);
  const HostLargestFreeBlock block(1024);
  fs::remove_all(work_ / "fileindex");
  FileIndex index;
  const size_t before = HalStorage::removes;
  ASSERT_TRUE(index.open(folder_.c_str(), FileIndex::SortMode::Name, &notHidden, 0));
  // runs.a and runs.b, and the large tied group's two files once it is ordered.
  EXPECT_EQ(HalStorage::removes - before, 4u);
  size_t files = 0;
  for (const auto& entry : fs::directory_iterator(work_ / "fileindex")) files += entry.is_regular_file() ? 1 : 0;
  EXPECT_EQ(files, 1u);
}

// An index this session built or found current is opened again, at the same stamp, without its
// folder being read: the stamp says nothing on the card changed since.
TEST_F(FileIndexTest, AnIndexCheckedAtTheSameStampIsOpenedWithoutReadingTheFolder) {
  populate(90, 3);
  const FileIndex::SessionStamp stamp{true, 7};
  {
    FileIndex index;
    ASSERT_TRUE(index.open(folder_.c_str(), FileIndex::SortMode::Name, &countedNotHidden, 0, {}, stamp));
  }
  countedAsks = 0;
  FileIndex index;
  ASSERT_TRUE(index.open(folder_.c_str(), FileIndex::SortMode::Name, &countedNotHidden, 0, {}, stamp));
  EXPECT_EQ(countedAsks, 0);
  EXPECT_EQ(index.totalCount(), 123u);
}

// Another stamp (the card changed, or the rules did): the folder is read, and what changed is listed.
TEST_F(FileIndexTest, AnotherStampReadsTheFolderAgain) {
  populate(90, 3);
  {
    FileIndex index;
    ASSERT_TRUE(index.open(folder_.c_str(), FileIndex::SortMode::Name, &countedNotHidden, 0, {}, {true, 7}));
  }
  std::ofstream(work_ / "books" / "Late.epub", std::ios::binary) << "x";
  countedAsks = 0;
  FileIndex index;
  ASSERT_TRUE(index.open(folder_.c_str(), FileIndex::SortMode::Name, &countedNotHidden, 0, {}, {true, 8}));
  EXPECT_EQ(countedAsks, 2 * 124);  // the scan and the rebuild
  EXPECT_EQ(index.totalCount(), 124u);
}

TEST_F(FileIndexTest, WithoutAStampTheFolderIsReadEachTime) {
  populate(90, 3);
  {
    FileIndex index;
    ASSERT_TRUE(index.open(folder_.c_str(), FileIndex::SortMode::Name, &countedNotHidden, 0, {}, {true, 7}));
  }
  countedAsks = 0;
  FileIndex index;
  ASSERT_TRUE(index.open(folder_.c_str(), FileIndex::SortMode::Name, &countedNotHidden, 0));
  EXPECT_EQ(countedAsks, 123);
}

// A listing the card breaks off looks like one that is done. An index made from it was kept, and shown as the whole
// folder until something in the folder changed; one that was right was given up for it.
TEST_F(FileIndexTest, AFolderNotReadToItsEndGivesNoIndex) {
  populate(90, 3);
  HalFile::cutListings[folder_] = 100;
  {
    FileIndex index;
    EXPECT_FALSE(index.open(folder_.c_str(), FileIndex::SortMode::Name, &countedNotHidden, 0));
  }
  HalFile::cutListings.clear();
  {
    FileIndex index;
    ASSERT_TRUE(index.open(folder_.c_str(), FileIndex::SortMode::Name, &countedNotHidden, 0));
    EXPECT_EQ(index.totalCount(), 123u);
  }
  HalFile::cutListings[folder_] = 100;
  {
    FileIndex index;
    EXPECT_FALSE(index.open(folder_.c_str(), FileIndex::SortMode::Name, &countedNotHidden, 0));
  }
  HalFile::cutListings.clear();
  countedAsks = 0;
  FileIndex index;
  ASSERT_TRUE(index.open(folder_.c_str(), FileIndex::SortMode::Name, &countedNotHidden, 0));
  EXPECT_EQ(countedAsks, 123) << "the index of the whole folder is still there";
}

// Broken off in the build's own read, after the check has seen all of the folder.
TEST_F(FileIndexTest, ABuildThatDoesNotReadTheFolderToItsEndFails) {
  populate(90, 3);
  HalFile::cutListings[folder_] = 1000;  // not yet
  FileIndex index;
  countedAsks = 0;
  EXPECT_FALSE(index.open(
      folder_.c_str(), FileIndex::SortMode::Name,
      [](const char* name, const bool isDir, HalFile& entry) {
        if (countedAsks >= 123) HalFile::cutListings.begin()->second = 100;
        return countedNotHidden(name, isDir, entry);
      },
      0));
}

// The memory is of an index file, not of a folder: one gone since is built again, and another sort
// mode is not taken for the one checked.
TEST_F(FileIndexTest, AnIndexGoneSinceItsCheckIsBuiltAgain) {
  populate(90, 3);
  const FileIndex::SessionStamp stamp{true, 7};
  {
    FileIndex index;
    ASSERT_TRUE(index.open(folder_.c_str(), FileIndex::SortMode::Name, &countedNotHidden, 0, {}, stamp));
  }
  fs::remove_all(work_ / "fileindex");
  countedAsks = 0;
  {
    FileIndex index;
    ASSERT_TRUE(index.open(folder_.c_str(), FileIndex::SortMode::Name, &countedNotHidden, 0, {}, stamp));
    EXPECT_EQ(countedAsks, 2 * 123);
    EXPECT_EQ(index.totalCount(), 123u);
  }
  countedAsks = 0;
  FileIndex bySize;
  ASSERT_TRUE(bySize.open(folder_.c_str(), FileIndex::SortMode::Size, &countedNotHidden, 0, {}, stamp));
  EXPECT_EQ(countedAsks, 2 * 123);
}

TEST_F(FileIndexTest, EachFilterKeepsItsOwnIndexFile) {
  populate(10, 2);
  EXPECT_FALSE(FileIndex::existsFor(folder_.c_str(), 0));

  FileIndex books;
  ASSERT_TRUE(books.open(folder_.c_str(), FileIndex::SortMode::Name, &notHidden, 0));
  EXPECT_TRUE(FileIndex::existsFor(folder_.c_str(), 0));
  EXPECT_FALSE(FileIndex::existsFor(folder_.c_str(), 1));

  FileIndex allFiles;
  ASSERT_TRUE(allFiles.open(folder_.c_str(), FileIndex::SortMode::Name, &notHidden, 1));
  EXPECT_TRUE(FileIndex::existsFor(folder_.c_str(), 0));
  EXPECT_TRUE(FileIndex::existsFor(folder_.c_str(), 1));
}
