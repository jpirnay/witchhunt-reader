// Whether a folder holds a book anywhere below it: the Library's Books tab leaves out the folders
// that do not. Runs over a real directory tree through the stdio storage shim.
#include <FolderSearch.h>
#include <HalStorage.h>
#include <gtest/gtest.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>

#include "test/shims/HostTempDir.h"

namespace fs = std::filesystem;

namespace {

bool isBook(const char* name) {
  const std::string n(name);
  return n.size() > 5 && n.compare(n.size() - 5, 5, ".epub") == 0;
}

bool notHidden(const char* name) { return name[0] != '.'; }

// What a test tells the search it already knows, and what the search reports back.
struct Memo {
  std::map<std::string, int> known;
  std::set<std::string> foundNone;
  bool stop = false;
};

class FolderSearchTest : public ::testing::Test {
 protected:
  void SetUp() override {
    const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
    root_ = (hostTempDir() / ("folder_search_" + std::string(info->name()))).generic_string();
    fs::remove_all(root_);
    fs::create_directories(root_);
  }
  void TearDown() override {
    HalFile::cutListings.clear();
    fs::remove_all(root_);
  }

  void file(const std::string& rel) const {
    const fs::path path = fs::path(root_) / rel;
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << "x";
  }
  void folder(const std::string& rel) const { fs::create_directories(fs::path(root_) / rel); }

  FolderSearch::Rules rules(Memo* memo = nullptr, const int maxDepth = 8) {
    FolderSearch::Rules r;
    r.listable = &notHidden;
    r.wanted = &isBook;
    r.maxDepth = maxDepth;
    if (memo != nullptr) {
      r.user = memo;
      r.known = [](void* user, const std::string& path) {
        const auto& known = static_cast<Memo*>(user)->known;
        const auto it = known.find(path);
        return it == known.end() ? -1 : it->second;
      };
      r.foundNone = [](void* user, const std::string& path) { static_cast<Memo*>(user)->foundNone.insert(path); };
      r.stop = [](void* user) { return static_cast<Memo*>(user)->stop; };
    }
    return r;
  }

  std::string at(const std::string& rel) const { return root_ + "/" + rel; }

  std::string root_;
};

}  // namespace

TEST_F(FolderSearchTest, ABookInTheFolderIsFound) {
  file("Pratchett/Mort.epub");
  EXPECT_TRUE(FolderSearch::anyBelow(at("Pratchett"), rules()));
}

TEST_F(FolderSearchTest, ABookSomeFoldersDownIsFound) {
  file("Pratchett/Discworld/Rincewind/Eric.epub");
  EXPECT_TRUE(FolderSearch::anyBelow(at("Pratchett"), rules()));
}

// The file that ends the search is handed over with its folder: a listing compares it with the book index.
TEST_F(FolderSearchTest, TheFileFoundIsReported) {
  file("Author/cover.jpg");
  file("Author/Series/One.epub");
  file("Author/Series/Two.epub");
  std::string found;
  auto r = rules();
  r.user = &found;
  r.found = [](void* user, const std::string& folder, const char* name, HalFile& entry) {
    *static_cast<std::string*>(user) += folder + "|" + name + "|" + std::to_string(entry.fileSize());
  };
  EXPECT_TRUE(FolderSearch::anyBelow(at("Author"), r));
  EXPECT_EQ(found, at("Author/Series") + "|One.epub|1");
}

TEST_F(FolderSearchTest, AnEmptyFolderHasNone) {
  folder("Empty");
  EXPECT_FALSE(FolderSearch::anyBelow(at("Empty"), rules()));
}

// A folder the card does not read to its end may hold a book: it stays in the Books tab, and nothing is noted about it.
TEST_F(FolderSearchTest, AFolderNotReadToItsEndIsKept) {
  file("Author/cover.jpg");
  file("Author/Series/cover.jpg");
  Memo memo;
  HalFile::cutListings[at("Author/Series")] = 0;
  EXPECT_TRUE(FolderSearch::anyBelow(at("Author"), rules(&memo)));
  EXPECT_TRUE(memo.foundNone.empty());
  HalFile::cutListings.clear();
  EXPECT_FALSE(FolderSearch::anyBelow(at("Author"), rules(&memo)));
  EXPECT_EQ(memo.foundNone.size(), 2u);
}

// What a folder emptied of its books by a PC sync keeps: covers, sidecars, empty subfolders.
TEST_F(FolderSearchTest, CoversSidecarsAndEmptySubfoldersAreNotBooks) {
  file("Leftover/cover.jpg");
  file("Leftover/metadata.opf");
  folder("Leftover/Series/Empty");
  EXPECT_FALSE(FolderSearch::anyBelow(at("Leftover"), rules()));
}

TEST_F(FolderSearchTest, HiddenEntriesArePassedOver) {
  file("Shelf/.trash/Old.epub");
  file("Shelf/.Hidden.epub");
  EXPECT_FALSE(FolderSearch::anyBelow(at("Shelf"), rules()));
}

TEST_F(FolderSearchTest, BooksBelowTheDepthLimitAreNotLookedFor) {
  file("A/B/C/Deep.epub");  // two folder levels below A
  EXPECT_FALSE(FolderSearch::anyBelow(at("A"), rules(nullptr, 1)));
  EXPECT_TRUE(FolderSearch::anyBelow(at("A"), rules(nullptr, 2)));
}

// The folders searched to the end without a book are reported, so they are not walked again.
TEST_F(FolderSearchTest, FoldersSearchedWithoutAFindAreReported) {
  folder("Leftover/Series/Empty");
  file("Leftover/cover.jpg");
  Memo memo;
  EXPECT_FALSE(FolderSearch::anyBelow(at("Leftover"), rules(&memo)));
  EXPECT_EQ(memo.foundNone,
            (std::set<std::string>{at("Leftover"), at("Leftover/Series"), at("Leftover/Series/Empty")}));
}

// A folder cut off by the depth limit was not searched to its end: neither it nor its parents count
// as known to be empty.
TEST_F(FolderSearchTest, AFolderCutOffByTheDepthLimitIsNotReportedEmpty) {
  file("A/B/C/Deep.epub");  // two folder levels below A
  Memo memo;
  EXPECT_FALSE(FolderSearch::anyBelow(at("A"), rules(&memo, 1)));
  EXPECT_EQ(memo.foundNone.count(at("A")), 0u);
}

TEST_F(FolderSearchTest, WhatIsKnownIsAnsweredWithoutWalking) {
  file("Known/Mort.epub");
  folder("Counted");
  Memo memo;
  memo.known[at("Known")] = 0;    // trusted, though a book is there
  memo.known[at("Counted")] = 3;  // trusted, though it is empty
  EXPECT_FALSE(FolderSearch::anyBelow(at("Known"), rules(&memo)));
  EXPECT_TRUE(FolderSearch::anyBelow(at("Counted"), rules(&memo)));
}

TEST_F(FolderSearchTest, AKnownSubfolderIsNotEntered) {
  file("Shelf/Sub/Mort.epub");
  Memo memo;
  memo.known[at("Shelf/Sub")] = 0;
  EXPECT_FALSE(FolderSearch::anyBelow(at("Shelf"), rules(&memo)));
}

// Giving up answers "yes": a folder that may hold books stays listed.
TEST_F(FolderSearchTest, GivingUpKeepsTheFolder) {
  folder("Empty");
  Memo memo;
  memo.stop = true;
  EXPECT_TRUE(FolderSearch::anyBelow(at("Empty"), rules(&memo)));
  EXPECT_TRUE(memo.foundNone.empty());
}

// A subfolder opened by path is searched for in its parent from the first entry: 27 ms apiece, 40 s
// in a folder of 1,800. The entry the listing hands out already is that folder.
TEST_F(FolderSearchTest, OnlyTheFolderAskedAboutIsOpenedByPath) {
  file("A/notes.txt");
  file("A/B/notes.txt");
  file("C/notes.txt");
  HalFile::folderOpens = 0;

  EXPECT_FALSE(FolderSearch::anyBelow(root_, rules()));

  EXPECT_EQ(HalFile::folderOpens, 1u);
}

// A listing that checks each folder it lists hands over the entry it holds: nothing is opened by path,
// not even the folder asked about (4.3 s of a 4.8 s Books listing of 300 author folders on an X3).
TEST_F(FolderSearchTest, AListedEntryIsWalkedWithoutOpeningAnythingByPath) {
  file("Pratchett/Discworld/Mort.epub");
  file("Leftover/cover.jpg");
  folder("Leftover/Series");
  auto listing = Storage.open(root_.c_str());
  ASSERT_TRUE(listing);
  HalFile::folderOpens = 0;

  std::map<std::string, bool> found;
  char name[256];
  for (auto entry = listing.openNextFile(); entry; entry = listing.openNextFile()) {
    entry.getName(name, sizeof(name));
    if (!entry.isDirectory()) continue;
    found[name] = FolderSearch::anyBelow(entry, at(name), rules());
    // Rewound and left open, so the caller can still use it: asked twice, the same answer.
    EXPECT_EQ(FolderSearch::anyBelow(entry, at(name), rules()), found[name]) << name;
  }

  EXPECT_EQ(found, (std::map<std::string, bool>{{"Leftover", false}, {"Pratchett", true}}));
  EXPECT_EQ(HalFile::folderOpens, 0u);
}

TEST_F(FolderSearchTest, AListedEntryThatIsKnownIsNotWalked) {
  file("Known/Mort.epub");
  auto known = Storage.open(at("Known").c_str());
  ASSERT_TRUE(known);
  Memo memo;
  memo.known[at("Known")] = 0;  // trusted, though a book is there
  EXPECT_FALSE(FolderSearch::anyBelow(known, at("Known"), rules(&memo)));
}

TEST_F(FolderSearchTest, AFolderThatIsNotThereHasNone) { EXPECT_FALSE(FolderSearch::anyBelow(at("Missing"), rules())); }
