// A catalog page's entries on the card: written as the page arrives, read row by row.
#include <esp_heap_caps.h>
#include <gtest/gtest.h>

#include <string>

#include "HalStorage.h"
#include "util/OpdsEntryList.h"

namespace {

const std::string kServer = "http://books.example/opds";

OpdsEntry folder(const std::string& title) {
  OpdsEntry entry;
  entry.type = OpdsEntryType::NAVIGATION;
  entry.title = title;
  entry.href = "http://books.example/" + title;
  return entry;
}

OpdsEntry book(const std::string& title) {
  OpdsEntry entry;
  entry.type = OpdsEntryType::BOOK;
  entry.title = title;
  entry.author = "Ada";
  entry.href = "http://books.example/" + title + ".epub";
  entry.id = "uuid:" + title;
  entry.summary = "About " + title;
  entry.imageHref = "http://books.example/" + title + ".jpg";
  entry.acquisitionLinks = {{entry.href, "application/epub+zip", "epub", ".epub"},
                            {entry.href + "3", "application/epub+zip", "epub3", ".epub"}};
  return entry;
}

class OpdsEntryListTest : public testing::Test {
 protected:
  void SetUp() override { Storage.reset(); }
  void TearDown() override { Storage.reset(); }

  static bool fill(OpdsEntryList& list, const int folders, const std::string& searchTemplate = "") {
    if (!list.begin()) return false;
    for (int i = 0; i < folders; i++) list.add(folder("folder " + std::to_string(i)));
    return list.finish(searchTemplate);
  }
};

}  // namespace

TEST_F(OpdsEntryListTest, GivesEveryEntryBackWhole) {
  OpdsEntryList list;
  ASSERT_TRUE(list.begin());
  list.add(folder("New"));
  list.add(book("Poems"));
  ASSERT_TRUE(list.finish(""));

  ASSERT_EQ(list.size(), 2u);
  EXPECT_EQ(list.at(0).type, OpdsEntryType::NAVIGATION);
  EXPECT_EQ(list.at(0).title, "New");
  const OpdsEntry read = list.at(1);
  const OpdsEntry wanted = book("Poems");
  EXPECT_EQ(read.type, OpdsEntryType::BOOK);
  EXPECT_EQ(read.title, wanted.title);
  EXPECT_EQ(read.author, wanted.author);
  EXPECT_EQ(read.href, wanted.href);
  EXPECT_EQ(read.id, wanted.id);
  EXPECT_EQ(read.summary, wanted.summary);
  EXPECT_EQ(read.imageHref, wanted.imageHref);
  ASSERT_EQ(read.acquisitionLinks.size(), 2u);
  EXPECT_EQ(read.acquisitionLinks[1].href, wanted.acquisitionLinks[1].href);
  EXPECT_EQ(read.acquisitionLinks[1].formatKey, "epub3");
}

// It used to end after 2,000 entries, and only the log said so.
TEST_F(OpdsEntryListTest, APageOfThousandsOfEntriesIsWhole) {
  OpdsEntryList list;
  ASSERT_TRUE(fill(list, 5000));
  ASSERT_EQ(list.size(), 5000u);
  for (const int row : {0, 31, 32, 1999, 2000, 2001, 4999}) {
    EXPECT_EQ(list.at(row).title, "folder " + std::to_string(row));
  }
}

TEST_F(OpdsEntryListTest, ThePreviousPageStandsFirst) {
  OpdsEntryList list;
  ASSERT_TRUE(list.begin());
  list.add(folder("a"));
  list.add(folder("b"));
  list.addInFront(folder("Previous page"));
  list.add(folder("Next page"));
  ASSERT_TRUE(list.finish(""));

  ASSERT_EQ(list.size(), 4u);
  EXPECT_EQ(list.at(0).title, "Previous page");
  EXPECT_EQ(list.at(1).title, "a");
  EXPECT_EQ(list.at(2).title, "b");
  EXPECT_EQ(list.at(3).title, "Next page");
}

TEST_F(OpdsEntryListTest, APageIsReadThroughOneOpenFile) {
  OpdsEntryList list;
  ASSERT_TRUE(fill(list, 40));
  OpdsEntryList::Reader page(list);
  // Gone from the card: what is read now comes through the file already open.
  Storage.failOpen.insert(HalStorage::key(OpdsScratch::kPage));
  EXPECT_EQ(page.at(7).title, "folder 7");
  EXPECT_EQ(page.at(39).title, "folder 39");
  EXPECT_EQ(page.at(3).title, "folder 3");
  EXPECT_TRUE(list.at(7).title.empty());
}

TEST_F(OpdsEntryListTest, NothingIsBehindTheLastRow) {
  OpdsEntryList list;
  EXPECT_EQ(list.size(), 0u);
  EXPECT_TRUE(list.at(0).title.empty());
  ASSERT_TRUE(fill(list, 3));
  EXPECT_TRUE(list.at(3).title.empty());
}

// The screen may draw while the next page arrives.
TEST_F(OpdsEntryListTest, IsEmptyUntilItIsFinished) {
  OpdsEntryList list;
  ASSERT_TRUE(fill(list, 3));
  ASSERT_TRUE(list.begin());
  EXPECT_EQ(list.size(), 0u);
  list.add(folder("a"));
  EXPECT_EQ(list.size(), 0u);
  ASSERT_TRUE(list.finish(""));
  EXPECT_EQ(list.size(), 1u);
}

TEST_F(OpdsEntryListTest, AFullCardLeavesNoHalfList) {
  OpdsEntryList list;
  Storage.writeBudget = 200;
  EXPECT_FALSE(fill(list, 40));
  EXPECT_EQ(list.size(), 0u);
  EXPECT_EQ(Storage.entries.size(), 0u);
}

// The download is to end there: what is left of the page may be megabytes.
TEST_F(OpdsEntryListTest, SaysAtOnceWhenTheCardTakesNoMore) {
  OpdsEntryList list;
  Storage.writeBudget = 200;
  ASSERT_TRUE(list.begin());
  EXPECT_FALSE(list.failed());
  list.add(folder("a"));
  EXPECT_FALSE(list.failed());
  for (int i = 0; i < 10; i++) list.add(folder("b"));
  EXPECT_TRUE(list.failed());

  Storage.writeBudget = -1;
  ASSERT_TRUE(list.begin());
  EXPECT_FALSE(list.failed());
}

TEST_F(OpdsEntryListTest, ClearedItLeavesNothingOnTheCard) {
  OpdsEntryList list;
  ASSERT_TRUE(fill(list, 40));
  EXPECT_EQ(Storage.entries.size(), 1u);
  list.clear();
  EXPECT_EQ(list.size(), 0u);
  EXPECT_EQ(Storage.entries.size(), 0u);
}

// Left by a power cut while a page arrived.
TEST_F(OpdsEntryListTest, ClearedItTakesTheLeftoversOfACutAlong) {
  {
    OpdsEntryList cut;
    ASSERT_TRUE(cut.begin());
    cut.add(folder("a"));
  }
  ASSERT_EQ(Storage.entries.size(), 2u);
  OpdsEntryList list;
  list.clear();
  EXPECT_EQ(Storage.entries.size(), 0u);
}

TEST_F(OpdsEntryListTest, ATextTheHeapHasNoRoomForIsLeftOut) {
  OpdsEntryList list;
  ASSERT_TRUE(list.begin());
  OpdsEntry wordy = book("Poems");
  wordy.summary.assign(20000, 'x');
  list.add(wordy);
  ASSERT_TRUE(list.finish(""));
  const HostLargestFreeBlock small(10000);
  const OpdsEntry read = list.at(0);
  EXPECT_EQ(read.title, "Poems");
  EXPECT_TRUE(read.summary.empty());
  EXPECT_EQ(read.imageHref, wordy.imageHref);
  EXPECT_EQ(read.acquisitionLinks.size(), 2u);
}

// ---- The root page, kept for the next time ----

TEST_F(OpdsEntryListTest, TheRootPageOpensFromTheCard) {
  OpdsEntryList list;
  ASSERT_TRUE(fill(list, 3000, "http://books.example/search?q={searchTerms}"));
  OpdsRootPage::keep(kServer, list);
  list.clear();

  OpdsEntryList next;
  std::string searchTemplate;
  ASSERT_TRUE(OpdsRootPage::open(kServer, next, searchTemplate));
  EXPECT_EQ(searchTemplate, "http://books.example/search?q={searchTerms}");
  ASSERT_EQ(next.size(), 3000u);
  EXPECT_EQ(next.at(0).title, "folder 0");
  EXPECT_EQ(next.at(2999).title, "folder 2999");
}

TEST_F(OpdsEntryListTest, AnotherCatalogHasNone) {
  OpdsEntryList list;
  ASSERT_TRUE(fill(list, 3));
  OpdsRootPage::keep(kServer, list);
  OpdsEntryList next;
  std::string searchTemplate;
  EXPECT_FALSE(OpdsRootPage::open("http://other.example/opds", next, searchTemplate));
  EXPECT_EQ(next.size(), 0u);
}

TEST_F(OpdsEntryListTest, ARootThatOnlySearchesIsKeptToo) {
  OpdsEntryList list;
  ASSERT_TRUE(fill(list, 0, "http://books.example/search?q={searchTerms}"));
  OpdsRootPage::keep(kServer, list);
  OpdsEntryList next;
  std::string searchTemplate;
  ASSERT_TRUE(OpdsRootPage::open(kServer, next, searchTemplate));
  EXPECT_FALSE(searchTemplate.empty());
}

TEST_F(OpdsEntryListTest, AnEmptyRootLeavesTheKeptOne) {
  OpdsEntryList list;
  ASSERT_TRUE(fill(list, 3));
  OpdsRootPage::keep(kServer, list);
  ASSERT_TRUE(fill(list, 0));
  OpdsRootPage::keep(kServer, list);
  OpdsEntryList next;
  std::string searchTemplate;
  ASSERT_TRUE(OpdsRootPage::open(kServer, next, searchTemplate));
  EXPECT_EQ(next.size(), 3u);
}

// Its folders alone were kept, and the books were missing at every later open.
TEST_F(OpdsEntryListTest, ARootWithBooksIsFetchedEachTime) {
  OpdsEntryList list;
  ASSERT_TRUE(fill(list, 3, "http://books.example/search?q={searchTerms}"));
  OpdsRootPage::keep(kServer, list);

  ASSERT_TRUE(list.begin());
  list.add(folder("New"));
  list.add(book("Poems"));
  ASSERT_TRUE(list.finish("http://books.example/search?q={searchTerms}"));
  OpdsRootPage::keep(kServer, list);

  OpdsEntryList next;
  std::string searchTemplate;
  EXPECT_FALSE(OpdsRootPage::open(kServer, next, searchTemplate));
}

TEST_F(OpdsEntryListTest, TheRootPageOfAnEarlierFirmwareGoes) {
  OpdsEntryList list;
  ASSERT_TRUE(fill(list, 3));
  OpdsRootPage::keep(kServer, list);
  std::string kept;
  for (const auto& [key, entry] : Storage.entries) {
    if (key != OpdsScratch::kPage) kept = entry.name;
  }
  ASSERT_FALSE(kept.empty());
  const std::string old = kept.substr(0, kept.rfind('.')) + ".json";
  Storage.put(old, "{}");
  OpdsRootPage::keep(kServer, list);
  EXPECT_FALSE(Storage.exists(old.c_str()));
  EXPECT_TRUE(Storage.exists(kept.c_str()));
}

TEST_F(OpdsEntryListTest, ADamagedRootPageIsNotOpened) {
  OpdsEntryList list;
  ASSERT_TRUE(fill(list, 30));
  OpdsRootPage::keep(kServer, list);
  std::string kept;
  for (const auto& [key, entry] : Storage.entries) {
    if (key != OpdsScratch::kPage) kept = key;
  }
  const std::string whole = Storage.entries[kept].content;
  std::string searchTemplate;
  for (size_t length = 0; length < whole.size(); length += 7) {
    Storage.entries[kept].content = whole.substr(0, length);
    OpdsEntryList next;
    EXPECT_FALSE(OpdsRootPage::open(kServer, next, searchTemplate)) << length;
    EXPECT_EQ(next.size(), 0u);
  }
}

// What a power cut between the two renames of a replace leaves.
TEST_F(OpdsEntryListTest, ARootPageSetAsideComesBack) {
  OpdsEntryList list;
  ASSERT_TRUE(fill(list, 3));
  OpdsRootPage::keep(kServer, list);
  std::string kept;
  for (const auto& [key, entry] : Storage.entries) {
    if (key != OpdsScratch::kPage) kept = entry.name;
  }
  ASSERT_TRUE(Storage.rename(kept.c_str(), (kept + ".old").c_str()));
  OpdsEntryList next;
  std::string searchTemplate;
  EXPECT_TRUE(OpdsRootPage::open(kServer, next, searchTemplate));
  EXPECT_EQ(next.size(), 3u);
}
