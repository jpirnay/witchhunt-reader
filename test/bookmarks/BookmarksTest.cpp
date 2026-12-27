// The bookmark files: a damaged file or a short heap costs as little as it can, and never what is on the card.
//
// GlobalBookmarkIndex::load() ran at every boot, and a count or a length read from the file went straight to reserve()
// or resize(). On the device a failed allocation aborts (-fno-exceptions, HeapFit.h), so one bad file could be a boot
// loop. A failed load left an empty list that the next save wrote over the file, and every save truncated the file it
// replaced. Ideas from CrossInk 53aa4f39 (Julia Nguyen).
#include <esp_heap_caps.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <new>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "BookmarkEdit.h"
#include "BookmarkFile.h"
#include "BookmarkStore.h"
#include "FailedSaves.h"
#include "GlobalBookmarkIndex.h"
#include "HalStorage.h"
#include "StoreContents.h"
#include "activities/reader/LookAheadGate.h"

// What a device's heap would be asked for by the code under test: the largest single request, and the most it holds at
// a time. Not what the card of these tests takes to hold its files.
namespace {
size_t g_largestRequest = 0;
size_t g_held = 0;
size_t g_mostHeld = 0;

constexpr size_t kPrefix = 16;  // of each block, with the bytes counted for it

void* take(const size_t bytes) {
  auto* const block = static_cast<unsigned char*>(std::malloc(kPrefix + bytes));
  if (block == nullptr) return nullptr;
  const size_t counted = HalFile::atWork == 0 ? bytes : 0;
  memcpy(block, &counted, sizeof(counted));
  g_largestRequest = std::max(g_largestRequest, counted);
  g_held += counted;
  g_mostHeld = std::max(g_mostHeld, g_held);
  return block + kPrefix;
}
void giveBack(void* const p) {
  if (p == nullptr) return;
  auto* const block = static_cast<unsigned char*>(p) - kPrefix;
  size_t counted = 0;
  memcpy(&counted, block, sizeof(counted));
  g_held -= counted;
  std::free(block);
}

// Without their buffers the files are read and written field by field, so a failure can come at every one of them.
bool g_noBuffers = false;
struct NoBuffers {
  NoBuffers() { g_noBuffers = true; }
  ~NoBuffers() { g_noBuffers = false; }
};
}  // namespace

void* operator new(const size_t bytes) {
  if (void* const p = take(bytes)) return p;
  throw std::bad_alloc();
}
void* operator new[](const size_t bytes) { return operator new(bytes); }
void* operator new[](const size_t bytes, const std::nothrow_t&) noexcept { return g_noBuffers ? nullptr : take(bytes); }
void operator delete(void* p) noexcept { giveBack(p); }
void operator delete(void* p, size_t) noexcept { giveBack(p); }
void operator delete[](void* p) noexcept { giveBack(p); }
void operator delete[](void* p, size_t) noexcept { giveBack(p); }

namespace {

constexpr char kIndexPath[] = "/.crosspoint/global_bookmarks.bin";
constexpr char kCache[] = "/.crosspoint/epub_1";
constexpr char kStorePath[] = "/.crosspoint/epub_1/bookmarks.bin";

void put16(std::string& out, const uint16_t v) {
  out.push_back(static_cast<char>(v & 0xFF));
  out.push_back(static_cast<char>(v >> 8));
}
void putString(std::string& out, const std::string& s) {
  put16(out, static_cast<uint16_t>(s.size()));
  out += s;
}
void putBookmark(std::string& out, const uint16_t spine, const uint16_t page, const std::string& name) {
  put16(out, spine);
  put16(out, page);
  putString(out, name);
}
// One index entry as version 1 of the file has it.
std::string indexEntry(const std::string& path, const std::vector<std::string>& names) {
  std::string out;
  putString(out, path);
  putString(out, kCache);
  putString(out, "Title of " + path);
  out.push_back('\0');
  put16(out, static_cast<uint16_t>(names.size()));
  for (size_t i = 0; i < names.size(); ++i) putBookmark(out, 1, static_cast<uint16_t>(i), names[i]);
  return out;
}
std::string indexFile(const uint16_t count, const std::string& body) {
  std::string out(1, '\x01');
  put16(out, count);
  return out + body;
}
std::string storeFile(const uint16_t count, const std::string& body, const char version = '\x02') {
  std::string out(1, version);
  put16(out, count);
  return out + body;
}
void put32(std::string& out, const uint32_t v) {
  put16(out, static_cast<uint16_t>(v & 0xFFFF));
  put16(out, static_cast<uint16_t>(v >> 16));
}
// What follows a bookmark from version 3 on.
void putAnchor(std::string& out, const uint32_t layout, const uint16_t pageCount, const std::string& xpath) {
  put32(out, layout);
  put16(out, pageCount);
  putString(out, xpath);
}
StarAnchor anchorOf(const uint32_t layout, const uint16_t pageCount, std::string xpath) {
  StarAnchor anchor;
  anchor.layout = layout;
  anchor.pageCount = pageCount;
  anchor.xpath = std::move(xpath);
  return anchor;
}
// What version 4 adds after the XPath.
void putOffset(std::string& out, const uint8_t format, const uint32_t offset) {
  out.push_back(static_cast<char>(format));
  put32(out, offset);
}
constexpr char kXPath[] = "/body/DocFragment[6]/body/p[31]/text()[1].851";

std::vector<BookmarkStore::Bookmark> oneBookmark() { return {{3, 4, "mine"}}; }

class Bookmarks : public ::testing::Test {
 protected:
  void SetUp() override {
    Storage.reset();
    GLOBAL_BOOKMARKS.forgetFileState();  // the singleton outlives each test's card
    BookmarkStore::takeDamage();         // as do the two notes of what is to be told
    FailedSaves::take();
    g_largestRequest = 0;
  }
  void TearDown() override { Storage.reset(); }
};

// The index as a screen reads it: a book with all its bookmarks.
struct Entry : GlobalBookmarkIndex::Book {
  std::vector<Bookmark> bookmarks;
};
std::vector<Entry> entries() {
  GlobalBookmarkIndex::View view;
  GlobalBookmarkIndex::View::Reader reader(view);
  view.load();
  std::vector<Entry> all;
  for (int row = 0; row < view.rowCount(); ++row) {
    const auto at = reader.at(row);
    if (!at) {
      ADD_FAILURE() << "no row " << row;
      break;
    }
    if (at->isHeading) {
      all.emplace_back();
      EXPECT_TRUE(reader.readBook(row, all.back())) << row;
    } else {
      all.back().bookmarks.emplace_back();
      EXPECT_TRUE(reader.readBookmark(row, all.back().bookmarks.back())) << row;
    }
  }
  return all;
}

using Prepared = GlobalBookmarkIndex::Prepared;

bool prepareFromCard(const GlobalBookmarkIndex::Book& book) {
  return GLOBAL_BOOKMARKS.prepareFromCard(book) == Prepared::Ready;
}

// A book's entry in the index, from a file of these bookmarks in its folder; none: the entry goes.
bool prepareBook(const GlobalBookmarkIndex::Book& book, const std::vector<Bookmark>& bookmarks) {
  std::string body;
  for (const Bookmark& bookmark : bookmarks) {
    putBookmark(body, bookmark.spineIndex, bookmark.pageNumber, bookmark.name);
  }
  Storage.put(bookmark_file::starsPath(book.cacheDir), storeFile(static_cast<uint16_t>(bookmarks.size()), body));
  return prepareFromCard(book);
}
void listBook(const GlobalBookmarkIndex::Book& book, const std::vector<Bookmark>& bookmarks) {
  if (prepareBook(book, bookmarks)) GLOBAL_BOOKMARKS.put();
}

}  // namespace

// ---- The index

TEST_F(Bookmarks, AnIndexReadsBackWhatWasSaved) {
  listBook({"/a.epub", kCache, "A", true}, oneBookmark());
  const auto all = entries();
  ASSERT_EQ(all.size(), 1u);
  EXPECT_EQ(all[0].sourcePath, "/a.epub");
  EXPECT_EQ(all[0].cacheDir, kCache);
  EXPECT_EQ(all[0].title, "A");
  EXPECT_TRUE(all[0].isTxt);
  ASSERT_EQ(all[0].bookmarks.size(), 1u);
  EXPECT_EQ(all[0].bookmarks[0].spineIndex, 3);
  EXPECT_EQ(all[0].bookmarks[0].pageNumber, 4);
  EXPECT_EQ(all[0].bookmarks[0].name, "mine");
}

TEST_F(Bookmarks, AFileFromTheFirmwareBeforeThisReads) {
  Storage.put(kIndexPath, indexFile(2, indexEntry("/a.epub", {"x"}) + indexEntry("/b.epub", {"y", "z"})));
  const auto all = entries();
  ASSERT_EQ(all.size(), 2u);
  EXPECT_EQ(all[1].bookmarks[1].name, "z");
}

TEST_F(Bookmarks, ACountBeyondTheFileAsksForNoMoreThanTheFileHolds) {
  Storage.put(kIndexPath, indexFile(1000, indexEntry("/a.epub", {"x"})));
  GlobalBookmarkIndex::View view;
  view.load();
  EXPECT_EQ(view.rowCount(), 2);
  EXPECT_LT(g_largestRequest, 4096u);
}

TEST_F(Bookmarks, ABookmarkCountBeyondTheFileAsksForNoMoreThanTheFileHolds) {
  std::string entry;
  putString(entry, "/a.epub");
  putString(entry, kCache);
  putString(entry, "A");
  entry.push_back('\0');
  put16(entry, 1000);
  Storage.put(kIndexPath, indexFile(1, entry));
  GlobalBookmarkIndex::View view;
  view.load();
  EXPECT_EQ(view.rowCount(), 0);
  EXPECT_LT(g_largestRequest, 4096u);
}

TEST_F(Bookmarks, AStringLengthBeyondTheFileIsDamageNotAnAllocation) {
  std::string entry;
  put16(entry, 60000);  // a path of 60000 bytes, in a file of a few
  entry += "/a";
  Storage.put(kIndexPath, indexFile(1, entry));
  GlobalBookmarkIndex::View view;
  view.load();
  EXPECT_EQ(view.rowCount(), 0);
  EXPECT_LT(g_largestRequest, 4096u);
}

TEST_F(Bookmarks, ATruncatedIndexKeepsTheEntriesBeforeTheCut) {
  std::string body = indexEntry("/a.epub", {"x"}) + indexEntry("/b.epub", {"y"});
  body.resize(body.size() - 3);
  Storage.put(kIndexPath, indexFile(2, body));
  auto all = entries();
  ASSERT_EQ(all.size(), 1u);
  EXPECT_EQ(all[0].sourcePath, "/a.epub");
  // And so does the next change, which writes a whole file again.
  listBook({"/c.epub", kCache, "C", false}, oneBookmark());
  EXPECT_EQ(Storage.content(kIndexPath).substr(3 + indexEntry("/a.epub", {"x"}).size()).find("/c.epub"), 2u);
  all = entries();
  ASSERT_EQ(all.size(), 2u);
  EXPECT_EQ(all[1].sourcePath, "/c.epub");
}

// A text the heap has no block for: the file may be fine.
TEST_F(Bookmarks, AnIndexTheHeapCannotTakeIsLeftAlone) {
  const std::string longPath = "/" + std::string(200, 'a') + ".epub";
  const std::string file = indexFile(2, indexEntry(longPath, {"x"}) + indexEntry("/b.epub", {"y"}));
  Storage.put(kIndexPath, file);
  {
    const HostLargestFreeBlock tight(64);
    listBook({"/c.epub", kCache, "C", false}, oneBookmark());
    GLOBAL_BOOKMARKS.removeBySourcePath("/b.epub");
    GLOBAL_BOOKMARKS.relocate("/b.epub", "/c.epub", kCache);
    GLOBAL_BOOKMARKS.reconcile();
  }
  EXPECT_EQ(Storage.content(kIndexPath), file);
}

// Closing a book with many bookmarks asked for one block that held them all, on top of the reader's own list of them,
// without asking whether there is one: without one the reader restarts, at every exit from that book. Now they go to
// the card from the reader's list, and the other books' never come into memory.
TEST_F(Bookmarks, ABookWithManyBookmarksAsksForNoBlockThatGrowsWithThem) {
  std::vector<Bookmark> many;
  for (uint16_t page = 0; page < 1000; ++page) many.push_back({1, page, {}});
  g_largestRequest = 0;
  listBook({"/a.epub", kCache, "A", false}, many);
  listBook({"/b.epub", kCache, "B", false}, oneBookmark());
  listBook({"/a.epub", kCache, "A", false}, many);
  EXPECT_LT(g_largestRequest, many.size() * sizeof(Bookmark) / 2);  // the card of this test takes some itself
  const auto all = entries();
  ASSERT_EQ(all.size(), 2u);
  ASSERT_EQ(all[0].bookmarks.size(), 1000u);
  EXPECT_EQ(all[0].bookmarks[999].pageNumber, 999);
  EXPECT_EQ(all[1].bookmarks[0].name, "mine");
}

// More books than the 1,000 that were read back: the list lost the rest, and the next save the file. And what the list
// asks of the heap does not grow with them: every row of 1,500 books is read, up and down, with nothing larger than a
// text.
TEST_F(Bookmarks, AnIndexOfMoreThanAThousandBooksIsWhole) {
  std::string body;
  for (int i = 0; i < 1500; ++i) {
    const std::string n = std::to_string(i);
    body += indexEntry("/" + n + ".epub", {"x" + n, "y" + n});
  }
  Storage.put(kIndexPath, indexFile(1500, body));
  listBook({"/new.epub", kCache, "New", false}, oneBookmark());
  GLOBAL_BOOKMARKS.removeBySourcePath("/700.epub");
  GlobalBookmarkIndex::View view;
  GlobalBookmarkIndex::View::Reader reader(view);
  g_largestRequest = 0;
  view.load();
  const int rows = view.rowCount();
  ASSERT_EQ(rows, 1499 * 3 + 2);
  int wrong = 0;
  const auto check = [&](const int row) {
    const auto at = reader.at(row);
    const int place = row / 3;
    const std::string n = place == 1499 ? "new" : std::to_string(place < 700 ? place : place + 1);
    GlobalBookmarkIndex::Book book;
    Bookmark bookmark;
    const std::string name = place == 1499 ? "mine" : (row % 3 == 1 ? "x" : "y") + n;
    if (!at || at->isHeading != (row % 3 == 0) || !reader.readBook(row, book) || book.sourcePath != "/" + n + ".epub" ||
        reader.readBookmark(row, bookmark) == at->isHeading || (!at->isHeading && bookmark.name != name)) {
      ++wrong;
    }
  };
  for (int row = 0; row < rows; ++row) check(row);
  for (int row = rows - 1; row >= 0; row -= 7) check(row);
  for (int i = 0; i < 200; ++i) check(i * 1009 % rows);
  EXPECT_EQ(wrong, 0);
  EXPECT_LE(g_largestRequest, 2048u);  // what the file is read through
  EXPECT_LE(sizeof(view), 600u);
  // A jump to any row reads on from a book not far before it, not from the start of the file.
  size_t mostReads = 0;
  for (int row = 0; row < rows; row += 3) {
    GlobalBookmarkIndex::View::Reader fresh(view);
    const size_t before = HalFile::reads;
    fresh.at(row);
    mostReads = std::max(mostReads, HalFile::reads - before);
  }
  EXPECT_LT(mostReads, 250u);  // 32 books of 1,500
  EXPECT_FALSE(view.find("/700.epub", 0));
  EXPECT_EQ(view.find("/701.epub", 0), 700 * 3 + 1);
  EXPECT_EQ(view.find("/new.epub", 0), rows - 1);
}

// As a store that cannot be opened: every book's bookmarks were at stake here.
namespace {
// The books of the index that 2.58 reads, which takes an entry of more than 1,000 bookmarks for damage: it has those
// before it, and its next save writes no other.
std::vector<std::string> booksOlderFirmwareReads() {
  const std::string file = Storage.content(kIndexPath);
  size_t at = 1;
  const auto next16 = [&] {
    const auto value =
        static_cast<uint16_t>(static_cast<uint8_t>(file.at(at)) | static_cast<uint8_t>(file.at(at + 1)) << 8);
    at += 2;
    return value;
  };
  std::vector<std::string> books;
  for (uint16_t left = next16(); left > 0; --left) {
    std::string texts[3];
    for (std::string& text : texts) {
      const uint16_t length = next16();
      text = file.substr(at, length);
      at += length;
    }
    ++at;
    const uint16_t bookmarks = next16();
    if (bookmarks > 1000) break;
    books.push_back(texts[0]);
    for (uint16_t i = 0; i < bookmarks; ++i) {
      at += 4;
      const uint16_t length = next16();
      at += length;
    }
  }
  return books;
}
std::vector<Bookmark> someBookmarks(const size_t count) {
  std::vector<Bookmark> bookmarks;
  for (size_t i = 0; i < count; ++i) bookmarks.push_back({1, static_cast<uint16_t>(i), i % 2 == 0 ? "named" : ""});
  return bookmarks;
}
}  // namespace

// Behind all others, a book older firmware does not read costs no other book.
TEST_F(Bookmarks, ABookWithMoreBookmarksThanOlderFirmwareTakesComesLast) {
  std::map<std::string, size_t> wanted;
  const struct {
    const char* path;
    size_t bookmarks;
  } kSteps[] = {{"/a", 3},      {"/big", 1001}, {"/b", 1000}, {"/huge", 2500}, {"/c", 1},   {"/a", 4},
                {"/big", 1002}, {"/huge", 7},   {"/c", 1200}, {"/d", 2},       {"/big", 0}, {"/big", 2},
                {"/c", 1201},   {"/b", 0},      {"/a", 1500}, {"/c", 0},       {"/a", 0}};
  for (const auto& step : kSteps) {
    SCOPED_TRACE(std::string(step.path) + ", " + std::to_string(step.bookmarks));
    listBook({step.path, kCache, "T", false}, someBookmarks(step.bookmarks));
    if (step.bookmarks == 0) {
      wanted.erase(step.path);
    } else {
      wanted[step.path] = step.bookmarks;
    }
    std::map<std::string, size_t> all;
    for (const Entry& entry : entries()) {
      all[entry.sourcePath] = entry.bookmarks.size();
      EXPECT_EQ(entry.bookmarks, someBookmarks(entry.bookmarks.size()));
    }
    EXPECT_EQ(all, wanted);
    std::set<std::string> small;
    for (const auto& [path, count] : wanted) {
      if (count <= 1000) small.insert(path);
    }
    const auto older = booksOlderFirmwareReads();
    EXPECT_EQ(std::set<std::string>(older.begin(), older.end()), small);
  }
}

TEST_F(Bookmarks, AnIndexThatCannotBeOpenedIsNotSavedOver) {
  const std::string file = indexFile(1, indexEntry("/a.epub", {"mine"}));
  Storage.put(kIndexPath, file);
  Storage.failOpen.insert(kIndexPath);
  listBook({"/b.epub", kCache, "B", false}, oneBookmark());
  EXPECT_EQ(Storage.content(kIndexPath), file);
  Storage.failOpen.clear();
  EXPECT_TRUE(GLOBAL_BOOKMARKS.hasAny());  // and what the failure said is not remembered
}

// Nor is one the card gave an error for remembered as "no bookmarks".
TEST_F(Bookmarks, AnIndexTheCardDoesNotFindForAnErrorIsLookedForAgain) {
  Storage.put(kIndexPath, indexFile(1, indexEntry("/a.epub", {"mine"})));
  Storage.failOpen.insert(kIndexPath);
  Storage.failLookup.insert(kIndexPath);
  EXPECT_FALSE(GLOBAL_BOOKMARKS.hasAny());
  Storage.failOpen.clear();
  Storage.failLookup.clear();
  EXPECT_TRUE(GLOBAL_BOOKMARKS.hasAny());
}

// The list of all bookmarks said "SD card error" for a change the index had already.
TEST_F(Bookmarks, AChangeTheIndexHasAlreadyIsNoCardError) {
  const std::string file = indexFile(1, indexEntry("/a.epub", {"mine"}));
  Storage.put(kIndexPath, file);
  EXPECT_TRUE(GLOBAL_BOOKMARKS.putPrepared(GLOBAL_BOOKMARKS.prepareRemoval("/gone.epub")));
  EXPECT_TRUE(GLOBAL_BOOKMARKS.putPrepared(GLOBAL_BOOKMARKS.prepareFromCard({"/b.epub", kCache, "B", false})));
  EXPECT_EQ(Storage.content(kIndexPath), file);

  Storage.failOpen.insert(kIndexPath);
  EXPECT_FALSE(GLOBAL_BOOKMARKS.putPrepared(GLOBAL_BOOKMARKS.prepareRemoval("/a.epub"))) << "not read";
  Storage.failOpen.clear();
  Storage.writeBudget = 1;
  EXPECT_FALSE(GLOBAL_BOOKMARKS.putPrepared(GLOBAL_BOOKMARKS.prepareRemoval("/a.epub"))) << "not written";
  Storage.writeBudget = -1;
  EXPECT_FALSE(FailedSaves::take()) << "the screen says it";
  EXPECT_EQ(Storage.content(kIndexPath), file);
  EXPECT_TRUE(GLOBAL_BOOKMARKS.putPrepared(GLOBAL_BOOKMARKS.prepareRemoval("/a.epub")));
  EXPECT_FALSE(GLOBAL_BOOKMARKS.hasAny());
}

// The new file is written, and the card does not take the rename.
TEST_F(Bookmarks, AnIndexThatIsNotPutInPlaceSaysSo) {
  const std::string file = indexFile(1, indexEntry("/a.epub", {"mine"}));
  Storage.put(kIndexPath, file);
  ASSERT_TRUE(prepareBook({"/b.epub", kCache, "B", false}, oneBookmark()));
  Storage.failRenameTo.insert(kIndexPath);
  EXPECT_FALSE(GLOBAL_BOOKMARKS.put());
  Storage.failRenameTo.clear();
  EXPECT_EQ(entries().size(), 1u);
  ASSERT_TRUE(prepareBook({"/b.epub", kCache, "B", false}, oneBookmark()));
  EXPECT_TRUE(GLOBAL_BOOKMARKS.put());
  EXPECT_EQ(entries().size(), 2u);
}

TEST_F(Bookmarks, AFailedIndexSaveKeepsTheFileItWouldHaveReplaced) {
  const std::string file = indexFile(1, indexEntry("/a.epub", {"x"}));
  Storage.put(kIndexPath, file);
  Storage.writeBudget = 4;
  listBook({"/b.epub", kCache, "B", false}, oneBookmark());
  EXPECT_EQ(Storage.content(kIndexPath), file);
  EXPECT_FALSE(Storage.exists("/.crosspoint/global_bookmarks.bin.part"));
}

// The other books stay as they are, byte for byte, wherever the changed one stands.
TEST_F(Bookmarks, AChangeToOneBookLeavesTheOthersAsTheyWere) {
  const std::string a = indexEntry("/a.epub", {"a1", ""});
  const std::string b = indexEntry("/b.epub", {"b1"});
  const std::string c = indexEntry("/c.epub", {"c1", "c2", "c3"});
  const std::vector<Bookmark> two = {{1, 0, "n1"}, {1, 1, "n2"}};
  const struct {
    std::string path, changed, removed;
  } cases[] = {{"/a.epub", indexEntry("/a.epub", {"n1", "n2"}) + b + c, b + c},
               {"/b.epub", a + indexEntry("/b.epub", {"n1", "n2"}) + c, a + c},
               {"/c.epub", a + b + indexEntry("/c.epub", {"n1", "n2"}), a + b}};
  for (const auto& test : cases) {
    Storage.put(kIndexPath, indexFile(3, a + b + c));
    listBook({test.path, kCache, "Title of " + test.path, false}, two);
    EXPECT_EQ(Storage.content(kIndexPath), indexFile(3, test.changed)) << test.path;
    Storage.put(kIndexPath, indexFile(3, a + b + c));
    listBook({test.path, kCache, "", false}, {});
    EXPECT_EQ(Storage.content(kIndexPath), indexFile(2, test.removed)) << test.path;
  }
}

TEST_F(Bookmarks, ABookThatMovesKeepsItsTitleAndBookmarks) {
  const std::string a = indexEntry("/a.epub", {"a1"});
  const std::string c = indexEntry("/c.epub", {"c1"});
  Storage.put(kIndexPath, indexFile(3, a + indexEntry("/b.epub", {"b1", "b2"}) + c));
  GLOBAL_BOOKMARKS.relocate("/b.epub", "/folder/new.epub", "/.crosspoint/epub_2");
  auto all = entries();
  ASSERT_EQ(all.size(), 3u);
  EXPECT_EQ(all[1].sourcePath, "/folder/new.epub");
  EXPECT_EQ(all[1].cacheDir, "/.crosspoint/epub_2");
  EXPECT_EQ(all[1].title, "Title of /b.epub");
  ASSERT_EQ(all[1].bookmarks.size(), 2u);
  EXPECT_EQ(all[1].bookmarks[1].name, "b2");
  EXPECT_EQ(all[2].bookmarks[0].name, "c1");

  // Onto the path of a book that was replaced: one entry a path.
  GLOBAL_BOOKMARKS.relocate("/folder/new.epub", "/a.epub", kCache);
  all = entries();
  ASSERT_EQ(all.size(), 2u);
  EXPECT_EQ(all[0].sourcePath, "/a.epub");
  EXPECT_EQ(all[0].bookmarks.size(), 2u);
  const std::string before = Storage.content(kIndexPath);
  GLOBAL_BOOKMARKS.relocate("/not-indexed.epub", "/x.epub", kCache);
  EXPECT_EQ(Storage.content(kIndexPath), before);
}

// The books that are gone from the card go from the list, first, last and side by side.
TEST_F(Bookmarks, ReconcileDropsTheBooksThatAreGone) {
  std::string body;
  for (const char* name : {"/1", "/2", "/3", "/4", "/5", "/6"}) body += indexEntry(name, {name});
  Storage.put(kIndexPath, indexFile(6, body));
  Storage.putFolder(kCache);
  for (const char* name : {"/2", "/5"}) Storage.put(name, "book");
  EXPECT_TRUE(GLOBAL_BOOKMARKS.reconcile());
  EXPECT_EQ(Storage.content(kIndexPath), indexFile(2, indexEntry("/2", {"/2"}) + indexEntry("/5", {"/5"})));
  EXPECT_FALSE(GLOBAL_BOOKMARKS.reconcile());
  EXPECT_FALSE(Storage.exists("/.crosspoint/global_bookmarks.bin.part"));
}

// However many there are, and with a stay between each two that go: a list of what stays was held for the writing.
TEST_F(Bookmarks, ReconcileAsksForNoMoreWithMoreBooks) {
  std::string body;
  std::string kept;
  Storage.putFolder(kCache);
  for (int i = 0; i < 1200; ++i) {
    const std::string path = "/" + std::to_string(i);
    body += indexEntry(path, {"x"});
    if (i % 2 == 0) continue;
    Storage.put(path, "book");
    kept += indexEntry(path, {"x"});
  }
  Storage.put(kIndexPath, indexFile(1200, body));
  EXPECT_TRUE(GLOBAL_BOOKMARKS.reconcile());
  EXPECT_EQ(Storage.content(kIndexPath), indexFile(600, kept));
}

// All gone: an index without entries, which hasAny() knows without the card.
TEST_F(Bookmarks, ReconcileOfBooksThatAreAllGoneLeavesNone) {
  Storage.put(kIndexPath, indexFile(2, indexEntry("/1", {"x"}) + indexEntry("/2", {"y"})));
  EXPECT_TRUE(GLOBAL_BOOKMARKS.reconcile());
  EXPECT_EQ(Storage.content(kIndexPath), indexFile(0, ""));
  EXPECT_FALSE(GLOBAL_BOOKMARKS.hasAny());
}

// A write the card refuses leaves the index as it was.
TEST_F(Bookmarks, AFailedReconcileKeepsTheFile) {
  const std::string file = indexFile(3, indexEntry("/1", {"x"}) + indexEntry("/2", {"y"}) + indexEntry("/3", {"z"}));
  Storage.put(kIndexPath, file);
  Storage.putFolder(kCache);
  Storage.put("/3", "book");
  Storage.writeBudget = 10;
  EXPECT_FALSE(GLOBAL_BOOKMARKS.reconcile());
  EXPECT_EQ(Storage.content(kIndexPath), file);
  EXPECT_FALSE(Storage.exists("/.crosspoint/global_bookmarks.bin.part"));
}

// exists() says no for a card error too. The book's bookmarks would be off the list until it is opened again.
TEST_F(Bookmarks, ReconcileKeepsABookTheCardGaveAnErrorFor) {
  const std::string file = indexFile(1, indexEntry("/a.epub", {"x"}));
  Storage.put(kIndexPath, file);
  Storage.putFolder(kCache);
  Storage.failLookup.insert("/a.epub");
  EXPECT_FALSE(GLOBAL_BOOKMARKS.reconcile());
  EXPECT_EQ(Storage.content(kIndexPath), file);

  // The same for the book's cache folder.
  Storage.put("/a.epub", "book");
  Storage.failLookup = {HalStorage::key(kCache)};
  EXPECT_FALSE(GLOBAL_BOOKMARKS.reconcile());
  EXPECT_EQ(Storage.content(kIndexPath), file);
}

// A screen draws from the file, and the file may only change under its render lock: the new one is written first,
// beside the old one, and put in place in a second step.
TEST_F(Bookmarks, AChangeInTwoStepsShowsWithTheSecond) {
  listBook({"/a.epub", kCache, "A", false}, oneBookmark());
  const auto before = Storage.content(kIndexPath);
  auto two = oneBookmark();
  two.push_back(two.front());
  ASSERT_TRUE(prepareBook({"/a.epub", kCache, "A", false}, two));
  EXPECT_EQ(Storage.content(kIndexPath), before);
  GLOBAL_BOOKMARKS.put();
  EXPECT_EQ(entries()[0].bookmarks.size(), 2u);
  EXPECT_FALSE(prepareBook({"/not-indexed.epub", kCache, "", false}, {}));
  EXPECT_FALSE(Storage.exists("/.crosspoint/global_bookmarks.bin.part"));
}

// The home screen's list: a heading per book, then its bookmarks; a book without any takes no row.
TEST_F(Bookmarks, EachBookIsAHeadingAndItsBookmarks) {
  Storage.put(kIndexPath, indexFile(4, indexEntry("/none.epub", {}) + indexEntry("/two.epub", {"", ""}) +
                                           indexEntry("/gone.epub", {}) + indexEntry("/one.epub", {""})));
  GlobalBookmarkIndex::View view;
  GlobalBookmarkIndex::View::Reader reader(view);
  EXPECT_EQ(view.rowCount(), 0);
  EXPECT_FALSE(reader.at(0));
  view.load();
  ASSERT_EQ(view.rowCount(), 5);
  const struct {
    std::string book;
    bool heading;
    size_t bookmark;
  } expected[] = {{"/two.epub", true, 0},
                  {"/two.epub", false, 0},
                  {"/two.epub", false, 1},
                  {"/one.epub", true, 0},
                  {"/one.epub", false, 0}};
  for (int i = 0; i < 5; ++i) {
    const auto row = reader.at(i);
    ASSERT_TRUE(row) << i;
    GlobalBookmarkIndex::Book book;
    EXPECT_TRUE(reader.readBook(i, book));
    EXPECT_EQ(book.sourcePath, expected[i].book) << i;
    EXPECT_EQ(row->isHeading, expected[i].heading) << i;
    EXPECT_EQ(row->bookmarkIndex, expected[i].bookmark) << i;
    if (!row->isHeading) {
      EXPECT_EQ(view.find(expected[i].book, row->bookmarkIndex), i);
    }
  }
  EXPECT_NE(reader.at(0)->book, reader.at(4)->book);
  EXPECT_EQ(reader.at(0)->book, reader.at(2)->book);
  EXPECT_FALSE(reader.at(-1));
  EXPECT_FALSE(reader.at(5));
  EXPECT_FALSE(view.find("/two.epub", 2));
  EXPECT_FALSE(view.find("/none.epub", 0));
  EXPECT_FALSE(view.find("/unknown.epub", 0));
}

// A reader keeps its place in the file from one row to the next. After a change that place is another book's.
TEST_F(Bookmarks, AReaderStartsAnewAfterTheIndexChanged) {
  Storage.put(kIndexPath, indexFile(3, indexEntry("/a.epub", {"a0", "a1"}) + indexEntry("/b.epub", {"b0"}) +
                                           indexEntry("/c.epub", {"c0"})));
  GlobalBookmarkIndex::View view;
  GlobalBookmarkIndex::View::Reader reader(view);
  view.load();
  Bookmark bookmark;
  ASSERT_TRUE(reader.readBookmark(4, bookmark));
  EXPECT_EQ(bookmark.name, "b0");
  reader.close();
  GLOBAL_BOOKMARKS.removeBySourcePath("/a.epub");
  view.load();
  EXPECT_EQ(view.rowCount(), 4);
  ASSERT_TRUE(reader.readBookmark(3, bookmark));
  EXPECT_EQ(bookmark.name, "c0");
  EXPECT_FALSE(reader.at(4));
}

// The card gives nothing for a row: no row, and the next try is a new one.
TEST_F(Bookmarks, ARowTheCardDoesNotGiveIsNone) {
  Storage.put(kIndexPath, indexFile(1, indexEntry("/a.epub", {"a0"})));
  GlobalBookmarkIndex::View view;
  GlobalBookmarkIndex::View::Reader reader(view);
  view.load();
  Storage.failOpen.insert(kIndexPath);
  EXPECT_FALSE(reader.at(1));
  Storage.failOpen.clear();
  EXPECT_TRUE(reader.at(1));
}

// A card error in the middle of the index: the rows before it would pass for all there are.
TEST_F(Bookmarks, AnIndexTheCardBreaksOffHasNoRows) {
  const std::string first = indexEntry("/a.epub", {"a0", "a1"});
  Storage.put(kIndexPath, indexFile(2, first + indexEntry("/b.epub", {"b0"})));
  const NoBuffers unbuffered;
  GlobalBookmarkIndex::View view;
  HalFile::failReadsFrom = static_cast<long>(3 + first.size());
  view.load();
  EXPECT_EQ(view.rowCount(), 0);
  EXPECT_FALSE(view.wasRead());
  HalFile::failReadsFrom = -1;
  view.load();
  EXPECT_EQ(view.rowCount(), 5);
  EXPECT_TRUE(view.wasRead());
}

// A text read into a string that held a shorter one takes twice that one's room when that is more: what the heap is
// asked about is what is then taken.
TEST_F(Bookmarks, ATextThatFollowsAShorterOneAsksForAllItTakes) {
  const std::string path = "/" + std::string(200, 'a');
  const std::string longer = "/" + std::string(250, 'b');
  Storage.put(kIndexPath, indexFile(2, indexEntry(path, {"x"}) + indexEntry(longer, {"y"})));
  constexpr size_t kBlock = 340;  // enough for the longer path, not for twice the shorter one
  const HostLargestFreeBlock tight(kBlock);
  const NoBuffers unbuffered;
  GlobalBookmarkIndex::View view;
  g_largestRequest = 0;
  view.load();
  EXPECT_LE(g_largestRequest, kBlock);
}

// Rows are read in any order: back up the list, across books, one twice.
TEST_F(Bookmarks, ABookmarkReadsTheSameInAnyOrder) {
  Storage.put(kIndexPath,
              indexFile(2, indexEntry("/a.epub", {"a0", "a1", "a2"}) + indexEntry("/b.epub", {"b0", "b1"})));
  GlobalBookmarkIndex::View view;
  GlobalBookmarkIndex::View::Reader reader(view);
  view.load();
  const std::string names[] = {"", "a0", "a1", "a2", "", "b0", "b1"};
  for (const int row : {3, 1, 2, 2, 6, 3, 5, 6}) {
    Bookmark bookmark;
    ASSERT_TRUE(reader.readBookmark(row, bookmark)) << row;
    EXPECT_EQ(bookmark.name, names[row]);
    if (row == 2) reader.close();
  }
  Bookmark bookmark;
  EXPECT_FALSE(reader.readBookmark(0, bookmark)) << "a heading";
  EXPECT_FALSE(reader.readBookmark(7, bookmark));
}

TEST_F(Bookmarks, HasAnyAnswersFromTheFile) {
  Storage.put(kIndexPath, indexFile(1, indexEntry("/a.epub", {"x"})));
  EXPECT_TRUE(GLOBAL_BOOKMARKS.hasAny());
}

TEST_F(Bookmarks, HasAnyFindsNoFileEmpty) { EXPECT_FALSE(GLOBAL_BOOKMARKS.hasAny()); }

// Home asks on every entry: the header is read once, and the answer stands until a save changes it.
TEST_F(Bookmarks, HasAnyReadsTheFileOnce) {
  Storage.put(kIndexPath, indexFile(1, indexEntry("/a.epub", {"x"})));
  EXPECT_TRUE(GLOBAL_BOOKMARKS.hasAny());
  Storage.reset();  // behind the index's back: not read again
  EXPECT_TRUE(GLOBAL_BOOKMARKS.hasAny());
  GLOBAL_BOOKMARKS.forgetFileState();
  EXPECT_FALSE(GLOBAL_BOOKMARKS.hasAny());
}

// A save that fails may leave the old file or a half-done replace: the next answer comes from the card.
TEST_F(Bookmarks, HasAnyRereadsAfterAFailedSave) {
  EXPECT_FALSE(GLOBAL_BOOKMARKS.hasAny());
  Storage.writeBudget = 4;
  listBook({"/a.epub", kCache, "A", false}, oneBookmark());
  EXPECT_FALSE(GLOBAL_BOOKMARKS.hasAny());
}

TEST_F(Bookmarks, HasAnyFollowsAnUpdate) {
  EXPECT_FALSE(GLOBAL_BOOKMARKS.hasAny());
  listBook({"/a.epub", kCache, "A", false}, oneBookmark());
  EXPECT_TRUE(GLOBAL_BOOKMARKS.hasAny());
  GLOBAL_BOOKMARKS.removeBySourcePath("/a.epub");
  EXPECT_FALSE(GLOBAL_BOOKMARKS.hasAny());
}

// A save cut off between the two renames leaves the only copy aside: it comes back, and saving still works.
TEST_F(Bookmarks, AReplaceCutOffHalfWayIsPickedUp) {
  const std::string file = indexFile(1, indexEntry("/a.epub", {"x"}));
  Storage.put(std::string(kIndexPath) + ".old", file);
  EXPECT_EQ(entries().size(), 1u);
  listBook({"/b.epub", kCache, "B", false}, oneBookmark());
  EXPECT_EQ(entries().size(), 2u);
}

// ---- One book's store

TEST_F(Bookmarks, AStoreReadsBackWhatWasSaved) {
  BookmarkStore store;
  store.load(kCache);
  store.toggle(5, 6);
  store.rename(0, "named");
  store.save();
  BookmarkStore again;
  again.load(kCache);
  ASSERT_EQ(allOf(again).size(), 1u);
  EXPECT_EQ(allOf(again)[0].pageNumber, 6);
  EXPECT_EQ(allOf(again)[0].name, "named");
}

TEST_F(Bookmarks, AStoreFromTheFirstFormatReads) {
  std::string file(1, '\x01');
  put16(file, 1);
  put16(file, 7);
  put16(file, 8);
  Storage.put(kStorePath, file);
  BookmarkStore store;
  store.load(kCache);
  ASSERT_EQ(allOf(store).size(), 1u);
  EXPECT_EQ(allOf(store)[0].spineIndex, 7);
}

TEST_F(Bookmarks, AStoreCountBeyondTheFileAsksForNoMoreThanTheFileHolds) {
  std::string body;
  putBookmark(body, 1, 2, "x");
  Storage.put(kStorePath, storeFile(1000, body));
  BookmarkStore store;
  store.load(kCache);
  EXPECT_LT(g_largestRequest, 4096u);
}

TEST_F(Bookmarks, ATruncatedStoreKeepsTheBookmarksBeforeTheCut) {
  std::string body;
  putBookmark(body, 1, 2, "kept");
  putBookmark(body, 3, 4, "lost");
  body.resize(body.size() - 2);
  Storage.put(kStorePath, storeFile(2, body));
  BookmarkStore store;
  store.load(kCache);
  ASSERT_EQ(allOf(store).size(), 1u);
  EXPECT_EQ(allOf(store)[0].name, "kept");
}

// After a step back to an older firmware.
TEST_F(Bookmarks, AStoreOfANewerVersionIsNotSavedOver) {
  std::string body;
  putBookmark(body, 1, 2, "theirs");
  const std::string file = storeFile(1, body, bookmark_file::kStarsVersion + 1);
  Storage.put(kStorePath, file);
  BookmarkStore store;
  store.load(kCache);
  EXPECT_TRUE(store.isEmpty());
  EXPECT_FALSE(store.wasRead());
  store.toggle(9, 9);
  store.save();
  EXPECT_EQ(Storage.content(kStorePath), file);
}

TEST_F(Bookmarks, AStoreTheHeapCannotTakeIsNotSavedOver) {
  std::string body;
  putBookmark(body, 1, 2, "a name that needs a block of its own");
  const std::string file = storeFile(1, body);
  Storage.put(kStorePath, file);
  BookmarkStore store;
  {
    const HostLargestFreeBlock tight(8);
    store.load(kCache);
  }
  store.toggle(9, 9);
  store.save();
  EXPECT_EQ(Storage.content(kStorePath), file);
}

// A card that fails to open the file says nothing about what is in it. It was taken for a book without bookmarks, and
// the next star wrote a list of one over them all.
TEST_F(Bookmarks, AStoreThatCannotBeOpenedIsNotSavedOver) {
  std::string body;
  putBookmark(body, 1, 2, "mine");
  const std::string file = storeFile(1, body);
  Storage.put(kStorePath, file);
  BookmarkStore store;
  Storage.failOpen.insert(kStorePath);
  store.load(kCache);
  Storage.failOpen.clear();
  store.toggle(9, 9);
  store.save();
  EXPECT_EQ(Storage.content(kStorePath), file);
}

TEST_F(Bookmarks, AStoreTheCardDoesNotFindForAnErrorIsNotSavedOver) {
  std::string body;
  putBookmark(body, 1, 2, "mine");
  const std::string file = storeFile(1, body);
  Storage.put(kStorePath, file);
  BookmarkStore store;
  Storage.failOpen.insert(kStorePath);
  Storage.failLookup.insert(kStorePath);
  store.load(kCache);
  Storage.failOpen.clear();
  Storage.failLookup.clear();
  store.toggle(9, 9);
  store.save();
  EXPECT_EQ(Storage.content(kStorePath), file);
}

// Back on an older firmware after a newer one: what it cannot read is not nothing.
TEST_F(Bookmarks, AStoreOfANewerFirmwareIsNotSavedOver) {
  std::string body;
  putBookmark(body, 1, 2, "mine");
  const std::string file = storeFile(1, body, '\x7F');
  Storage.put(kStorePath, file);
  BookmarkStore store;
  store.load(kCache);
  EXPECT_FALSE(store.wasRead());
  store.toggle(9, 9);
  EXPECT_FALSE(store.isSaveDue());
  store.save();
  EXPECT_EQ(Storage.content(kStorePath), file);
}

TEST_F(Bookmarks, AnIndexOfANewerFirmwareIsNotSavedOver) {
  std::string file = indexFile(1, indexEntry("/a.epub", {"mine"}));
  file[0] = '\x7F';
  Storage.put(kIndexPath, file);
  listBook({"/b.epub", kCache, "B", false}, oneBookmark());
  GLOBAL_BOOKMARKS.removeBySourcePath("/a.epub");
  GLOBAL_BOOKMARKS.reconcile();
  EXPECT_EQ(Storage.content(kIndexPath), file);
}

// The same for a read that fails inside the file, at its first byte or after some of the bookmarks: damage ends the
// file or says something impossible, and what a card did not give is neither.
TEST_F(Bookmarks, AStoreThatCannotBeReadIsNotSavedOver) {
  std::string body;
  putBookmark(body, 1, 2, "mine");
  putBookmark(body, 3, 4, "too");
  const std::string file = storeFile(2, body);
  const NoBuffers unbuffered;
  for (long from = 0;; from++) {
    Storage.put(kStorePath, file);
    BookmarkStore store;
    HalFile::failedReads = 0;
    HalFile::failReadsFrom = from;
    store.load(kCache);
    HalFile::failReadsFrom = -1;
    if (HalFile::failedReads == 0) {  // past the start of the last read
      EXPECT_GT(from, 2 * static_cast<long>(bookmark_file::kMinRecordBytes));
      break;
    }
    store.toggle(9, 9);
    store.save();
    EXPECT_EQ(Storage.content(kStorePath), file) << "reads failed from byte " << from;
  }
}

TEST_F(Bookmarks, AnIndexThatCannotBeReadIsNotSavedOver) {
  const std::string file = indexFile(2, indexEntry("/a.epub", {"mine"}) + indexEntry("/c.epub", {"too"}));
  const NoBuffers unbuffered;
  for (long from = 0;; from++) {
    Storage.put(kIndexPath, file);
    HalFile::failedReads = 0;
    HalFile::failReadsFrom = from;
    listBook({"/b.epub", kCache, "B", false}, oneBookmark());
    HalFile::failReadsFrom = -1;
    if (HalFile::failedReads == 0) {
      EXPECT_GT(from, static_cast<long>(file.size() / 2));
      break;
    }
    EXPECT_EQ(Storage.content(kIndexPath), file) << "reads failed from byte " << from;
  }
}

// Leaving a book lists its bookmarks in the index, and a book that has none is dropped from it. A store that was not
// read has none to list, and says nothing about the book.
TEST_F(Bookmarks, AStoreThatWasNotReadLeavesTheIndexAlone) {
  std::string body;
  putBookmark(body, 1, 2, "a name that needs a block of its own");
  const std::string index = indexFile(1, indexEntry("/a.epub", {"mine"}));
  for (const bool cardFails : {true, false}) {
    Storage.put(kStorePath, storeFile(1, body));
    Storage.put(kIndexPath, index);
    if (cardFails) Storage.failOpen.insert(kStorePath);
    {
      const HostLargestFreeBlock tight(cardFails ? 200 * 1024 : 8);
      GLOBAL_BOOKMARKS.listOpenBook({"/a.epub", kCache, "A", false});
    }
    Storage.failOpen.clear();
    EXPECT_EQ(Storage.content(kIndexPath), index) << (cardFails ? "card" : "memory");
  }
}

TEST_F(Bookmarks, ABookWithoutBookmarksTakesItsFirst) {
  BookmarkStore store;
  store.load(kCache);
  store.toggle(9, 9);
  store.save();
  EXPECT_NE(Storage.content(kStorePath), "<none>");
}

TEST_F(Bookmarks, AFailedStoreSaveKeepsTheFileItWouldHaveReplaced) {
  std::string body;
  putBookmark(body, 1, 2, "mine");
  const std::string file = storeFile(1, body);
  Storage.put(kStorePath, file);
  BookmarkStore store;
  store.load(kCache);
  store.toggle(9, 9);
  Storage.writeBudget = 3;
  store.save();
  EXPECT_EQ(Storage.content(kStorePath), file);
  EXPECT_FALSE(Storage.exists("/.crosspoint/epub_1/bookmarks.bin.part"));
}

// ---- When the reader saves a star: at its next idle moment, not only when the book closes

TEST_F(Bookmarks, AStarIsDueForSavingUntilItIsOnTheCard) {
  BookmarkStore store;
  store.load(kCache);
  EXPECT_FALSE(store.isSaveDue());
  store.toggle(1, 2);
  EXPECT_TRUE(store.isSaveDue());
  store.save();
  EXPECT_FALSE(store.isSaveDue());

  // The last star taken off leaves an empty list, and a file that still has the star.
  store.toggle(1, 2);
  ASSERT_TRUE(store.isEmpty());
  EXPECT_TRUE(store.isSaveDue());
  store.save();
  BookmarkStore again;
  again.load(kCache);
  EXPECT_TRUE(again.isEmpty());
  EXPECT_FALSE(again.isSaveDue());
}

// An idle reader asks on every pass of its loop: a full card would be written to without end.
TEST_F(Bookmarks, ASaveTheCardRefusedIsDueAgainWithTheNextChangeOnly) {
  BookmarkStore store;
  store.load(kCache);
  store.toggle(1, 2);
  Storage.writeBudget = 3;
  store.save();
  EXPECT_TRUE(store.isDirty());
  EXPECT_FALSE(store.isSaveDue());

  Storage.writeBudget = -1;
  store.toggle(3, 4);
  EXPECT_TRUE(store.isSaveDue());
  store.save();
  EXPECT_FALSE(store.isDirty());
  BookmarkStore again;
  again.load(kCache);
  EXPECT_EQ(allOf(again).size(), 2u);
}

// Closing the book, or a restart, tries once more whatever came of it before.
TEST_F(Bookmarks, ASaveTheCardRefusedIsTriedAgainWhenAskedFor) {
  BookmarkStore store;
  store.load(kCache);
  store.toggle(1, 2);
  Storage.writeBudget = 3;
  store.save();
  Storage.writeBudget = -1;
  store.save();
  BookmarkStore again;
  again.load(kCache);
  EXPECT_TRUE(again.has(1, 2));
}

TEST_F(Bookmarks, AStoreThatMayNotBeSavedIsNeverDue) {
  std::string body;
  putBookmark(body, 1, 2, "mine");
  Storage.put(kStorePath, storeFile(1, body));
  BookmarkStore store;
  Storage.failOpen.insert(kStorePath);
  store.load(kCache);
  Storage.failOpen.clear();
  EXPECT_FALSE(store.toggle(9, 9)) << "a star that could never be saved is not taken";
  EXPECT_FALSE(store.has(9, 9));
  EXPECT_TRUE(store.takeSaveFailure());
  EXPECT_FALSE(store.isDirty());
  EXPECT_FALSE(store.isSaveDue());
}

// As many as the count in the file can say. The next one is refused, and not taken and then lost.
TEST_F(Bookmarks, ABookWithAllTheStarsAFileHoldsKeepsSavingItsChanges) {
  std::string body;
  for (size_t i = 0; i < bookmark_file::kMostStars; ++i) putBookmark(body, 1, static_cast<uint16_t>(i), {});
  Storage.put(kStorePath, storeFile(UINT16_MAX, body));
  BookmarkStore store;
  store.load(kCache);
  ASSERT_EQ(store.count(), bookmark_file::kMostStars);

  EXPECT_FALSE(store.toggle(2, 0));
  EXPECT_FALSE(store.has(2, 0));
  EXPECT_TRUE(store.takeSaveFailure());
  EXPECT_FALSE(store.isDirty());

  EXPECT_FALSE(store.toggle(1, 7));  // one taken off makes room for another
  EXPECT_TRUE(store.toggle(2, 0));
  EXPECT_TRUE(store.save());
  BookmarkStore again;
  again.load(kCache);
  EXPECT_EQ(again.count(), bookmark_file::kMostStars);
  EXPECT_FALSE(again.has(1, 7));
  EXPECT_TRUE(again.has(2, 0));
}

// ---- What finds a starred page's text again (version 3)

TEST_F(Bookmarks, AStoreKeepsEachStarsAnchor) {
  BookmarkStore store;
  store.load(kCache);
  ASSERT_TRUE(store.toggle(5, 6, anchorOf(0xC0FFEEu, 41, kXPath)));
  store.toggle(7, 8);  // a TXT-style star: nothing to find it by but its page
  store.save();
  BookmarkStore again;
  again.load(kCache);
  ASSERT_EQ(allOf(again).size(), 2u);
  ASSERT_EQ(anchorsOf(again).size(), 2u);
  EXPECT_EQ(anchorsOf(again)[0].layout, 0xC0FFEEu);
  EXPECT_EQ(anchorsOf(again)[0].pageCount, 41);
  EXPECT_EQ(anchorsOf(again)[0].xpath, kXPath);
  EXPECT_EQ(anchorsOf(again)[1].layout, 0u);
  EXPECT_TRUE(anchorsOf(again)[1].xpath.empty());
}

TEST_F(Bookmarks, AStoreFromTheSecondFormatReadsWithoutAnchorsAndKeepsItsNames) {
  std::string body;
  putBookmark(body, 1, 2, "first");
  putBookmark(body, 3, 4, "second");
  Storage.put(kStorePath, storeFile(2, body));
  BookmarkStore store;
  store.load(kCache);
  ASSERT_EQ(allOf(store).size(), 2u);
  ASSERT_EQ(anchorsOf(store).size(), 2u);
  EXPECT_EQ(allOf(store)[1].name, "second");
  EXPECT_EQ(anchorsOf(store)[1].layout, 0u);
  EXPECT_TRUE(anchorsOf(store)[1].xpath.empty());

  // Written back in the new format, and still the same two.
  EXPECT_EQ(editStar(store, 0, [](Bookmark&, StarAnchor&) {}), BookmarkStore::Written::Yes);
  EXPECT_EQ(Storage.content(kStorePath)[0], '\x04');
  BookmarkStore again;
  again.load(kCache);
  ASSERT_EQ(allOf(again).size(), 2u);
  EXPECT_EQ(allOf(again)[0].name, "first");
}

TEST_F(Bookmarks, AStoreOfTheThirdFormatReads) {
  std::string body;
  putBookmark(body, 1, 2, "x");
  putAnchor(body, 7, 30, kXPath);
  Storage.put(kStorePath, storeFile(1, body, '\x03'));
  BookmarkStore store;
  store.load(kCache);
  ASSERT_EQ(anchorsOf(store).size(), 1u);
  EXPECT_EQ(anchorsOf(store)[0].layout, 7u);
  EXPECT_EQ(anchorsOf(store)[0].xpath, kXPath);
}

TEST_F(Bookmarks, AnAnchorCutOffKeepsTheBookmarksBeforeIt) {
  std::string body;
  putBookmark(body, 1, 2, "kept");
  putAnchor(body, 7, 30, kXPath);
  putBookmark(body, 3, 4, "lost");
  putAnchor(body, 7, 30, kXPath);
  body.resize(body.size() - 5);  // into the second XPath
  Storage.put(kStorePath, storeFile(2, body, '\x03'));
  BookmarkStore store;
  store.load(kCache);
  ASSERT_EQ(allOf(store).size(), 1u);
  EXPECT_EQ(allOf(store)[0].name, "kept");
  EXPECT_EQ(anchorsOf(store)[0].xpath, kXPath);
}

TEST_F(Bookmarks, AnXPathLengthBeyondTheFileIsDamageNotAnAllocation) {
  std::string body;
  putBookmark(body, 1, 2, "x");
  put32(body, 7);
  put16(body, 30);
  put16(body, 60000);  // an XPath of 60000 bytes, in a file of a few
  body += "/body";
  Storage.put(kStorePath, storeFile(1, body, '\x03'));
  BookmarkStore store;
  store.load(kCache);
  EXPECT_LT(g_largestRequest, 4096u);
  EXPECT_TRUE(store.isEmpty());
}

TEST_F(Bookmarks, AnXPathTooLongToKeepIsWrittenAsNoneNeverCut) {
  BookmarkStore store;
  store.load(kCache);
  ASSERT_TRUE(store.toggle(1, 2, anchorOf(7, 30, std::string(bookmark_file::kMaxXPathBytes + 1, 'p'))));
  store.save();
  BookmarkStore again;
  again.load(kCache);
  ASSERT_EQ(anchorsOf(again).size(), 1u);
  EXPECT_EQ(anchorsOf(again)[0].layout, 7u);
  EXPECT_TRUE(anchorsOf(again)[0].xpath.empty());
}

TEST_F(Bookmarks, AStoreWhoseXPathTheHeapCannotTakeIsNotSavedOver) {
  const std::string xpath = std::string(kXPath) + std::string(60, '0');
  std::string body;
  putBookmark(body, 1, 2, "mine");
  putAnchor(body, 7, 30, xpath);
  const std::string file = storeFile(1, body, '\x03');
  Storage.put(kStorePath, file);
  BookmarkStore store;
  {
    const HostLargestFreeBlock tight(64);
    store.load(kCache);
  }
  EXPECT_TRUE(store.isEmpty());
  EXPECT_FALSE(store.wasRead());
  store.toggle(9, 9);
  store.save();
  EXPECT_EQ(Storage.content(kStorePath), file);
}

// The anchors stay in the book's own file: the index, held in RAM for every book at once, keeps its format.
TEST_F(Bookmarks, TheIndexKeepsNoAnchors) {
  BookmarkStore store;
  store.load(kCache);
  ASSERT_TRUE(store.toggle(1, 0, anchorOf(7, 30, kXPath)));
  store.rename(0, "x");
  GLOBAL_BOOKMARKS.listOpenBook({"/a.epub", kCache, "Title of /a.epub", false});
  EXPECT_EQ(Storage.content(kIndexPath), indexFile(1, indexEntry("/a.epub", {"x"})));
}

// A page of the old TXT reader, moved into a chapter that is not laid out yet: both lists showed its number as a page,
// "p1" for the first of every chapter.
TEST_F(Bookmarks, AMovedStarsNumberIsNoPageInTheIndexEither) {
  BookmarkStore store;
  store.load(kCache);
  store.toggle(0, 57);
  store.toggle(0, 90);
  store.toggle(0, 91);
  ASSERT_TRUE(store.toggle(4, 2, anchorOf(7, 30, kXPath)));
  uint16_t number = Bookmark::kFirstUnlaid;
  ASSERT_EQ(store.change([&](const size_t i, Bookmark& bookmark, StarAnchor& anchor) {
    if (i > 2) return BookmarkStore::Edit::None;
    bookmark.spineIndex = 4;
    bookmark.pageNumber = number++;
    anchor.layout = StarAnchor::kNotLaidOut;
    return BookmarkStore::Edit::Changed;
  }),
            BookmarkStore::Written::Yes);
  // A jump names the bookmark by it, and no page has its star.
  ASSERT_TRUE(store.find(4, Bookmark::kFirstUnlaid + 1));
  EXPECT_EQ(store.find(4, Bookmark::kFirstUnlaid + 1)->index, 1u);
  EXPECT_FALSE(store.has(4, Bookmark::kFirstUnlaid + 1));
  GLOBAL_BOOKMARKS.listOpenBook({"/a.txt", kCache, "A", false});

  const auto all = entries();
  ASSERT_EQ(all.size(), 1u);
  const auto& listed = all[0].bookmarks;
  ASSERT_EQ(listed.size(), 4u);
  EXPECT_FALSE(listed[0].hasPage());
  EXPECT_FALSE(listed[1].hasPage());
  EXPECT_FALSE(listed[2].hasPage());
  EXPECT_TRUE(listed[3].hasPage());
}

// What the bookmark screens do to a book's stars (StarredPagesActivity): each
// star keeps its own anchor through a delete and a rename, and a load and save in between.
TEST_F(Bookmarks, EachStarKeepsItsAnchorThroughADeleteAndARename) {
  BookmarkStore store;
  store.load(kCache);
  ASSERT_TRUE(store.toggle(1, 1, anchorOf(11, 10, "/body/DocFragment[2]/body/p[1]/text()[1].0")));
  ASSERT_TRUE(store.toggle(2, 2, anchorOf(22, 20, "/body/DocFragment[3]/body/p[2]/text()[1].0")));
  ASSERT_TRUE(store.toggle(3, 3, anchorOf(33, 30, "/body/DocFragment[4]/body/p[3]/text()[1].0")));
  store.save();

  BookmarkStore screen;
  screen.load(kCache);
  screen.removeAt(1);
  screen.rename(1, "third");

  BookmarkStore again;
  again.load(kCache);
  ASSERT_EQ(allOf(again).size(), 2u);
  EXPECT_EQ(allOf(again)[1].spineIndex, 3);
  EXPECT_EQ(allOf(again)[1].name, "third");
  EXPECT_EQ(anchorsOf(again)[0].layout, 11u);
  EXPECT_EQ(anchorsOf(again)[1].layout, 33u);
  EXPECT_EQ(anchorsOf(again)[1].xpath, "/body/DocFragment[4]/body/p[3]/text()[1].0");
}

// ---- One bookmark changed in the book's file (BookmarkEdit.h)

namespace {
using bookmark_file::EditResult;

// Four bookmarks in each version there was, with and without a name; in the last one two are on pictures.
std::string starsOfVersion(const char version) {
  std::string body;
  for (uint16_t i = 0; i < 4; ++i) {
    put16(body, 1);
    put16(body, i);
    if (version >= 2) putString(body, i % 2 == 0 ? "" : "star " + std::to_string(i));
    if (version >= 3) putAnchor(body, 7u + i, 30, i == 2 ? "" : kXPath + std::to_string(i));
    if (version >= 4) putOffset(body, 123, 99u + i);
  }
  std::string file = storeFile(4, body, version);
  if (version >= 4) {
    file += '\x01';
    put16(file, 12);
    for (const uint16_t v : {1, 2, 4, 3, 0, 4}) put16(file, v);
  }
  return file;
}
// What the store makes of the same change.
template <typename Change>
std::string changedByStore(const std::string& file, Change&& change) {
  Storage.put(kStorePath, file);
  BookmarkStore store;
  store.load(kCache);
  change(store);
  store.save();
  return Storage.content(kStorePath);
}
std::vector<Bookmark> storedBookmarks() {
  BookmarkStore store;
  store.load(kCache);
  return allOf(store);
}
// Many bookmarks with a long name and XPath, and which of them are on pictures.
std::string manyStars(const uint16_t count) {
  std::string body;
  std::string pictures;
  for (uint16_t i = 0; i < count; ++i) {
    putBookmark(body, 1, i, std::string(100, 'n') + std::to_string(i));
    putAnchor(body, 7, 30, std::string(300, 'x') + std::to_string(i));
    putOffset(body, 123, i);
    for (const uint16_t v : {i, uint16_t{1}, uint16_t{3}}) put16(pictures, v);
  }
  std::string file = storeFile(count, body, '\x04') + '\x01';
  put16(file, static_cast<uint16_t>(pictures.size()));
  return file + pictures;
}
const GlobalBookmarkIndex::Book kBook{"/a.epub", kCache, "Title of /a.epub", false};
}  // namespace

TEST_F(Bookmarks, AChangeInTheFileIsTheOneTheStoreMakes) {
  for (const char version : {'\x01', '\x02', '\x03', '\x04'}) {
    const std::string file = starsOfVersion(version);
    Storage.put(kStorePath, file);
    const std::vector<Bookmark> all = storedBookmarks();
    ASSERT_EQ(all.size(), 4u);
    for (size_t i = 0; i < all.size(); ++i) {
      SCOPED_TRACE(std::to_string(version) + ", bookmark " + std::to_string(i));
      const std::string deleted = changedByStore(file, [&](BookmarkStore& store) { store.removeAt(i); });
      const std::string name(200, 'q');  // longer than one may be
      const std::string renamed = changedByStore(file, [&](BookmarkStore& store) { store.rename(i, name); });
      ASSERT_NE(deleted, file);
      ASSERT_NE(renamed, file);

      Storage.put(kStorePath, file);
      EXPECT_EQ(bookmark_file::deleteBookmark(kCache, {i, all.size(), all[i]}), EditResult::Done);
      EXPECT_TRUE(Storage.content(kStorePath) == deleted);
      Storage.put(kStorePath, file);
      EXPECT_EQ(bookmark_file::renameBookmark(kCache, {i, all.size(), all[i]}, name), EditResult::Done);
      EXPECT_TRUE(Storage.content(kStorePath) == renamed);
    }
  }
}

TEST_F(Bookmarks, TheOnlyBookmarkOfABookCanGo) {
  Storage.put(kStorePath, storeFile(1, std::string("\x01\0\x02\0\0\0", 6)));
  const Bookmark only{1, 2, {}};
  EXPECT_EQ(bookmark_file::deleteBookmark(kCache, {0, 1, only}), EditResult::Done);
  EXPECT_TRUE(storedBookmarks().empty());
}

// The place in the list says which one is meant, so the rest has to fit: most bookmarks have no name, and the next one
// of the chapter would pass for the one that is gone.
TEST_F(Bookmarks, ABookmarkThatIsNotWhereItWasListedIsLeftAlone) {
  const std::string file = starsOfVersion('\x04');
  Storage.put(kStorePath, file);
  const std::vector<Bookmark> all = storedBookmarks();
  const auto isLeftAlone = [&](const bookmark_file::Listed& listed) {
    return bookmark_file::deleteBookmark(kCache, listed) == EditResult::Changed &&
           bookmark_file::renameBookmark(kCache, listed, "new") == EditResult::Changed &&
           Storage.content(kStorePath) == file;
  };
  EXPECT_TRUE(isLeftAlone({0, 5, all[0]})) << "one was deleted since";
  EXPECT_TRUE(isLeftAlone({0, 3, all[0]})) << "one was made since";
  EXPECT_TRUE(isLeftAlone({4, 4, all[3]})) << "no such place";
  Bookmark other = all[1];
  other.pageNumber++;
  EXPECT_TRUE(isLeftAlone({1, 4, other})) << "another page";
  other = all[1];
  other.spineIndex++;
  EXPECT_TRUE(isLeftAlone({1, 4, other})) << "another chapter";
  other = all[1];
  other.name += "?";
  EXPECT_TRUE(isLeftAlone({1, 4, other})) << "another name";
  Storage.remove(kStorePath);
  EXPECT_EQ(bookmark_file::deleteBookmark(kCache, {0, 4, all[0]}), EditResult::Changed) << "no file";
}

// The bookmark is gone from the book, and the card then takes no new index: it stays on the list, at a place that is
// the next one's now. Each further press on Delete took one more.
TEST_F(Bookmarks, DeleteAgainAfterTheIndexWasNotWrittenTakesNoOther) {
  Storage.put(kStorePath, storeFile(3, std::string("\x01\0\x01\0\0\0\x01\0\x05\0\0\0\x01\0\x09\0\0\0", 18)));
  ASSERT_TRUE(prepareFromCard(kBook));
  GLOBAL_BOOKMARKS.put();
  const auto deleteFirstListed = [] {
    GlobalBookmarkIndex::View view;
    GlobalBookmarkIndex::View::Reader reader(view);
    view.load();
    const auto at = reader.at(1);
    Bookmark listed;
    if (!at || !reader.readBookmark(1, listed)) return EditResult::Failed;
    reader.close();
    return bookmark_file::deleteBookmark(kCache, {at->bookmarkIndex, at->bookmarkCount, listed});
  };
  EXPECT_EQ(deleteFirstListed(), EditResult::Done);
  Storage.writeBudget = 10;
  EXPECT_FALSE(prepareFromCard(kBook));
  Storage.writeBudget = -1;

  EXPECT_EQ(deleteFirstListed(), EditResult::Changed);
  const auto left = storedBookmarks();
  ASSERT_EQ(left.size(), 2u);
  EXPECT_EQ(left[0].pageNumber, 5);
  ASSERT_TRUE(prepareFromCard(kBook));
  GLOBAL_BOOKMARKS.put();
  EXPECT_EQ(entries()[0].bookmarks.size(), 2u);
  EXPECT_EQ(deleteFirstListed(), EditResult::Done);
  EXPECT_EQ(storedBookmarks()[0].pageNumber, 9);
}

// With a heap whose largest block is 1 KB: held in memory these were 72 KB, and more for their texts.
TEST_F(Bookmarks, AChangeAmongManyBookmarksAsksForNoBlockThatGrowsWithThem) {
  Storage.put(kStorePath, manyStars(1000));
  const Bookmark listed{1, 700, std::string(100, 'n') + "700"};
  {
    const HostLargestFreeBlock tight(1024);
    BookmarkStore store;
    store.load(kCache);
    EXPECT_TRUE(store.wasRead());
    EXPECT_EQ(bookmark_file::renameBookmark(kCache, {700, 1000, listed}, "new"), EditResult::Done);
    EXPECT_EQ(bookmark_file::deleteBookmark(kCache, {700, 1000, {1, 700, "new"}}), EditResult::Done);
    ASSERT_TRUE(prepareFromCard(kBook));
    GLOBAL_BOOKMARKS.put();
    GlobalBookmarkIndex::View view;
    view.load();
    EXPECT_EQ(view.rowCount(), 1000);
  }
  BookmarkStore store;
  store.load(kCache);
  ASSERT_EQ(allOf(store).size(), 999u);
  EXPECT_EQ(allOf(store)[699].pageNumber, 699);
  EXPECT_EQ(allOf(store)[700].pageNumber, 701);
  EXPECT_EQ(anchorsOf(store)[700].offset, 701u);
  EXPECT_EQ(anchorsOf(store)[998].picture, 1);
}

TEST_F(Bookmarks, AChangeTheCardDoesNotTakeLeavesTheFile) {
  const std::string file = starsOfVersion('\x04');
  Storage.put(kStorePath, file);
  const std::vector<Bookmark> all = storedBookmarks();
  const auto fails = [&] {
    return bookmark_file::deleteBookmark(kCache, {1, 4, all[1]}) == EditResult::Failed &&
           bookmark_file::renameBookmark(kCache, {1, 4, all[1]}, "new") == EditResult::Failed &&
           Storage.content(kStorePath) == file && Storage.entries.size() == 1;
  };
  const NoBuffers unbuffered;
  int read = 0;
  for (long from = 0;; ++from) {
    HalFile::failedReads = 0;
    HalFile::failReadsFrom = from;
    const bool failed = fails();
    HalFile::failReadsFrom = -1;
    if (HalFile::failedReads == 0) break;  // past the start of the last read
    EXPECT_TRUE(failed) << "reads fail from byte " << from;
    ++read;
    Storage.put(kStorePath, file);
  }
  EXPECT_GT(read, static_cast<int>(file.size()) - 10);
  Storage.put(kStorePath, file);
  // A delete writes a shorter file.
  const auto written = static_cast<long>(changedByStore(file, [](BookmarkStore& store) { store.removeAt(1); }).size());
  Storage.put(kStorePath, file);
  for (Storage.writeBudget = 0; Storage.writeBudget < written; ++Storage.writeBudget) {
    EXPECT_TRUE(fails()) << "room for " << Storage.writeBudget << " bytes";
  }
  Storage.writeBudget = -1;
  Storage.failOpen.insert(kStorePath);
  EXPECT_TRUE(fails()) << "does not open";
  Storage.failOpen.clear();
  Storage.failLookup.insert(kStorePath);
  Storage.failOpen.insert(kStorePath);
  EXPECT_TRUE(fails()) << "not found for an error";
}

// What is behind the damage is lost to the store too. The list says more than is left, so the first press brings it up
// to date, and the next one deletes.
TEST_F(Bookmarks, ADamagedFileIsChangedOnceTheListKnows) {
  const std::string whole = starsOfVersion('\x03');
  Storage.put(kStorePath, whole);
  const std::vector<Bookmark> all = storedBookmarks();
  Storage.put(kStorePath, whole.substr(0, whole.size() - 1));
  EXPECT_EQ(bookmark_file::deleteBookmark(kCache, {1, 4, all[1]}), EditResult::Changed);
  ASSERT_TRUE(prepareFromCard(kBook));
  GLOBAL_BOOKMARKS.put();
  ASSERT_EQ(entries()[0].bookmarks.size(), 3u);
  EXPECT_EQ(bookmark_file::deleteBookmark(kCache, {1, 3, all[1]}), EditResult::Done);
  EXPECT_EQ(storedBookmarks().size(), 2u);
}

TEST_F(Bookmarks, TheIndexTakesABooksBookmarksFromItsFile) {
  Storage.put(kIndexPath, indexFile(2, indexEntry("/a.epub", {"old"}) + indexEntry("/b.epub", {"b0"})));
  const std::string before = Storage.content(kIndexPath);
  Storage.put(kStorePath, starsOfVersion('\x04'));
  BookmarkStore store;
  store.load(kCache);
  GLOBAL_BOOKMARKS.listOpenBook(kBook);
  const std::string wanted = Storage.content(kIndexPath);
  ASSERT_NE(wanted, before);

  Storage.put(kIndexPath, before);
  ASSERT_TRUE(prepareFromCard(kBook));
  EXPECT_EQ(Storage.content(kIndexPath), before) << "with put()";
  GLOBAL_BOOKMARKS.put();
  EXPECT_EQ(Storage.content(kIndexPath), wanted);

  // A file that is not read says nothing about the bookmarks.
  Storage.put(kStorePath, starsOfVersion('\x09'));
  EXPECT_FALSE(prepareFromCard(kBook));
  Storage.failOpen.insert(kStorePath);
  EXPECT_FALSE(prepareFromCard(kBook));
  Storage.failOpen.clear();
  EXPECT_EQ(Storage.content(kIndexPath), wanted);

  // A book without the file has none.
  Storage.remove(kStorePath);
  ASSERT_TRUE(prepareFromCard(kBook));
  GLOBAL_BOOKMARKS.put();
  EXPECT_EQ(Storage.content(kIndexPath), indexFile(1, indexEntry("/b.epub", {"b0"})));
}

// ---- A book whose bookmarks changed and that was not closed

constexpr char kNotePath[] = "/.crosspoint/bookmarks-due.bin";
// What a power cut or a crash leaves of the index in memory: nothing.
void hardReset() { GLOBAL_BOOKMARKS.forgetFileState(); }

// The first star ever: without the note Home had no bookmark list to offer until the book was closed once more.
TEST_F(Bookmarks, AStarMadeBeforeAHardResetIsOnTheListAfterIt) {
  EXPECT_FALSE(GLOBAL_BOOKMARKS.hasAny());
  GLOBAL_BOOKMARKS.noteChange(kBook);
  Storage.put(kStorePath, starsOfVersion('\x04'));
  hardReset();
  EXPECT_TRUE(GLOBAL_BOOKMARKS.hasAny());
  const auto listed = entries();
  ASSERT_EQ(listed.size(), 1u);
  EXPECT_EQ(listed[0].sourcePath, kBook.sourcePath);
  EXPECT_EQ(listed[0].cacheDir, kBook.cacheDir);
  EXPECT_EQ(listed[0].title, kBook.title);
  EXPECT_EQ(listed[0].bookmarks.size(), storedBookmarks().size());
  EXPECT_FALSE(Storage.exists(kNotePath));
}

TEST_F(Bookmarks, ABookmarkTakenAwayBeforeAHardResetIsOffTheListAfterIt) {
  for (const char* book : {"/a.epub", "/b.epub"}) Storage.put(book, "book");
  Storage.putFolder(kCache);
  Storage.put(kIndexPath, indexFile(2, indexEntry("/a.epub", {"gone"}) + indexEntry("/b.epub", {"b0"})));
  GLOBAL_BOOKMARKS.noteChange(kBook);
  Storage.put(kStorePath, storeFile(0, ""));
  hardReset();
  GLOBAL_BOOKMARKS.reconcile();  // what the list's screen asks as it opens
  const auto listed = entries();
  ASSERT_EQ(listed.size(), 1u);
  EXPECT_EQ(listed[0].sourcePath, "/b.epub");
}

// The change was cut off before the book had its first bookmark: there is nothing to list, and no note stays for it.
TEST_F(Bookmarks, ANoteOfABookWithoutBookmarksIsDropped) {
  GLOBAL_BOOKMARKS.noteChange(kBook);
  hardReset();
  EXPECT_FALSE(GLOBAL_BOOKMARKS.hasAny());
  EXPECT_FALSE(Storage.exists(kNotePath));
}

TEST_F(Bookmarks, ABookClosedInOrderLeavesNoNote) {
  Storage.put(kStorePath, starsOfVersion('\x04'));
  BookmarkStore store;
  store.load(kCache);
  GLOBAL_BOOKMARKS.noteChange(kBook);
  EXPECT_TRUE(Storage.exists(kNotePath));
  Storage.writeBudget = 0;
  GLOBAL_BOOKMARKS.noteChange(kBook);  // the next star of the sitting: noted already
  Storage.writeBudget = -1;
  EXPECT_TRUE(Storage.exists(kNotePath));
  GLOBAL_BOOKMARKS.listOpenBook(kBook);
  EXPECT_FALSE(Storage.exists(kNotePath));
  GLOBAL_BOOKMARKS.noteChange(kBook);
  EXPECT_TRUE(Storage.exists(kNotePath)) << "the next sitting";
}

// The reader starts into another book, and a star there needs the note: the first book is listed before.
TEST_F(Bookmarks, AStarInAnotherBookListsTheNotedOneFirst) {
  const GlobalBookmarkIndex::Book other{"/b.epub", "/.crosspoint/epub_2", "B", false};
  Storage.put(kStorePath, starsOfVersion('\x04'));
  Storage.put("/.crosspoint/epub_2/bookmarks.bin", starsOfVersion('\x04'));
  GLOBAL_BOOKMARKS.noteChange(kBook);
  hardReset();
  GLOBAL_BOOKMARKS.noteChange(other);
  ASSERT_EQ(entries().size(), 1u);
  EXPECT_EQ(entries()[0].sourcePath, kBook.sourcePath);
  hardReset();
  EXPECT_TRUE(GLOBAL_BOOKMARKS.hasAny());
  ASSERT_EQ(entries().size(), 2u);
  EXPECT_EQ(entries()[1].sourcePath, other.sourcePath);
}

// The card fails while the noted book is to be listed: its note stays, whatever other book is starred and closed.
TEST_F(Bookmarks, ANoteOutlastsACardError) {
  const GlobalBookmarkIndex::Book other{"/b.epub", "/.crosspoint/epub_2", "B", false};
  Storage.put("/.crosspoint/epub_2/bookmarks.bin", starsOfVersion('\x04'));
  BookmarkStore otherStore;
  otherStore.load(other.cacheDir);
  Storage.put(kStorePath, starsOfVersion('\x04'));
  GLOBAL_BOOKMARKS.noteChange(kBook);
  const std::string note = Storage.content(kNotePath);
  hardReset();

  Storage.failOpen.insert(kStorePath);
  EXPECT_FALSE(GLOBAL_BOOKMARKS.hasAny());
  GLOBAL_BOOKMARKS.noteChange(other);
  GLOBAL_BOOKMARKS.listOpenBook(other);
  EXPECT_EQ(Storage.content(kNotePath), note);
  Storage.failOpen.clear();

  Storage.failOpen.insert(kNotePath);
  EXPECT_TRUE(GLOBAL_BOOKMARKS.hasAny());
  EXPECT_EQ(Storage.content(kNotePath), note);
  Storage.failOpen.clear();

  EXPECT_TRUE(GLOBAL_BOOKMARKS.hasAny());
  EXPECT_EQ(entries().size(), 2u);
  EXPECT_FALSE(Storage.exists(kNotePath));
}

// The index could not be written as the book closed: its note stays for the next time, and is not taken for that of the
// book opened next.
TEST_F(Bookmarks, ANoteOutlastsAListThatWasNotWritten) {
  const GlobalBookmarkIndex::Book other{"/b.epub", "/.crosspoint/epub_2", "B", false};
  Storage.put("/.crosspoint/epub_2/bookmarks.bin", starsOfVersion('\x04'));
  Storage.put(kStorePath, starsOfVersion('\x04'));
  BookmarkStore store;
  store.load(kCache);
  GLOBAL_BOOKMARKS.noteChange(kBook);
  Storage.writeBudget = 10;
  GLOBAL_BOOKMARKS.listOpenBook(kBook);
  Storage.writeBudget = -1;
  EXPECT_TRUE(entries().empty());
  EXPECT_TRUE(Storage.exists(kNotePath));

  GLOBAL_BOOKMARKS.noteChange(other);
  ASSERT_EQ(entries().size(), 1u);
  EXPECT_EQ(entries()[0].sourcePath, kBook.sourcePath);
  hardReset();
  EXPECT_TRUE(GLOBAL_BOOKMARKS.hasAny());
  EXPECT_EQ(entries().size(), 2u);
}

// A note cut off as it was written: the book's own file had not changed yet.
TEST_F(Bookmarks, ANoteThatIsCutOffIsDropped) {
  GLOBAL_BOOKMARKS.noteChange(kBook);
  const std::string whole = Storage.content(kNotePath);
  Storage.put(kStorePath, starsOfVersion('\x04'));
  for (size_t bytes = 0; bytes < whole.size(); ++bytes) {
    Storage.put(kNotePath, whole.substr(0, bytes));
    hardReset();
    EXPECT_FALSE(GLOBAL_BOOKMARKS.hasAny()) << bytes;
    EXPECT_FALSE(Storage.exists(kNotePath)) << bytes;
  }
}

// ---- The text's offset and the format it was counted under (version 4)

TEST_F(Bookmarks, AStoreKeepsEachStarsOffsetAndItsFormat) {
  BookmarkStore store;
  store.load(kCache);
  StarAnchor anchor = anchorOf(7, 30, kXPath);
  anchor.offset = 12345;
  anchor.offsetFormat = 123;
  ASSERT_TRUE(store.toggle(1, 2, anchor));
  store.toggle(3, 4);  // a TXT-style star: no offset
  store.save();
  BookmarkStore again;
  again.load(kCache);
  ASSERT_EQ(anchorsOf(again).size(), 2u);
  EXPECT_EQ(anchorsOf(again)[0].offset, 12345u);
  EXPECT_EQ(anchorsOf(again)[0].offsetFormat, 123);
  EXPECT_EQ(anchorsOf(again)[1].offset, StarAnchor::kNoOffset);
  EXPECT_EQ(anchorsOf(again)[1].offsetFormat, 0);
}

// Version 3 never left the test devices: its stars read, with no offset, and their XPath finds the text once.
TEST_F(Bookmarks, AThirdFormatStarReadsWithoutAnOffset) {
  std::string body;
  putBookmark(body, 1, 2, "x");
  putAnchor(body, 7, 30, kXPath);
  putBookmark(body, 3, 4, "y");
  putAnchor(body, 7, 30, kXPath);
  Storage.put(kStorePath, storeFile(2, body, '\x03'));
  BookmarkStore store;
  store.load(kCache);
  ASSERT_EQ(allOf(store).size(), 2u);
  EXPECT_EQ(allOf(store)[1].name, "y");
  EXPECT_EQ(anchorsOf(store)[1].xpath, kXPath);
  EXPECT_EQ(anchorsOf(store)[1].offset, StarAnchor::kNoOffset);
  EXPECT_EQ(anchorsOf(store)[1].offsetFormat, 0);
}

TEST_F(Bookmarks, AnOffsetCutOffKeepsTheBookmarksBeforeIt) {
  std::string body;
  putBookmark(body, 1, 2, "kept");
  putAnchor(body, 7, 30, kXPath);
  putOffset(body, 123, 99);
  putBookmark(body, 3, 4, "lost");
  putAnchor(body, 7, 30, kXPath);
  putOffset(body, 123, 99);
  body.resize(body.size() - 2);  // into the second offset
  Storage.put(kStorePath, storeFile(2, body, '\x04'));
  BookmarkStore store;
  store.load(kCache);
  ASSERT_EQ(allOf(store).size(), 1u);
  EXPECT_EQ(allOf(store)[0].name, "kept");
  EXPECT_EQ(anchorsOf(store)[0].offset, 99u);
}

// ---- Which page of pictures a star is on, behind the last bookmark

namespace {
// Three bookmarks of version 4, as 2.58 writes them.
std::string threeStars() {
  std::string body;
  for (uint16_t i = 0; i < 3; ++i) {
    putBookmark(body, 1, i, "star " + std::to_string(i));
    putAnchor(body, 7, 30, kXPath);
    putOffset(body, 123, 99);
  }
  return storeFile(3, body, '\x04');
}
// A block of picture pages that says it has `count` of them: star, picture and pictures of each.
std::string pictureBlock(const uint16_t count, const std::vector<std::vector<uint16_t>>& stars) {
  std::string out(1, '\x01');
  put16(out, static_cast<uint16_t>(count * 6));
  for (const auto& star : stars) {
    for (const uint16_t v : star) put16(out, v);
  }
  return out;
}
}  // namespace

// 2.58 reads the count's bookmarks and closes the file, so what it reads is what it wrote itself. Going back to it
// loses no bookmark; a file it has saved since says no picture, and every bookmark is there.
TEST_F(Bookmarks, AStarOnAPictureIsSavedBehindWhatOlderFirmwareReads) {
  Storage.put(kStorePath, threeStars());
  BookmarkStore store;
  store.load(kCache);
  store.change([](const size_t i, Bookmark&, StarAnchor& anchor) {
    if (i == 0) return BookmarkStore::Edit::None;
    anchor.picture = i == 1 ? 2 : StarAnchor::kOnText;
    anchor.pictures = i == 1 ? 4 : 0;
    return BookmarkStore::Edit::Changed;
  });
  EXPECT_EQ(Storage.content(kStorePath), threeStars() + pictureBlock(2, {{1, 2, 4}, {2, StarAnchor::kOnText, 0}}));

  BookmarkStore again;
  again.load(kCache);
  ASSERT_EQ(allOf(again).size(), 3u);
  EXPECT_EQ(anchorsOf(again)[0].picture, StarAnchor::kPictureNotSaid);
  EXPECT_EQ(anchorsOf(again)[1].picture, 2);
  EXPECT_EQ(anchorsOf(again)[1].pictures, 4);
  EXPECT_EQ(anchorsOf(again)[2].picture, StarAnchor::kOnText);

  // The block names stars by their place in the list, which moves with it.
  again.removeAt(0);
  store.load(kCache);
  ASSERT_EQ(allOf(store).size(), 2u);
  EXPECT_EQ(anchorsOf(store)[0].picture, 2);
  EXPECT_EQ(anchorsOf(store)[1].picture, StarAnchor::kOnText);

  Storage.put(kStorePath, threeStars());
  store.load(kCache);
  ASSERT_EQ(allOf(store).size(), 3u);
  for (size_t i = 0; i < 3; ++i) {
    EXPECT_EQ(allOf(store)[i].name, "star " + std::to_string(i));
    EXPECT_EQ(anchorsOf(store)[i].offset, 99u);
    EXPECT_EQ(anchorsOf(store)[i].picture, StarAnchor::kPictureNotSaid);
  }
}

TEST_F(Bookmarks, WithNoStarThatSaysItsPictureTheFileIsAsItWas) {
  Storage.put(kStorePath, threeStars());
  BookmarkStore store;
  store.load(kCache);
  EXPECT_EQ(editStar(store, 1, [](Bookmark&, StarAnchor&) {}), BookmarkStore::Written::Yes);
  EXPECT_EQ(Storage.content(kStorePath), threeStars());
}

TEST_F(Bookmarks, ADamagedPictureBlockCostsNoBookmark) {
  std::string cut = pictureBlock(2, {{0, 1, 3}, {2, 2, 3}});
  cut.pop_back();
  std::string unknown = pictureBlock(1, {{0, 1, 3}});
  unknown[0] = '\x02';
  std::string unknownCut = unknown;
  unknownCut.pop_back();
  // A later firmware's block of 6 bytes and one byte this one does not know.
  std::string odd = pictureBlock(1, {{0, 1, 3}}) + "?";
  odd[1] = '\x07';
  const struct {
    const char* what;
    std::string block;
    uint16_t first;
    uint16_t second = StarAnchor::kPictureNotSaid;
  } cases[] = {
      {"cut off in the second star", cut, 1},
      {"more stars than it holds", pictureBlock(500, {{0, 1, 3}}), 1},
      {"a star that is not there", pictureBlock(2, {{3, 1, 3}, {0, 1, 3}}), 1},
      {"another kind of block", unknown, StarAnchor::kPictureNotSaid},
      {"another kind before it", unknown + pictureBlock(1, {{0, 1, 3}}), 1},
      {"another kind, cut off", unknownCut, StarAnchor::kPictureNotSaid},
      {"another kind behind it", pictureBlock(1, {{0, 1, 3}}) + unknown, 1},
      {"a byte more than its stars, and a block behind it", odd + pictureBlock(1, {{1, 2, 3}}), 1, 2},
      {"stars out of their order", pictureBlock(2, {{1, 2, 3}, {0, 1, 3}}), StarAnchor::kPictureNotSaid, 2},
      {"zeros behind it", pictureBlock(1, {{0, 1, 3}}) + std::string(5000, '\0'), 1},
      {"one byte", std::string(1, '\x01'), StarAnchor::kPictureNotSaid},
  };
  for (const auto& c : cases) {
    SCOPED_TRACE(c.what);
    Storage.put(kStorePath, threeStars() + c.block);
    BookmarkStore store;
    store.load(kCache);
    EXPECT_TRUE(store.wasRead());
    ASSERT_EQ(allOf(store).size(), 3u);
    EXPECT_EQ(anchorsOf(store)[0].picture, c.first);
    EXPECT_EQ(anchorsOf(store)[1].picture, c.second);
    EXPECT_EQ(anchorsOf(store)[2].picture, StarAnchor::kPictureNotSaid);
  }
}

// What a card does not give there is not a file that ends there: the next save would leave the pictures out for good.
TEST_F(Bookmarks, APictureBlockTheCardDoesNotGiveIsNotSavedOver) {
  std::string unknown = pictureBlock(2, {{0, 1, 3}, {1, 2, 3}});
  unknown[0] = '\x02';
  const std::string file = threeStars() + unknown + pictureBlock(2, {{0, 1, 3}, {2, 2, 3}});
  const NoBuffers unbuffered;
  size_t refusals = 0;
  for (size_t from = threeStars().size();; from++) {
    Storage.put(kStorePath, file);
    BookmarkStore store;
    HalFile::failedReads = 0;
    HalFile::failReadsFrom = static_cast<long>(from);
    store.load(kCache);
    EXPECT_TRUE(store.wasRead());
    EXPECT_TRUE(store.toggle(9, 9));
    const bool saved = store.save();
    HalFile::failReadsFrom = -1;
    if (HalFile::failedReads == 0) break;  // past the start of the last read
    refusals++;
    EXPECT_FALSE(saved) << "reads failed from byte " << from;
    EXPECT_TRUE(store.takeSaveFailure());
    EXPECT_EQ(Storage.content(kStorePath), file) << "reads failed from byte " << from;
  }
  EXPECT_GT(refusals, unknown.size());
}

// A walk that changes nothing puts nothing on the card.
TEST_F(Bookmarks, AWalkWithoutAChangeSavesNothing) {
  const std::string file = threeStars() + std::string(20, '?');  // a save would leave this out
  Storage.put(kStorePath, file);
  BookmarkStore store;
  store.load(kCache);
  const auto noEdit = [](size_t, Bookmark&, StarAnchor&) { return BookmarkStore::Edit::None; };
  EXPECT_EQ(store.change(noEdit), BookmarkStore::Written::NothingToWrite);
  EXPECT_TRUE(store.save());
  EXPECT_EQ(Storage.content(kStorePath), file);
  EXPECT_EQ(Storage.entries.size(), 1u);
}

// ---- Any number of them
//
// Held in memory, 600 took the X3 down to 152 bytes free. What a book's stars take is the same now for one and for
// 5,000, and whatever is done with them, a power cut leaves the bookmarks of before or those of after.

namespace {
constexpr size_t kCounts[] = {0, 1, 600, 5000};

// Stars as a reader sets them through a long book: every second page, 50 to a chapter; some with a name, some on a
// picture, a few not laid out yet.
Bookmark starAt(const size_t i) {
  return {static_cast<uint16_t>(i / 50), static_cast<uint16_t>(i % 50 * 2),
          i % 3 == 0 ? "Bookmark " + std::to_string(i) : ""};
}
std::string starsFile(const size_t count) {
  std::string body;
  std::string pictures;
  for (size_t i = 0; i < count; ++i) {
    const Bookmark star = starAt(i);
    putBookmark(body, star.spineIndex, star.pageNumber, star.name);
    putAnchor(body, 7, 100, i % 4 == 0 ? "" : kXPath + std::to_string(i));
    putOffset(body, 123, static_cast<uint32_t>(10 * i));
    if (i % 5 != 0) continue;
    for (const size_t v : {i, i % 7, size_t{7}}) put16(pictures, static_cast<uint16_t>(v));
  }
  std::string file = storeFile(static_cast<uint16_t>(count), body, count > 1000 ? '\x05' : '\x04');
  if (pictures.empty()) return file;
  file += '\x01';
  put16(file, static_cast<uint16_t>(pictures.size()));
  return file + pictures;
}
void putStars(const size_t count) {
  if (count == 0) {
    Storage.remove(kStorePath);
  } else {
    Storage.put(kStorePath, starsFile(count));
  }
}
// Every kind of change there is.
const struct {
  const char* what;
  void (*make)(BookmarkStore& store);
} kChanges[] = {
    {"a star set",
     [](BookmarkStore& store) {
       store.toggle(3, 7, anchorOf(7, 100, kXPath));
       store.save();
     }},
    {"a star taken off",
     [](BookmarkStore& store) {
       store.toggle(0, 0);
       store.save();
     }},
    {"one deleted", [](BookmarkStore& store) { store.removeAt(store.count() / 2); }},
    {"one renamed", [](BookmarkStore& store) { store.rename(store.count() / 2, "new"); }},
    {"all moved",
     [](BookmarkStore& store) {
       store.change([](size_t, Bookmark& bookmark, StarAnchor& anchor) {
         bookmark.pageNumber = static_cast<uint16_t>(bookmark.pageNumber * 2);
         anchor.layout = 8;
         return BookmarkStore::Edit::Changed;
       });
     }},
};
}  // namespace

TEST_F(Bookmarks, AnyNumberOfBookmarksTakesTheSameMemory) {
  EXPECT_LE(sizeof(BookmarkStore), 1200u);
  for (const size_t count : kCounts) {
    SCOPED_TRACE(count);
    putStars(count);
    g_largestRequest = 0;
    g_mostHeld = g_held;
    const size_t before = g_held;
    {
      BookmarkStore store;
      store.load(kCache);
      EXPECT_EQ(store.count(), count);
      for (size_t i = 0; i < count; i += 37) {
        const Bookmark star = starAt(i);
        EXPECT_TRUE(store.has(star.spineIndex, star.pageNumber));
        EXPECT_FALSE(store.has(star.spineIndex, star.pageNumber + 1));
      }
      EXPECT_EQ(store.find(2, 4).has_value(), count > 102);
      EXPECT_LE(g_held - before, 1024u) << "between two calls";
      {
        BookmarkStore::Rows rows(store);
        for (size_t i = 0; i < count; ++i) ASSERT_TRUE(rows.at(i)) << i;
      }
      for (const auto& change : kChanges) change.make(store);
      ASSERT_TRUE(prepareFromCard({"/a.epub", kCache, "A", false}) || count == 0);
      GLOBAL_BOOKMARKS.put();
    }
    EXPECT_LE(g_largestRequest, 2048u);
    EXPECT_LE(g_mostHeld - before, 8192u);
    EXPECT_EQ(g_held, before);
  }
}

TEST_F(Bookmarks, ACutAtAnyStepLeavesTheOldBookmarksOrTheNew) {
  constexpr int kPlenty = 1'000'000;
  for (const size_t count : kCounts) {
    for (const auto& change : kChanges) {
      SCOPED_TRACE(std::to_string(count) + ", " + change.what);
      // With one bookmark, before and after every field too.
      std::optional<NoBuffers> unbuffered;
      if (count == 1) unbuffered.emplace();
      putStars(count);
      const std::string before = Storage.content(kStorePath);
      HalFile::changesLeft = kPlenty;
      {
        BookmarkStore store;
        store.load(kCache);
        change.make(store);
      }
      const int steps = kPlenty - HalFile::changesLeft;
      HalFile::changesLeft = -1;
      const std::string after = Storage.content(kStorePath);
      if (count > 1) {
        ASSERT_NE(after, before);
      }

      size_t old = 0;
      for (int cut = 0; cut < steps; cut += count < 5000 || cut + 12 > steps ? 1 : 11) {
        Storage.reset();
        putStars(count);
        {
          BookmarkStore store;
          store.load(kCache);
          HalFile::changesLeft = cut;
          change.make(store);
        }
        HalFile::changesLeft = -1;
        BookmarkStore store;
        store.load(kCache);
        EXPECT_TRUE(store.wasRead());
        const std::string left = Storage.content(kStorePath);
        ASSERT_TRUE(left == before || left == after) << "cut after " << cut << " of " << steps << " steps";
        if (left == before) ++old;
        // And the next change goes through.
        EXPECT_TRUE(store.toggle(900, 1));
        EXPECT_TRUE(store.save());
      }
      EXPECT_TRUE(steps == 0 || old > 0);
      Storage.reset();
    }
  }
}

// What each change leaves on the card, bookmark by bookmark.
TEST_F(Bookmarks, AChangeAmongAnyNumberIsThatChangeAndNoOther) {
  for (const size_t count : kCounts) {
    SCOPED_TRACE(count);
    putStars(count);
    BookmarkStore store;
    store.load(kCache);
    auto wanted = starsOf(store);
    for (const auto& change : kChanges) {
      SCOPED_TRACE(change.what);
      const std::string what = change.what;
      const size_t middle = wanted.size() / 2;
      if (what == "a star set") {
        wanted.push_back({count, {3, 7, {}}, anchorOf(7, 100, kXPath)});
      } else if (what == "a star taken off") {
        if (count == 0) {
          wanted.push_back({1, {0, 0, {}}, {}});
        } else {
          wanted.erase(wanted.begin());
        }
      } else if (what == "one deleted") {
        wanted.erase(wanted.begin() + static_cast<long>(middle));
      } else if (what == "one renamed") {
        wanted[middle].bookmark.name = "new";
      } else {
        for (auto& star : wanted) {
          star.bookmark.pageNumber = static_cast<uint16_t>(star.bookmark.pageNumber * 2);
          star.anchor.layout = 8;
        }
      }
      change.make(store);
      BookmarkStore again;
      again.load(kCache);
      for (const BookmarkStore* const each : {&store, &again}) {
        const auto got = starsOf(*each);
        ASSERT_EQ(got.size(), wanted.size());
        for (size_t i = 0; i < got.size(); ++i) {
          ASSERT_EQ(got[i].bookmark, wanted[i].bookmark) << i;
          ASSERT_EQ(got[i].anchor.xpath, wanted[i].anchor.xpath) << i;
          ASSERT_EQ(got[i].anchor.layout, wanted[i].anchor.layout) << i;
          ASSERT_EQ(got[i].anchor.offset, wanted[i].anchor.offset) << i;
          ASSERT_EQ(got[i].anchor.picture, wanted[i].anchor.picture) << i;
          ASSERT_EQ(got[i].anchor.pictures, wanted[i].anchor.pictures) << i;
        }
      }
      EXPECT_LE(Storage.entries.size(), 1u) << "no file of the writing is left";
    }
  }
}

// Which pages have a star is known for a part of the book only: every page asked for in any order, with stars set and
// taken off in between, is what a list of them all says.
TEST_F(Bookmarks, EveryPageOfABookWithManyStarsSaysWhetherItHasOne) {
  putStars(600);
  BookmarkStore store;
  store.load(kCache);
  std::set<std::pair<int, int>> stars;
  for (size_t i = 0; i < 600; ++i) stars.insert({static_cast<int>(i / 50), static_cast<int>(i % 50 * 2)});
  std::mt19937 random(263);
  int spine = 0;
  int page = 0;
  for (int step = 0; step < 20000; ++step) {
    const int onward = step / 2000 % 2 == 0 ? 1 : -1;  // to the end of the book, and back
    if (random() % 500 == 0) {
      spine = static_cast<int>(random() % 13);
      page = static_cast<int>(random() % 101);
    } else {
      page += random() % 4 == 0 ? -onward : onward;
      if (page < 0 || page > 100) {
        spine = std::clamp(spine + (page < 0 ? -1 : 1), 0, 12);
        page = page < 0 ? 100 : 0;
      }
    }
    const bool wanted = stars.count({spine, page}) != 0;
    ASSERT_EQ(store.has(spine, page), wanted) << "chapter " << spine << ", page " << page << ", step " << step;
    if (random() % 40 == 0) {
      ASSERT_EQ(store.toggle(spine, page), !wanted);
      if (wanted) {
        stars.erase({spine, page});
      } else {
        stars.insert({spine, page});
      }
      ASSERT_EQ(store.has(spine, page), !wanted);
    }
    if (random() % 100 == 0) {
      ASSERT_TRUE(store.save());
    }
    ASSERT_EQ(store.count(), stars.size());
  }
  ASSERT_TRUE(store.save());
  BookmarkStore again;
  again.load(kCache);
  std::set<std::pair<int, int>> saved;
  for (const Bookmark& star : allOf(again)) saved.insert({star.spineIndex, star.pageNumber});
  EXPECT_EQ(saved, stars);
}

// The pages with a star are learned from the walk that writes the new file: when that does not become the file, they
// are those of the old one.
TEST_F(Bookmarks, AfterAChangeTheCardRefusesThePagesHaveTheStarsOfTheFile) {
  putStars(10);  // on every second page
  BookmarkStore store;
  store.load(kCache);
  const auto move = [](const size_t i, Bookmark& bookmark, const StarAnchor&) {
    if (i != 3) return BookmarkStore::Edit::None;
    bookmark.pageNumber = 7;
    return BookmarkStore::Edit::Changed;
  };
  const auto refuse = [&store, &move](const char* const why) {
    EXPECT_EQ(store.change(move), BookmarkStore::Written::No) << why;
    EXPECT_TRUE(store.has(0, 6)) << why;
    EXPECT_FALSE(store.has(0, 7)) << why;
  };
  Storage.writeBudget = 40;
  refuse("a full card");
  Storage.writeBudget = -1;
  Storage.failRenameFrom.insert(HalStorage::key(std::string(kStorePath) + ".part"));
  refuse("the new file does not take the old one's place");
  Storage.failRenameFrom.clear();
  EXPECT_EQ(store.change(move), BookmarkStore::Written::Yes);
  EXPECT_FALSE(store.has(0, 6));
  EXPECT_TRUE(store.has(0, 7));
}

// A list shows the rows of one screen after another, up and down, and jumps.
TEST_F(Bookmarks, ARowOfALongListIsTheBookmarkOfItsNumber) {
  putStars(5000);
  BookmarkStore store;
  store.load(kCache);
  const auto check = [&store](const std::vector<Bookmark>& wanted) {
    BookmarkStore::Rows rows(store);
    const auto isRight = [&](const size_t i) {
      const Bookmark* const row = rows.at(i);
      return row != nullptr && *row == wanted[i];
    };
    size_t wrong = 0;
    for (size_t i = 0; i < wanted.size(); ++i) wrong += isRight(i) ? 0 : 1;
    for (size_t i = wanted.size(); i-- > 0; i -= std::min<size_t>(i, 97)) wrong += isRight(i) ? 0 : 1;
    for (size_t i = 0; i < 200; ++i) wrong += isRight(i * 1009 % wanted.size()) ? 0 : 1;
    EXPECT_EQ(wrong, 0u);
    EXPECT_EQ(rows.at(wanted.size()), nullptr);
    EXPECT_TRUE(isRight(3));
  };
  std::vector<Bookmark> wanted = allOf(store);
  ASSERT_EQ(wanted.size(), 5000u);
  check(wanted);
  // A row far down is found from one not far before it, not from the first.
  size_t mostReads = 0;
  for (size_t i = 0; i < 5000; i += 331) {
    const size_t before = HalFile::reads;
    BookmarkStore::Rows(store).at(i);
    mostReads = std::max(mostReads, HalFile::reads - before);
  }
  EXPECT_LT(mostReads, 20u);

  // With a change that is not saved yet.
  store.toggle(900, 1);
  wanted.push_back({900, 1, {}});
  check(wanted);
  store.save();
  store.toggle(1, 4);
  wanted.erase(wanted.begin() + 52);
  check(wanted);
}

TEST_F(Bookmarks, ARowTheCardDoesNotGiveIsReadTheNextTime) {
  putStars(600);
  BookmarkStore store;
  store.load(kCache);
  BookmarkStore::Rows rows(store);
  Storage.failOpen.insert(kStorePath);
  EXPECT_EQ(rows.at(5), nullptr);
  Storage.failOpen.clear();
  ASSERT_NE(rows.at(5), nullptr);
  EXPECT_EQ(rows.at(5)->pageNumber, 10);
  HalFile::failReadsFrom = 0;
  EXPECT_EQ(rows.at(400), nullptr);
  HalFile::failReadsFrom = -1;
  ASSERT_NE(rows.at(400), nullptr);
  EXPECT_EQ(rows.at(400)->spineIndex, 8);
}

// Firmware up to 2.60.0-rc.2 reads no file that says more than 1,000, and writes over it; one with a version it does
// not know it leaves alone. At 1,000 and below it reads all of them, so the file stays one it knows.
TEST_F(Bookmarks, OnlyAFileThatNoOlderFirmwareReadsGetsTheNewVersion) {
  putStars(999);
  BookmarkStore store;
  store.load(kCache);
  EXPECT_TRUE(store.toggle(900, 1));
  store.save();
  EXPECT_EQ(Storage.content(kStorePath)[0], '\x04');
  EXPECT_TRUE(store.toggle(900, 2));
  store.save();
  EXPECT_EQ(Storage.content(kStorePath)[0], '\x05');
  EXPECT_EQ(static_cast<uint8_t>(Storage.content(kStorePath)[1]), 1001 & 0xFF);
  BookmarkStore again;
  again.load(kCache);
  EXPECT_EQ(again.count(), 1001u);
  EXPECT_FALSE(again.toggle(900, 1));
  again.save();
  EXPECT_EQ(Storage.content(kStorePath)[0], '\x04');
  EXPECT_EQ(static_cast<uint8_t>(Storage.content(kStorePath)[1]), 1000 & 0xFF);
}

// More pictures than one block behind the bookmarks can say, and more than are held while the bookmarks are written.
TEST_F(Bookmarks, AnyNumberOfStarsOnPicturesIsKept) {
  std::string body;
  constexpr uint16_t kStars = 12000;
  for (uint16_t i = 0; i < kStars; ++i) {
    putBookmark(body, 1, i, {});
    putAnchor(body, 7, 30, {});
    putOffset(body, 123, 99);
  }
  Storage.put(kStorePath, storeFile(kStars, body, '\x05'));
  BookmarkStore store;
  store.load(kCache);
  store.change([](const size_t i, Bookmark&, StarAnchor& anchor) {
    anchor.picture = static_cast<uint16_t>(i / 2);
    anchor.pictures = static_cast<uint16_t>(i);
    return BookmarkStore::Edit::Changed;
  });
  store.removeAt(0);
  BookmarkStore again;
  again.load(kCache);
  const auto anchors = anchorsOf(again);
  ASSERT_EQ(anchors.size(), kStars - 1u);
  size_t wrong = 0;
  for (size_t i = 0; i < anchors.size(); ++i) {
    if (anchors[i].picture != (i + 1) / 2 || anchors[i].pictures != i + 1) ++wrong;
  }
  EXPECT_EQ(wrong, 0u);
  EXPECT_EQ(Storage.entries.size(), 1u);
}

// ---- A star between the press and the card

TEST_F(Bookmarks, AStarSetAndTakenOffAgainNeedsNoCard) {
  putStars(1);
  const std::string file = Storage.content(kStorePath);
  BookmarkStore store;
  store.load(kCache);
  EXPECT_TRUE(store.toggle(3, 7));
  EXPECT_EQ(store.count(), 2u);
  EXPECT_FALSE(store.toggle(3, 7));
  EXPECT_FALSE(store.isSaveDue());
  EXPECT_EQ(store.count(), 1u);

  // The other way round it is the one there was, with its name.
  EXPECT_FALSE(store.toggle(0, 0));
  EXPECT_TRUE(store.isEmpty());
  EXPECT_TRUE(store.toggle(0, 0));
  EXPECT_FALSE(store.isSaveDue());
  EXPECT_EQ(allOf(store)[0].name, "Bookmark 0");
  EXPECT_EQ(Storage.content(kStorePath), file);
}

// Stars made under other layouts can come to rest on one page: they went one press at a time, each leaving the page
// starred.
TEST_F(Bookmarks, APageWithTwoStarsLosesBoth) {
  std::string body;
  for (const uint16_t page : {4, 9, 4, 5}) putBookmark(body, 1, page, {});
  Storage.put(kStorePath, storeFile(4, body));
  BookmarkStore store;
  store.load(kCache);
  EXPECT_FALSE(store.toggle(1, 4));
  EXPECT_FALSE(store.has(1, 4));
  EXPECT_EQ(store.count(), 2u);
  store.save();
  EXPECT_EQ(allOf(store), (std::vector<Bookmark>{{1, 9, {}}, {1, 5, {}}}));
}

// One star waits for the card, no more: the next is taken once that one is on it, and a reader is told of both.
TEST_F(Bookmarks, AStarTheCardRefusesIsToldAndTheNextOneNotTaken) {
  putStars(1);
  BookmarkStore store;
  store.load(kCache);
  EXPECT_TRUE(store.toggle(3, 7));
  EXPECT_FALSE(store.takeSaveFailure());
  Storage.writeBudget = 3;
  EXPECT_FALSE(store.save());
  EXPECT_TRUE(store.takeSaveFailure());
  EXPECT_FALSE(store.takeSaveFailure()) << "once";
  EXPECT_TRUE(store.has(3, 7)) << "still to be saved";

  EXPECT_FALSE(store.toggle(3, 9));
  EXPECT_FALSE(store.has(3, 9));
  EXPECT_TRUE(store.takeSaveFailure());
  EXPECT_TRUE(store.toggle(0, 0)) << "nor is one taken off";
  EXPECT_TRUE(store.has(0, 0));
  EXPECT_TRUE(store.takeSaveFailure());

  Storage.writeBudget = -1;
  EXPECT_TRUE(store.toggle(3, 9));
  EXPECT_TRUE(store.save());
  EXPECT_FALSE(store.takeSaveFailure());
  EXPECT_EQ(allOf(store).size(), 3u);
}

// Whether a page far off has a star has to be read. Not read, a press must not make a second one or lose the first.
TEST_F(Bookmarks, AStarOnAPageTheCardSaysNothingAboutIsNotTouched) {
  putStars(600);
  const std::string file = Storage.content(kStorePath);
  BookmarkStore store;
  store.load(kCache);
  ASSERT_TRUE(store.has(0, 0));
  HalFile::failReadsFrom = 0;
  EXPECT_FALSE(store.has(11, 98));
  store.toggle(11, 98);
  EXPECT_TRUE(store.takeSaveFailure());
  HalFile::failReadsFrom = -1;
  EXPECT_FALSE(store.isDirty());
  EXPECT_TRUE(store.has(11, 98)) << "read now";
  EXPECT_EQ(Storage.content(kStorePath), file);
}

// The list of all books' bookmarks takes note before the book's file changes, not after.
TEST_F(Bookmarks, AChangeIsAnnouncedBeforeTheFileChanges) {
  putStars(1);
  BookmarkStore store;
  store.load(kCache);
  std::vector<std::string> seen;
  store.beforeWriting([&seen] { seen.push_back(Storage.content(kStorePath)); });
  const std::string first = Storage.content(kStorePath);
  store.toggle(3, 7);
  EXPECT_TRUE(seen.empty());
  store.save();
  const std::string second = Storage.content(kStorePath);
  store.removeAt(0);
  EXPECT_EQ(seen, (std::vector<std::string>{first, second}));

  // Not where it does not change: nothing to write, or a card that does not take the new file.
  seen.clear();
  store.change([](size_t, Bookmark&, StarAnchor&) { return BookmarkStore::Edit::None; });
  Storage.writeBudget = 0;
  EXPECT_FALSE(store.removeAt(0));
  EXPECT_TRUE(seen.empty());
}

// Each save the card refuses is told once: a star by the reader (takeSaveFailure()), a delete or a new name by its
// screen, and what no screen asked for by the note (FailedSaves).
TEST_F(Bookmarks, ARefusedSaveIsToldOnce) {
  putStars(3);
  BookmarkStore store;
  store.load(kCache);
  EXPECT_TRUE(store.toggle(9, 9));
  Storage.writeBudget = 0;
  EXPECT_FALSE(store.save());
  EXPECT_TRUE(store.takeSaveFailure());
  EXPECT_FALSE(store.takeSaveFailure());
  EXPECT_FALSE(FailedSaves::take());
  EXPECT_FALSE(store.removeAt(0));
  EXPECT_FALSE(FailedSaves::take());
}

TEST_F(Bookmarks, AListTheCardDoesNotTakeIsNoted) {
  const std::string file = indexFile(2, indexEntry("/a.epub", {"x"}) + indexEntry("/b.epub", {"y"}));
  const struct {
    const char* what;
    void (*make)();
  } kSilent[] = {
      {"a book closes", [] { GLOBAL_BOOKMARKS.listOpenBook({"/c.epub", kCache, "C", false}); }},
      {"a book goes", [] { GLOBAL_BOOKMARKS.removeBySourcePath("/a.epub"); }},
      {"a book moves", [] { GLOBAL_BOOKMARKS.relocate("/a.epub", "/d.epub", kCache); }},
      {"books are gone", [] { GLOBAL_BOOKMARKS.reconcile(); }},
  };
  for (const auto& change : kSilent) {
    SCOPED_TRACE(change.what);
    for (const bool isWritten : {false, true}) {
      Storage.reset();
      GLOBAL_BOOKMARKS.forgetFileState();
      putStars(3);
      Storage.put(kIndexPath, file);
      if (isWritten) {
        Storage.failRenameFrom.insert(HalStorage::key(std::string(kIndexPath) + ".part"));
      } else {
        Storage.writeBudget = 0;
      }
      change.make();
      EXPECT_EQ(Storage.content(kIndexPath), file);
      EXPECT_TRUE(FailedSaves::take()) << (isWritten ? "not put in its place" : "not written");
      // A file of a newer firmware is not to be changed: nothing the card refused.
      Storage.reset();
      GLOBAL_BOOKMARKS.forgetFileState();
      putStars(3);
      Storage.put(kIndexPath, std::string("\x07") + file.substr(1));
      change.make();
      EXPECT_FALSE(FailedSaves::take());
    }
  }
  // The screen that asks for a change says itself that there was none.
  Storage.reset();
  GLOBAL_BOOKMARKS.forgetFileState();
  putStars(3);
  Storage.put(kIndexPath, file);
  Storage.failRenameFrom.insert(HalStorage::key(std::string(kIndexPath) + ".part"));
  EXPECT_TRUE(prepareFromCard({"/a.epub", kCache, "A", false}));
  EXPECT_FALSE(GLOBAL_BOOKMARKS.put());
  EXPECT_FALSE(FailedSaves::take());
}

// ---- A star set while the chapter is laid out (LookAheadGate::StarSave)

// It waited for the end of the layout, minutes in a long chapter, as all look-ahead does. A reset before that took it.
TEST_F(Bookmarks, AStarSetWhileTheChapterIsLaidOutIsSavedAtOnce) {
  constexpr LookAheadGate::Reader kLayingOut{.hasPage = true, .isLayingOut = true};
  static_assert(!LookAheadGate::mayLookAhead(kLayingOut));
  BookmarkStore store;
  store.load(kCache);
  LookAheadGate::StarSave saves;
  EXPECT_FALSE(saves.isDue(store, kLayingOut)) << "nothing to save";
  ASSERT_TRUE(store.toggle(3, 4));
  ASSERT_TRUE(saves.isDue(store, kLayingOut));
  EXPECT_TRUE(saves.run(store, kLayingOut));
  EXPECT_FALSE(saves.isDue(store, kLayingOut));
  BookmarkStore afterReset;
  afterReset.load(kCache);
  EXPECT_TRUE(afterReset.has(3, 4));
}

// A layout holds most of the memory: what is refused beside it may go well after it, and the reader need not hear of
// it.
TEST_F(Bookmarks, ASaveRefusedDuringALayoutIsTriedOnceMoreAfterIt) {
  constexpr LookAheadGate::Reader kLayingOut{.hasPage = true, .isLayingOut = true};
  constexpr LookAheadGate::Reader kReading{.hasPage = true};
  for (const bool worksAfterwards : {true, false}) {
    BookmarkStore store;
    store.load(kCache);
    LookAheadGate::StarSave saves;
    const size_t before = store.count();
    store.toggle(5, static_cast<uint16_t>(before));
    Storage.writeBudget = 0;
    ASSERT_TRUE(saves.isDue(store, kLayingOut));
    EXPECT_FALSE(saves.run(store, kLayingOut)) << "not to be told yet";
    EXPECT_FALSE(saves.isDue(store, kLayingOut)) << "not slice after slice";
    if (worksAfterwards) Storage.writeBudget = -1;
    ASSERT_TRUE(saves.isDue(store, kReading));
    EXPECT_TRUE(saves.run(store, kReading));
    EXPECT_EQ(store.takeSaveFailure(), !worksAfterwards);
    EXPECT_FALSE(saves.isDue(store, kReading)) << "once";
    Storage.writeBudget = -1;
    store.load(kCache);
    EXPECT_EQ(store.count(), before + (worksAfterwards ? 1 : 0));
  }
}

TEST_F(Bookmarks, ASaveWaitsForWhatUsesThePanelOrTheCard) {
  BookmarkStore store;
  store.load(kCache);
  ASSERT_TRUE(store.toggle(3, 4));
  const LookAheadGate::StarSave saves;
  using Reader = LookAheadGate::Reader;
  for (const Reader& at :
       {Reader{}, Reader{.hasPage = true, .isSuspended = true}, Reader{.hasPage = true, .areBarsOpen = true},
        Reader{.hasPage = true, .isPreRendering = true}, Reader{.hasPage = true, .isRefreshing = true},
        Reader{.hasPage = true, .isDecoding = true}, Reader{.hasPage = true, .isStale = true}}) {
    EXPECT_FALSE(saves.isDue(store, at));
    EXPECT_FALSE(LookAheadGate::mayLookAhead(at));
  }
  EXPECT_TRUE(saves.isDue(store, {.hasPage = true}));
}

// ---- A damaged file

namespace {
constexpr char kUnreadPath[] = "/.crosspoint/epub_1/bookmarks.bin.unread";

struct DamagedFile {
  const char* what;
  std::string content;
  size_t stand;  // so many bookmarks
};
std::vector<DamagedFile> damagedFiles() {
  std::string three;
  for (uint16_t i = 0; i < 3; ++i) putBookmark(three, 1, i, "star");
  std::string longName = three;
  putBookmark(longName, 1, 4, std::string(5000, 'n'));
  return {{"cut off in the last one", storeFile(3, three.substr(0, three.size() - 1)), 2},
          {"cut off between two", storeFile(3, three.substr(0, three.size() / 3 * 2)), 2},
          {"more bookmarks said than there can be", storeFile(900, three), 3},
          {"a name of 5,000 bytes", storeFile(4, longName), 3},
          {"zeros", std::string(300, '\0'), 0},
          {"cut off in the header", std::string("\x02\x01", 2), 0},
          {"empty", "", 0}};
}
}  // namespace

// What is behind the damage is not read, and the next save writes what is before it. That was all without a word, and
// the bytes it left out were gone.
TEST_F(Bookmarks, ADamagedFileIsToldOnceAndKeptBesideTheNewOne) {
  for (const auto& [what, damaged, stand] : damagedFiles()) {
    SCOPED_TRACE(what);
    Storage.reset();
    Storage.put(kStorePath, damaged);
    std::vector<Bookmark> left;
    {
      BookmarkStore store;
      store.load(kCache);
      EXPECT_TRUE(store.wasRead());
      EXPECT_TRUE(BookmarkStore::takeDamage());
      EXPECT_FALSE(BookmarkStore::takeDamage());
      EXPECT_EQ(store.count(), stand);
      left = allOf(store);
      EXPECT_EQ(Storage.content(kStorePath), damaged) << "reading alone changes nothing";
      ASSERT_TRUE(store.isSaveDue()) << "or it is told again at every open";
      EXPECT_TRUE(store.save());
      EXPECT_FALSE(store.isDirty());
      EXPECT_EQ(allOf(store), left);
    }
    EXPECT_EQ(Storage.content(kUnreadPath), damaged.empty() ? "<none>" : damaged);
    EXPECT_EQ(Storage.entries.size(), damaged.empty() ? 1u : 2u);
    BookmarkStore again;
    again.load(kCache);
    EXPECT_FALSE(BookmarkStore::takeDamage());
    EXPECT_FALSE(again.isDirty());
    EXPECT_EQ(allOf(again), left);
  }
}

TEST_F(Bookmarks, AWholeFileIsNoDamage) {
  for (const char version : {'\x01', '\x02', '\x03', '\x04'}) {
    Storage.put(kStorePath, version == '\x01' ? storeFile(1, std::string(4, '\1'), version) : starsOfVersion(version));
    BookmarkStore store;
    store.load(kCache);
    EXPECT_FALSE(BookmarkStore::takeDamage());
    EXPECT_FALSE(store.isDirty());
  }
  Storage.remove(kStorePath);
  BookmarkStore store;
  store.load(kCache);
  EXPECT_FALSE(BookmarkStore::takeDamage());
  EXPECT_FALSE(store.isDirty());
}

// Whoever saves it: the list of all books' bookmarks too, whose screen does not know of the damage.
TEST_F(Bookmarks, ADamagedFileChangedFromTheListIsKeptAndTold) {
  const DamagedFile file = damagedFiles()[0];
  Storage.put(kStorePath, file.content);
  const std::vector<Bookmark> all = storedBookmarks();
  ASSERT_EQ(all.size(), 2u);
  EXPECT_EQ(bookmark_file::deleteBookmark(kCache, {0, 2, all[0]}), bookmark_file::EditResult::Done);
  EXPECT_EQ(storedBookmarks().size(), 1u);
  EXPECT_EQ(Storage.content(kUnreadPath), file.content);
  EXPECT_TRUE(BookmarkStore::takeDamage());
}

// The names of files set aside (RecordFile::setAside()): three, and an earlier one is not touched.
TEST_F(Bookmarks, NoMoreThanThreeDamagedFilesAreKept) {
  for (const std::string name : {"1", "2", "3", "4"}) {
    std::string body;
    putBookmark(body, 1, 2, name);
    Storage.put(kStorePath, storeFile(2, body));
    BookmarkStore store;
    store.load(kCache);
    EXPECT_TRUE(store.save()) << name;
  }
  const std::string path = kUnreadPath;
  EXPECT_NE(Storage.content(path).find('1'), std::string::npos);
  EXPECT_NE(Storage.content(path + "2").find('2'), std::string::npos);
  EXPECT_NE(Storage.content(path + "3").find('3'), std::string::npos);
  EXPECT_EQ(Storage.entries.size(), 4u);
}

// A card with no room for the copy: the damaged file stays as it is, and with it all that may still be got from it.
TEST_F(Bookmarks, ADamagedFileThatCannotBeKeptIsNotSavedOver) {
  const DamagedFile file = damagedFiles()[3];
  Storage.put(kStorePath, file.content);
  BookmarkStore store;
  store.load(kCache);
  Storage.writeBudget = 1000;  // enough for the bookmarks that stand
  EXPECT_FALSE(store.save());
  EXPECT_FALSE(store.takeSaveFailure()) << "no star of the reader's was lost with it";
  EXPECT_FALSE(store.isSaveDue()) << "not at every idle moment";
  EXPECT_EQ(store.count(), file.stand);
  EXPECT_FALSE(store.toggle(9, 9)) << "a star that could not be saved";
  EXPECT_TRUE(store.takeSaveFailure());
  EXPECT_EQ(Storage.content(kStorePath), file.content);
  EXPECT_EQ(Storage.entries.size(), 1u);
  Storage.writeBudget = -1;
  EXPECT_TRUE(store.toggle(9, 9));
  EXPECT_TRUE(store.save());
  EXPECT_EQ(Storage.content(kUnreadPath), file.content);
}

TEST_F(Bookmarks, ACutWhileADamagedFileIsReplacedLosesNothing) {
  const NoBuffers unbuffered;
  constexpr int kPlenty = 1'000'000;
  for (const auto& [what, damaged, stand] : damagedFiles()) {
    SCOPED_TRACE(what);
    if (damaged.empty()) continue;
    bool isDone = false;
    for (int cut = 0; !isDone; ++cut) {
      ASSERT_LT(cut, 2000);
      Storage.reset();
      Storage.put(kStorePath, damaged);
      {
        BookmarkStore store;
        store.load(kCache);
        HalFile::changesLeft = cut;
        store.save();
        isDone = HalFile::changesLeft > 0;
      }
      HalFile::changesLeft = kPlenty;
      BookmarkStore store;
      store.load(kCache);
      EXPECT_EQ(store.count(), stand) << "cut after " << cut;
      EXPECT_TRUE(Storage.content(kStorePath) == damaged || Storage.content(kUnreadPath) == damaged)
          << "cut after " << cut;
      EXPECT_TRUE(store.save());
      EXPECT_TRUE(Storage.content(kUnreadPath) == damaged || Storage.content(std::string(kUnreadPath) + "2") == damaged)
          << "cut after " << cut;
    }
  }
}

// ---- Whose text is still to be named

TEST_F(Bookmarks, AStarMovedOrMadeIsOwedAName) {
  putStars(3);
  BookmarkStore store;
  store.load(kCache);
  EXPECT_EQ(store.namesOwedFrom(), 3u);
  store.toggle(3, 7);
  EXPECT_EQ(store.namesOwedFrom(), 3u) << "the new one is the fourth";
  store.save();
  store.namesTriedTo(4);
  EXPECT_EQ(store.namesOwedFrom(), 4u);
  store.oweNamesFrom(2);
  store.oweNamesFrom(3);
  EXPECT_EQ(store.namesOwedFrom(), 2u);
  store.removeAt(0);
  EXPECT_EQ(store.namesOwedFrom(), 1u) << "the same one";

  // Moved from the old text reader, and not named before the book was closed.
  editStar(store, 1, [](Bookmark&, StarAnchor& anchor) {
    anchor.layout = StarAnchor::kNotLaidOut;
    anchor.xpath.clear();
  });
  store.load(kCache);
  EXPECT_EQ(store.namesOwedFrom(), 1u);
}
