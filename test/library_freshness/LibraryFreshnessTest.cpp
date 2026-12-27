// A card changed in a computer's card reader, where the firmware did not see it: the Books tab finds
// out while it lists a folder, and New and Authors then build the index again
// (docs/design/library-index.md, "When it rebuilds"). The real listing, index and comparison over a
// real directory tree; only the SD folder index is the fake file_browser_model uses.
#include <BookDetails.h>
#include <BuildArena.h>
#include <CooperativeAbort.h>
#include <FileBrowserModel.h>
#include <HalStorage.h>
#include <LibraryBuilder.h>
#include <LibraryFreshness.h>
#include <LibraryOrder.h>
#include <RecentBooksStore.h>
#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

// ---- What the model reaches beyond this test ----------------------------------------------------

CrossPointSettings CrossPointSettings::instance;
RecentBooksStore RecentBooksStore::instance;
void RecentBooksStore::rowsBefore(uint32_t, size_t, std::vector<Row>&) {}
size_t RecentBooksStore::count() { return 0; }

namespace BookDetailsLookup {
bool cached(const std::string&, uint32_t, BookDetails&) { return false; }
}  // namespace BookDetailsLookup

namespace CooperativeAbort {
bool shouldAbortLongTask() { return false; }
}  // namespace CooperativeAbort

namespace LibraryOrder {
bool sortBySeries(uint16_t*, size_t, BuildArena&, KeyFn, void*) { return false; }
}  // namespace LibraryOrder

namespace {

bool noAuthor(void*, const std::string&, uint32_t, LibraryBuilder::Author& out, BuildArena*) {
  out = LibraryBuilder::Author{};
  return true;
}

// The card is the working directory, so its paths read as on the device without the first '/'.
class LibraryFreshnessTest : public ::testing::Test {
 protected:
  void SetUp() override {
    const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
    card_ = fs::temp_directory_path() / ("library_freshness_" + std::string(info->name()));
    before_ = fs::current_path();
    fs::remove_all(card_);
    fs::create_directories(card_);
    fs::current_path(card_);
    FileIndex::written.clear();
    HalStorage::contentChanged = false;
    LibraryFreshness::published();  // nothing kept of another test's index
  }
  void TearDown() override {
    SETTINGS.showHiddenFiles = 0;
    fs::current_path(before_);
    fs::remove_all(card_);
  }

  // A file last written `year`, on a card that keeps no other date.
  static void file(const std::string& rel, const int year, const size_t bytes = 100) {
    const fs::path path(rel);
    if (path.has_parent_path()) fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << std::string(bytes, 'x');
    const auto day = std::chrono::sys_days{std::chrono::year{year} / 6 / 15};
    fs::last_write_time(rel, std::chrono::file_clock::from_sys(day));
  }

  // What New and Authors do when they need the index: walk the card and publish.
  static void buildIndex() {
    LibraryBuilder::Config config;
    config.root = ".";
    config.showHidden = SETTINGS.showHiddenFiles;
    config.isBook = &FileBrowserModel::isBookName;
    config.resolve = &noAuthor;
    LibraryBuilder builder(std::move(config));
    BuildArena framebuffer(48000);
    for (int i = 0; i < 100000 && !builder.finished(); ++i) builder.step(&framebuffer);
    ASSERT_EQ(builder.phase(), LibraryBuilder::Phase::Done);
    LibraryFreshness::published();
  }

  static void listBooks(const std::string& folder) {
    FileBrowserModel model(FileBrowserModel::Mode::Books);
    model.setPath(folder);
    model.load();
  }

  static bool noticed() { return HalStorage::contentChanged; }

  fs::path card_;
  fs::path before_;
};

// macOS Finder keeps both of a file's dates on FAT: the copy is older than the index's newest book.
TEST_F(LibraryFreshnessTest, ABookCopiedWithItsOldDateIsNoticedInItsFolder) {
  file("Novels/Known.epub", 2026);
  buildIndex();
  file("Novels/Copied.epub", 2015);

  listBooks("Novels");

  EXPECT_TRUE(noticed());
}

// A folder copied with its old dates: the listing above it looks inside for a first book anyway. (A host
// cannot date a folder back; a known book dated later than all of them has the same effect, as one
// written under a wrong clock has on a card.)
TEST_F(LibraryFreshnessTest, AFolderCopiedWithItsOldDatesIsNoticedFromTheFolderAbove) {
  file("Novels/Known/Known.epub", 2060);
  buildIndex();
  file("Novels/New Author/First Title/Copied.epub", 2015);

  listBooks("Novels");

  EXPECT_TRUE(noticed());
}

// More books than are compared at once, listed through the folder's SD index.
TEST_F(LibraryFreshnessTest, ABookCopiedIntoALargeFolderIsNoticed) {
  for (int i = 0; i < 300; ++i) file("Novels/Book " + std::to_string(1000 + i) + ".epub", 2026);
  buildIndex();
  listBooks("Novels");
  ASSERT_FALSE(noticed());
  file("Novels/Zz last in the listing.epub", 2015);

  listBooks("Novels");

  EXPECT_TRUE(noticed());
}

TEST_F(LibraryFreshnessTest, ACardTheIndexKnowsIsNoChange) {
  file("Novels/One.epub", 2026);
  file("Novels/Two.txt", 2015);
  file("Novels/An Author/Three.epub", 2020);
  file("Novels/An Author/cover.jpg", 2020);
  buildIndex();

  listBooks("Novels");
  listBooks("Novels/An Author");

  EXPECT_FALSE(noticed());
}

// What the walk leaves out is in no index, however often it is built: noticing it would build the
// index again at every visit.
TEST_F(LibraryFreshnessTest, BooksTheIndexLeavesOutAreNoChange) {
  file("Known.epub", 2026);
  file("fonts/Inter/OFL.txt", 2015);              // the firmware's own folder
  file("1/2/3/4/5/6/7/8/In.epub", 2015);          // the deepest folder the walk enters
  file("1/2/3/4/5/6/7/8/9/Too deep.epub", 2015);  // and one below it
  buildIndex();

  listBooks("fonts");
  listBooks("fonts/Inter");
  listBooks("1/2/3/4/5/6/7");
  listBooks("1/2/3/4/5/6/7/8");
  listBooks("1/2/3/4/5/6/7/8/9");

  EXPECT_FALSE(noticed());
}

// The index of the other Show Hidden Files setting is rebuilt for that reason; what it lacks says nothing.
TEST_F(LibraryFreshnessTest, AnIndexOfTheOtherHiddenFilesSettingIsNotCompared) {
  file("Novels/Known.epub", 2026);
  file("Novels/.Hidden.epub", 2015);
  buildIndex();
  SETTINGS.showHiddenFiles = 1;

  listBooks("Novels");

  EXPECT_FALSE(noticed());
}

// After a finished build every change goes through the firmware, which notes its own. So a listing
// that did find something the index cannot hold would ask for one build, not for one at every visit.
TEST_F(LibraryFreshnessTest, NothingIsComparedAfterABuildFinishedInThisBoot) {
  file("Novels/Known.epub", 2026);
  buildIndex();
  LibraryFreshness::built(Storage.contentGeneration());
  file("Novels/Copied.epub", 2015);

  listBooks("Novels");

  EXPECT_FALSE(noticed());
}

}  // namespace

// A walk the card broke off: the first one is not put in place of an index, a second one is, and each visit tries
// again until one is whole.
TEST_F(LibraryFreshnessTest, AWalkTheCardBrokeOffIsTakenWhenItHappensAgain) {
  LibraryIndexReader none;
  EXPECT_TRUE(LibraryFreshness::takesCutWalk(none)) << "nothing to keep";

  file("Books/a.epub", 2020);
  buildIndex();
  LibraryIndexReader index;
  ASSERT_TRUE(index.open(library::INDEX_PATH));
  LibraryFreshness::built(Storage.contentGeneration());
  EXPECT_FALSE(LibraryFreshness::stale(index));
  EXPECT_FALSE(LibraryFreshness::takesCutWalk(index));

  LibraryFreshness::walkWasCut();
  EXPECT_TRUE(LibraryFreshness::stale(index)) << "the next visit builds again";
  EXPECT_TRUE(LibraryFreshness::takesCutWalk(index));

  LibraryFreshness::built(Storage.contentGeneration());
  EXPECT_FALSE(LibraryFreshness::stale(index));
  EXPECT_FALSE(LibraryFreshness::takesCutWalk(index)) << "one was whole";
}
