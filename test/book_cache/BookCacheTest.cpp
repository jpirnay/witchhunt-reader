// BookCache::clear(): what a clear of a book's cache folder removes and what it leaves. Runs over a
// real folder through the stdio storage shim.
#include <Arduino.h>
#include <BookCache.h>
#include <CacheCipherFile.h>
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

namespace {

class BookCacheTest : public ::testing::Test {
 protected:
  void SetUp() override {
    const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
    dir_ = (fs::path(BOOK_CACHE_ROOT) / info->name() / "epub_12345").generic_string();
    fs::remove_all(fs::path(dir_).parent_path());
    fs::create_directories(dir_);
  }
  void TearDown() override { fs::remove_all(fs::path(dir_).parent_path()); }

  void file(const std::string& rel, const std::string& content = "x") const {
    const fs::path path = fs::path(dir_) / rel;
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << content;
  }
  bool has(const std::string& rel) const { return fs::exists(fs::path(dir_) / rel); }
  std::string read(const std::string& rel) const {
    std::ifstream in(fs::path(dir_) / rel, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  }

  // What a book's cache folder holds after it was read for a while.
  void fillLikeAReadBook() const {
    file("book.bin");
    file("css_rules.cache");
    file("fingerprint.bin");
    file("pages.bin");
    file("spines/0/3_1a2b3c4d.bin");
    file("spines/0/html_3.bin");
    file("img/0.1bit.pxc");
    file("thumb_400.bmp");
    file("cover.img");
    file("koreader_docid.txt");
    file("progress.bin", "position");
    file("linkstack.bin", "back stack");
    file("bookmarks.bin", "marks");
    file("kosync_push.bin", "own push");
    file("koreader_syncmethod.txt", "1");
    file("overrides.bin", "settings");
    file("index.bin", "old pages");
  }

  std::string dir_;
};

TEST_F(BookCacheTest, KeepNothingRemovesTheFolder) {
  fillLikeAReadBook();
  EXPECT_TRUE(BookCache::clear(dir_, BookCache::Keep::Nothing));
  EXPECT_FALSE(fs::exists(dir_));
}

TEST_F(BookCacheTest, KeepReadingStateLeavesOnlyTheReadersFiles) {
  fillLikeAReadBook();
  EXPECT_TRUE(BookCache::clear(dir_, BookCache::Keep::ReadingState));

  EXPECT_EQ("position", read("progress.bin"));
  EXPECT_EQ("back stack", read("linkstack.bin"));
  EXPECT_EQ("marks", read("bookmarks.bin"));
  EXPECT_EQ("own push", read("kosync_push.bin")) << "or a place gone back to loses to our own older record";
  EXPECT_EQ("1", read("koreader_syncmethod.txt"));
  EXPECT_EQ("settings", read("overrides.bin"));
  EXPECT_EQ("old pages", read("index.bin")) << "the old bookmarks of a TXT are found by it";
  for (const char* derived : {"book.bin", "css_rules.cache", "fingerprint.bin", "pages.bin", "spines", "img",
                              "thumb_400.bmp", "cover.img", "koreader_docid.txt"}) {
    EXPECT_FALSE(has(derived)) << derived << " is derived from the book and must go";
  }
}

// Copies of the reader's files an enciphering cut short left (book_protection::encipherCache()).
TEST_F(BookCacheTest, TheCopiesOfACutEncipheringAreKept) {
  file("book.bin");
  file("plain/progress.bin", "position");
  file("plain/whole", "");
  EXPECT_TRUE(BookCache::clear(dir_, BookCache::Keep::ReadingState));
  EXPECT_EQ("position", read("plain/progress.bin"));
  EXPECT_TRUE(has("plain/whole"));
  EXPECT_FALSE(has("book.bin"));

  EXPECT_TRUE(BookCache::clear(dir_, BookCache::Keep::Nothing));
  EXPECT_FALSE(fs::exists(dir_));
}

// A save cut between its two renames leaves the reader's file under the name it was set aside with, and nowhere else.
TEST_F(BookCacheTest, KeepReadingStateLeavesFilesThatWaitSetAside) {
  file("book.bin");
  file("book.bin.old");
  file("bookmarks.bin.old", "marks");
  file("overrides.bin.old", "settings");
  file("progress.bin", "page 1");
  file("progress.bin.unread", "position");
  file("progress.bin.unread2", "another");
  EXPECT_TRUE(BookCache::clear(dir_, BookCache::Keep::ReadingState));

  EXPECT_EQ("marks", read("bookmarks.bin.old"));
  EXPECT_EQ("settings", read("overrides.bin.old"));
  EXPECT_EQ("page 1", read("progress.bin"));
  EXPECT_EQ("position", read("progress.bin.unread"));
  EXPECT_EQ("another", read("progress.bin.unread2"));
  EXPECT_FALSE(has("book.bin"));
  EXPECT_FALSE(has("book.bin.old"));
  EXPECT_FALSE(BookCache::isReadingState(".old"));
  EXPECT_FALSE(BookCache::isReadingState(".unread"));
  EXPECT_TRUE(BookCache::isReadingState("bookmarks.bin.unread3"));
}

TEST_F(BookCacheTest, KeepCoversLeavesTheImagesAndNothingElse) {
  fillLikeAReadBook();
  EXPECT_TRUE(BookCache::clear(dir_, BookCache::Keep::Nothing, /*keepCovers=*/true));

  EXPECT_TRUE(has("thumb_400.bmp"));
  EXPECT_TRUE(has("cover.img"));
  EXPECT_FALSE(has("progress.bin"));
  EXPECT_FALSE(has("linkstack.bin"));
  EXPECT_FALSE(has("bookmarks.bin"));
  EXPECT_FALSE(has("koreader_syncmethod.txt"));
  EXPECT_FALSE(has("overrides.bin"));
  EXPECT_FALSE(has("index.bin"));
  EXPECT_FALSE(has("spines"));
}

// A protected book's folder is enciphered under its marker's salt (lib/CacheCipher/CacheCipherFile.h). Without the
// marker a kept progress.bin reads as noise, and the book's next open enciphers that noise again under a new salt.
TEST_F(BookCacheTest, TheCipherMarkerStaysWithTheReadingState) {
  fillLikeAReadBook();
  file(cache_cipher::kMarkerName, "WCF1 and its salt");
  EXPECT_TRUE(BookCache::clear(dir_, BookCache::Keep::ReadingState));

  EXPECT_EQ("WCF1 and its salt", read(cache_cipher::kMarkerName));
  EXPECT_EQ("position", read("progress.bin"));
  EXPECT_EQ("marks", read("bookmarks.bin"));
  EXPECT_FALSE(has("book.bin"));
  EXPECT_FALSE(has("spines"));
}

// The reader's Delete Book Cache leaves the covers either way, enciphered as the rest of the folder was.
TEST_F(BookCacheTest, TheCipherMarkerStaysWithTheCovers) {
  fillLikeAReadBook();
  file(cache_cipher::kMarkerName, "WCF1 and its salt");
  EXPECT_TRUE(BookCache::clear(dir_, BookCache::Keep::Nothing, /*keepCovers=*/true));

  EXPECT_TRUE(has(cache_cipher::kMarkerName));
  EXPECT_TRUE(has("thumb_400.bmp"));
  EXPECT_FALSE(has("progress.bin"));
}

// The marker is kept for the files it reads, not for itself: with nothing else kept the folder goes, marker and all.
TEST_F(BookCacheTest, AMarkerWithNothingElseToKeepGoesWithTheFolder) {
  file("book.bin");
  file("spines/0/0_00000000.bin");
  file(cache_cipher::kMarkerName, "WCF1 and its salt");
  EXPECT_TRUE(BookCache::clear(dir_, BookCache::Keep::ReadingState));
  EXPECT_FALSE(fs::exists(dir_));
}

// A book never opened, or opened on a firmware that kept no reading state, leaves no empty folder.
TEST_F(BookCacheTest, AFolderWithNothingToKeepGoes) {
  file("book.bin");
  file("spines/0/0_00000000.bin");
  EXPECT_TRUE(BookCache::clear(dir_, BookCache::Keep::ReadingState));
  EXPECT_FALSE(fs::exists(dir_));
}

// Set aside, the folder is as clear as after a removal, and the folders wait beside it.
TEST_F(BookCacheTest, SetAsideClearsLikeARemoval) {
  const fs::path root = fs::path(dir_).parent_path();
  fillLikeAReadBook();
  file(cache_cipher::kMarkerName, "WCF1 and its salt");
  EXPECT_TRUE(
      BookCache::clear(dir_, BookCache::Keep::ReadingState, /*keepCovers=*/false, BookCache::Removal::SetAside));
  EXPECT_EQ("position", read("progress.bin"));
  EXPECT_EQ("marks", read("bookmarks.bin"));
  EXPECT_EQ("WCF1 and its salt", read(cache_cipher::kMarkerName));
  for (const char* derived : {"book.bin", "fingerprint.bin", "spines", "img", "thumb_400.bmp", "cover.img"}) {
    EXPECT_FALSE(has(derived)) << derived;
  }
  EXPECT_TRUE(fs::exists(root / BookCache::kSetAsideFolder / "epub_12345.spines" / "0" / "html_3.bin"));

  // Once more before the first was deleted, then the whole folder: each finds a name of its own.
  fillLikeAReadBook();
  EXPECT_TRUE(
      BookCache::clear(dir_, BookCache::Keep::ReadingState, /*keepCovers=*/false, BookCache::Removal::SetAside));
  EXPECT_FALSE(has("spines"));
  EXPECT_TRUE(BookCache::clear(dir_, BookCache::Keep::Nothing, /*keepCovers=*/false, BookCache::Removal::SetAside));
  EXPECT_FALSE(fs::exists(dir_));
  EXPECT_TRUE(fs::exists(root / BookCache::kSetAsideFolder / "epub_12345.spines.1"));
  EXPECT_TRUE(fs::exists(root / BookCache::kSetAsideFolder / "epub_12345" / "progress.bin"));

  EXPECT_EQ(BookCache::Sweep::Done, BookCache::sweepSetAside(root.generic_string(), 50));
  EXPECT_FALSE(fs::exists(root / BookCache::kSetAsideFolder));
}

TEST_F(BookCacheTest, ASweepStopsWhenItsTimeIsUp) {
  const std::string root = fs::path(dir_).parent_path().generic_string();
  for (int i = 0; i < 20; ++i) file("spines/" + std::to_string(i / 8) + "/" + std::to_string(i) + ".bin");
  EXPECT_TRUE(BookCache::clear(dir_, BookCache::Keep::Nothing, /*keepCovers=*/false, BookCache::Removal::SetAside));

  const host_clock::Ticking ticking(10);
  int sweeps = 1;
  while (BookCache::sweepSetAside(root, 30) == BookCache::Sweep::More && sweeps < 100) ++sweeps;
  EXPECT_GT(sweeps, 4);
  EXPECT_LT(sweeps, 100);
  EXPECT_FALSE(fs::exists(fs::path(root) / BookCache::kSetAsideFolder));
}

TEST_F(BookCacheTest, NothingSetAsideIsNothingToSweep) {
  EXPECT_EQ(BookCache::Sweep::Done, BookCache::sweepSetAside(fs::path(dir_).parent_path().generic_string(), 50));
}

TEST_F(BookCacheTest, AMissingFolderIsClearAlready) {
  fs::remove_all(dir_);
  EXPECT_TRUE(BookCache::clear(dir_, BookCache::Keep::ReadingState));
  EXPECT_TRUE(BookCache::clear(dir_, BookCache::Keep::Nothing));
}

}  // namespace
