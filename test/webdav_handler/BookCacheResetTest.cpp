// clearBookCacheIfNeeded() (src/BookCacheReset.cpp), the one clear every caller that writes, replaces or removes a
// file goes through: the device's file browser, the web file manager and WebDAV. On the in-memory card of
// stubs/HalStorage.h, with the real BookCache.

#include <Arduino.h>
#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <vector>

#include "BookCacheReset.h"
#include "BookRelocation.h"
#include "HalStorage.h"

namespace book_protection_stub {
extern std::vector<std::pair<std::string, bool>> closed;
}  // namespace book_protection_stub

namespace {

class BookCacheReset : public ::testing::Test {
 protected:
  void SetUp() override {
    book_protection_stub::closed.clear();
    Storage.reset();
    Storage.putFolder("/.crosspoint");
    Storage.putFolder("/Books");
  }

  // A book with what a reader keeps for it: position and bookmarks, a layout, the cover as it was, the sleep screen's
  // two of it and a thumbnail.
  static std::string book(const std::string& path) {
    Storage.put(path, "book bytes");
    const std::string dir = BookRelocation::cacheDirFor(path);
    Storage.putFolder(dir);
    for (const char* name :
         {"progress.bin", "bookmarks.bin", "book.bin", "cover.img", "cover.bmp", "cover_crop.bmp", "thumb_240.bmp"}) {
      Storage.put(dir + "/" + name, name);
    }
    return dir;
  }
  static bool has(const std::string& dir, const char* name) { return Storage.exists((dir + "/" + name).c_str()); }
};

// The file browser's own copy knew EPUB and XTC only: a TXT or Markdown book deleted on the device left its cache,
// and a new file at its path opened at the old position with the old bookmarks.
TEST_F(BookCacheReset, ADeletedTextBookLosesItsCache) {
  for (const char* path : {"/Books/notes.txt", "/Books/README.md", "/Books/novel.epub", "/Books/comic.xtc"}) {
    const std::string dir = book(path);
    Storage.remove(path);
    clearBookCacheIfNeeded(std::string(path), BookCache::Keep::Nothing);
    EXPECT_FALSE(Storage.exists(dir.c_str())) << path;
  }
}

// A file written in a book's place, and the browser's Delete cache that keeps the reading state: for every kind of
// book.
TEST_F(BookCacheReset, KeepingTheReadingStateKeepsPositionAndBookmarks) {
  for (const char* path : {"/Books/notes.txt", "/Books/novel.epub"}) {
    const std::string dir = book(path);
    clearBookCacheIfNeeded(std::string(path), BookCache::Keep::ReadingState);
    EXPECT_TRUE(has(dir, "progress.bin")) << path;
    EXPECT_TRUE(has(dir, "bookmarks.bin")) << path;
    EXPECT_FALSE(has(dir, "book.bin")) << path;
    EXPECT_FALSE(has(dir, "thumb_240.bmp")) << path;
  }
}

// A cover sidecar written or removed: only the book's covers and thumbnails go, never its reading state or layout.
// All of them: the sleep screen kept the old cover while cover_crop.bmp stayed, and made it anew from cover.img.
TEST_F(BookCacheReset, ACoverSidecarDropsOnlyTheCovers) {
  const std::string dir = book("/Books/novel.epub");
  Storage.put("/Books/novel.JPG", "cover");
  clearBookCacheIfNeeded(std::string("/Books/novel.JPG"), BookCache::Keep::ReadingState);
  for (const char* name : {"cover.img", "cover.bmp", "cover_crop.bmp", "thumb_240.bmp"}) {
    EXPECT_FALSE(has(dir, name)) << name;
  }
  EXPECT_TRUE(has(dir, "progress.bin"));
  EXPECT_TRUE(has(dir, "bookmarks.bin"));
  EXPECT_TRUE(has(dir, "book.bin"));
}

// The pictures are removed while the folder is listed. One the card does not let go holds up neither the ones after it
// nor the walk.
TEST_F(BookCacheReset, AThumbnailThatCannotGoLeavesNoOtherBehind) {
  const std::string dir = book("/Books/novel.epub");  // lists cover.bmp and thumb_240.bmp after what is to stay
  for (const char* name : {"thumb_136x204.bmp", "toc.bin", "thumb_400.bmp"}) Storage.put(dir + "/" + name, name);
  Storage.failRemove(dir + "/thumb_240.bmp");
  clearBookCacheIfNeeded(std::string("/Books/novel.jpg"), BookCache::Keep::ReadingState);
  for (const char* name : {"cover.bmp", "thumb_136x204.bmp", "thumb_400.bmp"}) EXPECT_FALSE(has(dir, name)) << name;
  for (const char* name : {"thumb_240.bmp", "toc.bin", "progress.bin", "book.bin"}) EXPECT_TRUE(has(dir, name)) << name;
}

// The protection a protected book registers holds the manifest in its cache folder. Epub::clearCache() closes it
// first; this clear, which the web file manager, WebDAV and the OPDS download go through, did not.
TEST_F(BookCacheReset, ABookIsClosedBeforeItsCacheGoes) {
  const std::string dir = book("/Books/loan.epub");
  clearBookCacheIfNeeded(std::string("/Books/loan.epub"), BookCache::Keep::Nothing);
  ASSERT_EQ(book_protection_stub::closed.size(), 1u);
  EXPECT_EQ(book_protection_stub::closed[0].first, "/Books/loan.epub");
  EXPECT_TRUE(book_protection_stub::closed[0].second) << "closed after its cache folder was removed";
  EXPECT_FALSE(Storage.exists(dir.c_str()));
}

TEST_F(BookCacheReset, OtherFilesTouchNothing) {
  const std::string dir = book("/Books/novel.epub");
  Storage.put("/Books/novel.pdf", "not a book here");
  clearBookCacheIfNeeded(String("/Books/novel.pdf"), BookCache::Keep::ReadingState);
  EXPECT_TRUE(book_protection_stub::closed.empty());
  for (const char* name : {"progress.bin", "bookmarks.bin", "book.bin", "cover.img", "cover.bmp", "thumb_240.bmp"}) {
    EXPECT_TRUE(has(dir, name)) << name;
  }
}

// A folder deleted with what is in it: each book in it loses its cache as one deleted by itself does.
TEST_F(BookCacheReset, ADeletedFolderTakesTheCachesOfItsBooks) {
  const std::string top = book("/Books/Old/novel.epub");
  const std::string deep = book("/Books/Old/Series/One/notes.txt");
  const std::string beside = book("/Books/kept.epub");
  Storage.put("/Books/Old/.DS_Store", "hidden");
  Storage.putFolder("/Books/Old/Empty");

  EXPECT_EQ(removeFolderWithBookCaches("/Books/Old"), FolderWalk::Removal::Done);
  EXPECT_FALSE(Storage.exists("/Books/Old"));
  EXPECT_FALSE(Storage.exists(top.c_str()));
  EXPECT_FALSE(Storage.exists(deep.c_str()));
  EXPECT_TRUE(Storage.exists("/Books/kept.epub"));
  EXPECT_TRUE(has(beside, "progress.bin"));
}

// The web server gives it a time to work in and answers between two calls.
TEST_F(BookCacheReset, AFolderIsRemovedInAsManyCallsAsItsTimeAllows) {
  std::vector<std::string> caches;
  for (const char* path : {"/Books/Old/a.epub", "/Books/Old/b.epub", "/Books/Old/In/c.epub", "/Books/Old/In/d.epub"}) {
    caches.push_back(book(path));
  }
  const host_clock::Ticking clock(100);  // each look at the clock takes 100 ms

  int calls = 1;
  while (removeFolderWithBookCaches("/Books/Old", 100) == FolderWalk::Removal::More) {
    ASSERT_TRUE(Storage.exists("/Books/Old"));
    ASSERT_LT(++calls, 20);
  }
  EXPECT_EQ(calls, 5);  // a book each, then the empty folders
  EXPECT_FALSE(Storage.exists("/Books/Old"));
  for (const std::string& cache : caches) EXPECT_FALSE(Storage.exists(cache.c_str())) << cache;
}

// What could not be removed keeps what the reader knows about it.
TEST_F(BookCacheReset, ABookLeftBehindKeepsItsCache) {
  const std::string gone = book("/Books/Old/a.epub");
  const std::string left = book("/Books/Old/Locked/b.epub");
  Storage.failOpen("/Books/Old/Locked");

  EXPECT_EQ(removeFolderWithBookCaches("/Books/Old"), FolderWalk::Removal::Failed);
  EXPECT_FALSE(Storage.exists(gone.c_str()));
  EXPECT_TRUE(Storage.exists("/Books/Old/Locked/b.epub"));
  EXPECT_TRUE(has(left, "progress.bin"));
}

}  // namespace
