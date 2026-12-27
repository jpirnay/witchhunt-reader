// What the reader knows about a book after its file got another name (src/BookRelocation.cpp), on the in-memory card of
// test/webdav_handler/stubs/HalStorage.h, with the real BookCache.
#include <Arduino.h>
#include <Print.h>
#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <vector>

#include "BookRelocation.h"
#include "CrossPointState.h"
#include "GlobalBookmarkIndex.h"
#include "HalStorage.h"
#include "ReadingStats.h"
#include "RecentBooksStore.h"

namespace {
using Moves = std::vector<std::pair<std::string, std::string>>;
Moves g_recentMoves;
Moves g_bookmarkMoves;
std::vector<std::string> g_recentRemoved;
std::vector<std::string> g_bookmarksRemoved;
}  // namespace

CrossPointState CrossPointState::instance;
bool CrossPointState::saveToFile(Copy) const { return true; }

GlobalBookmarkIndex GlobalBookmarkIndex::instance;
void GlobalBookmarkIndex::removeBySourcePath(const std::string& path) { g_bookmarksRemoved.push_back(path); }
void GlobalBookmarkIndex::relocate(const std::string& from, const std::string& to, const std::string&) {
  g_bookmarkMoves.emplace_back(from, to);
}

RecentBooksStore RecentBooksStore::instance;
void RecentBooksStore::removeBook(const std::string& path) { g_recentRemoved.push_back(path); }
void RecentBooksStore::relocate(const std::string& from, const std::string& to, const std::string&,
                                const std::string&) {
  g_recentMoves.emplace_back(from, to);
}

ReadingStatsStore ReadingStatsStore::instance;
ReadingStatsStore::WriteResult ReadingStatsStore::renameBook(const std::string&, const std::string&) {
  return WriteResult::Done;
}

namespace {

class BookRelocationTest : public ::testing::Test {
 protected:
  void SetUp() override {
    g_recentMoves.clear();
    g_bookmarkMoves.clear();
    g_recentRemoved.clear();
    g_bookmarksRemoved.clear();
    Storage.reset();
    Storage.putFolder("/.crosspoint");
    Storage.putFolder("/Books");
  }

  // A book that was read: where the reader was, what they marked and set, and what was made from the book.
  static std::string readBook(const std::string& path, const std::string& place) {
    Storage.put(path, "book bytes");
    const std::string dir = BookRelocation::cacheDirFor(path);
    Storage.putFolder(dir);
    for (const char* name : {"progress.bin", "bookmarks.bin", "overrides.bin"}) Storage.put(dir + "/" + name, place);
    for (const char* name : {"book.bin", "thumb_240.bmp", "cover.bmp"}) Storage.put(dir + "/" + name, "derived");
    Storage.putFolder(dir + "/spines");
    Storage.put(dir + "/spines/0.bin", "derived");
    return dir;
  }
  // A book nobody opened that the library list shows: BookDetails and the covers have a folder for each of those.
  static std::string listedBook(const std::string& path) {
    Storage.put(path, "other bytes");
    const std::string dir = BookRelocation::cacheDirFor(path);
    Storage.putFolder(dir);
    for (const char* name : {"details.bin", "thumb_78x130.bmp"}) Storage.put(dir + "/" + name, "its own");
    return dir;
  }
  // The rename as whoever renames does it: the file first.
  static void rename(const std::string& from, const std::string& to) {
    ASSERT_TRUE(Storage.rename(from.c_str(), to.c_str()));
    BookRelocation::bookMoved(from, to);
  }
  static void keepsThePlace(const std::string& dir, const std::string& place) {
    for (const char* name : {"progress.bin", "bookmarks.bin", "overrides.bin"}) {
      EXPECT_EQ(Storage.content(dir + "/" + name), place) << name;
    }
  }
  static void hasNothingDerived(const std::string& dir) {
    for (const char* name : {"book.bin", "thumb_240.bmp", "cover.bmp", "spines"}) {
      EXPECT_FALSE(Storage.exists((dir + "/" + name).c_str())) << name;
    }
  }
};

TEST_F(BookRelocationTest, ABookByAnotherNameKeepsEverything) {
  const std::string old = readBook("/Books/one.epub", "page 7");
  rename("/Books/one.epub", "/Books/two.epub");
  const std::string dir = BookRelocation::cacheDirFor("/Books/two.epub");
  keepsThePlace(dir, "page 7");
  EXPECT_EQ(Storage.content(dir + "/book.bin"), "derived");
  EXPECT_FALSE(Storage.exists(old.c_str()));
  EXPECT_EQ(g_recentMoves, (Moves{{"/Books/one.epub", "/Books/two.epub"}}));
  EXPECT_EQ(g_bookmarkMoves, g_recentMoves);
}

// Away and back: a tool that sets the book aside, or the owner who hides it. Its place, bookmarks and settings wait
// under the old name; what is made from the book goes, since a changed book may come back.
TEST_F(BookRelocationTest, ANameThatIsNoBooksKeepsThePlaceForItsReturn) {
  const std::string dir = readBook("/Books/one.epub", "page 7");
  rename("/Books/one.epub", "/Books/one.epub.bak");
  keepsThePlace(dir, "page 7");
  hasNothingDerived(dir);
  EXPECT_TRUE(g_recentRemoved.empty());
  EXPECT_TRUE(g_bookmarksRemoved.empty());

  rename("/Books/one.epub.bak", "/Books/one.epub");
  keepsThePlace(dir, "page 7");
}

TEST_F(BookRelocationTest, AnotherKindOfBookStartsAfreshAndTheOldPlaceWaits) {
  const std::string epub = readBook("/Books/one.epub", "page 7");
  rename("/Books/one.epub", "/Books/one.txt");
  const std::string txt = BookRelocation::cacheDirFor("/Books/one.txt");
  EXPECT_FALSE(Storage.exists(txt.c_str()));
  keepsThePlace(epub, "page 7");
  hasNothingDerived(epub);

  rename("/Books/one.txt", "/Books/one.epub");
  keepsThePlace(epub, "page 7");
}

// A .txt and a .md are cut into chapters differently: a place in the one is none in the other.
TEST_F(BookRelocationTest, ATextThatBecomesMarkdownStartsAfreshAndTheOldPlaceWaits) {
  const std::string txt = readBook("/Books/one.txt", "page 7");
  rename("/Books/one.txt", "/Books/one.md");
  const std::string md = BookRelocation::cacheDirFor("/Books/one.md");
  EXPECT_FALSE(Storage.exists(md.c_str()));
  keepsThePlace(txt, "page 7");
  hasNothingDerived(txt);
  EXPECT_EQ(g_recentMoves, (Moves{{"/Books/one.txt", "/Books/one.md"}}));

  // Read as Markdown for a while, then a text again.
  readBook("/Books/one.md", "page 2");
  rename("/Books/one.md", "/Books/one.txt");
  keepsThePlace(txt, "page 7");
  keepsThePlace(md, "page 2");
}

// The book that comes to a name brings its own place, whatever another left there.
TEST_F(BookRelocationTest, ABookWithAPlaceOfItsOwnReplacesTheOneThatWaits) {
  const std::string one = readBook("/Books/one.epub", "page 7");
  rename("/Books/one.epub", "/Books/one.epub.bak");
  readBook("/Books/two.epub", "page 3");
  rename("/Books/two.epub", "/Books/one.epub");
  keepsThePlace(one, "page 3");
  EXPECT_EQ(Storage.content(one + "/book.bin"), "derived");
  // Its row, with the bookmarks of the book that had the name, would name this one a second time.
  EXPECT_EQ(g_bookmarksRemoved, std::vector<std::string>{"/Books/one.epub"});
}

// A book nobody opened brings no place, whether the library list has made a folder for it or not. The one that waits
// stays: mostly it is a newer copy of the same book.
TEST_F(BookRelocationTest, ABookNeverOpenedLeavesThePlaceThatWaits) {
  for (const bool listed : {true, false}) {
    SCOPED_TRACE(listed ? "listed in the library" : "unknown");
    SetUp();
    const std::string one = readBook("/Books/one.epub", "page 7");
    rename("/Books/one.epub", "/Books/one.epub.bak");
    if (listed) {
      listedBook("/Books/two.epub");
    } else {
      Storage.put("/Books/two.epub", "other bytes");
    }
    rename("/Books/two.epub", "/Books/one.epub");
    keepsThePlace(one, "page 7");
    EXPECT_FALSE(Storage.exists(BookRelocation::cacheDirFor("/Books/two.epub").c_str()));
    EXPECT_TRUE(g_bookmarksRemoved.empty());
  }
}

// Moved over a book that is there, as WebDAV can: what was made from that book is not this one's.
TEST_F(BookRelocationTest, ABookNeverOpenedTakesNothingMadeFromTheOneItReplaces) {
  for (const bool listed : {true, false}) {
    SCOPED_TRACE(listed ? "listed in the library" : "unknown");
    SetUp();
    const std::string one = readBook("/Books/one.epub", "page 7");
    if (listed) {
      listedBook("/Books/two.epub");
    } else {
      Storage.put("/Books/two.epub", "other bytes");
    }
    ASSERT_TRUE(Storage.remove("/Books/one.epub"));
    rename("/Books/two.epub", "/Books/one.epub");
    keepsThePlace(one, "page 7");
    hasNothingDerived(one);
  }
}

// A listing that breaks off names no place. That is no sign that there is none.
TEST_F(BookRelocationTest, AFolderTheCardDoesNotShowGoesAlongWhole) {
  readBook("/Books/one.epub", "page 7");
  rename("/Books/one.epub", "/Books/one.epub.bak");
  const std::string two = readBook("/Books/two.epub", "page 3");
  Storage.failListing(two);
  rename("/Books/two.epub", "/Books/one.epub");
  keepsThePlace(BookRelocation::cacheDirFor("/Books/one.epub"), "page 3");
}

// Nor is a card error where the folder is looked for: the book opened at the place that waits, and its own stayed
// behind under a name that is gone.
TEST_F(BookRelocationTest, AFolderTheCardCannotLookUpGoesAlong) {
  for (const bool waits : {true, false}) {
    SCOPED_TRACE(waits ? "a place waits" : "a free name");
    SetUp();
    if (waits) {
      readBook("/Books/one.epub", "page 7");
      rename("/Books/one.epub", "/Books/one.epub.bak");
    }
    const std::string two = readBook("/Books/two.epub", "page 3");
    Storage.failOpen(two);
    Storage.failLookUp(two);
    rename("/Books/two.epub", "/Books/one.epub");
    keepsThePlace(BookRelocation::cacheDirFor("/Books/one.epub"), "page 3");
  }
}

// The other book's folder does not go: this one starts afresh, and its place stays under its old name.
TEST_F(BookRelocationTest, ANameWhoseFolderDoesNotGoCostsNoPlace) {
  const std::string one = readBook("/Books/one.epub", "page 7");
  rename("/Books/one.epub", "/Books/one.epub.bak");
  const std::string two = readBook("/Books/two.epub", "page 3");
  Storage.failRemove(one + "/progress.bin");
  rename("/Books/two.epub", "/Books/one.epub");
  keepsThePlace(two, "page 3");
}

TEST_F(BookRelocationTest, ABookNeverOpenedTakesItsFolderToAFreeName) {
  const std::string two = listedBook("/Books/two.epub");
  rename("/Books/two.epub", "/Books/three.epub");
  const std::string three = BookRelocation::cacheDirFor("/Books/three.epub");
  EXPECT_EQ(Storage.content(three + "/details.bin"), "its own");
  EXPECT_FALSE(Storage.exists(two.c_str()));
}

TEST_F(BookRelocationTest, ABookNeverReadLeavesNoFolder) {
  Storage.put("/Books/one.epub", "book bytes");
  rename("/Books/one.epub", "/Books/one.epub.bak");
  EXPECT_FALSE(Storage.exists(BookRelocation::cacheDirFor("/Books/one.epub").c_str()));
}

}  // namespace
