// FolderWalk::eachFile(): every file below a folder, once, from a walk that closes each folder on
// the way down and seeks back into its listing on the way up. Runs over a real directory tree
// through the stdio storage shim, whose folder positions stand in for SdFat's.
#include <FolderWalk.h>
#include <HalStorage.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

class FolderWalkTest : public ::testing::Test {
 protected:
  void SetUp() override {
    const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
    root_ = (fs::path(FOLDER_WALK_ROOT) / info->name()).generic_string();
    fs::remove_all(root_);
    fs::create_directories(root_);
  }
  void TearDown() override {
    HalFile::cutListings.clear();
    HalFile::namelessEntry = "?";
    fs::remove_all(root_);
  }

  // Makes the file `rel` below the root and returns the path the walk should hand over.
  std::string file(const std::string& rel) {
    const fs::path path = fs::path(root_) / rel;
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << "x";
    return path.generic_string();
  }
  void folder(const std::string& rel) const { fs::create_directories(fs::path(root_) / rel); }

  // Every path handed over, with how often.
  std::map<std::string, int> walk(const std::string& dir, bool* ok = nullptr) {
    std::map<std::string, int> seen;
    const bool walked = FolderWalk::eachFile(
        dir,
        [](const std::string& path, void* ctx) {
          ++(*static_cast<std::map<std::string, int>*>(ctx))[path];
          return true;
        },
        &seen);
    if (ok != nullptr) *ok = walked;
    return seen;
  }
  static std::map<std::string, int> once(const std::vector<std::string>& paths) {
    std::map<std::string, int> expected;
    for (const auto& path : paths) expected[path] = 1;
    return expected;
  }

  std::string root_;
};

// The files listed after a folder are the ones the walk reaches by seeking back into the listing it
// left for that folder.
TEST_F(FolderWalkTest, FilesAroundFoldersAreEachHandedOverOnce) {
  const std::vector<std::string> expected = {
      file("a.epub"),       file("b/1.epub"), file("b/c/2.epub"), file("b/c/3.txt"),        file("b/d.epub"),
      file("b/e/f/4.epub"), file("b/z.epub"), file("m.epub"),     file("n/only/deep.epub"), file("z.epub"),
  };
  folder("b/empty");
  folder("y/empty/too");

  bool ok = false;
  EXPECT_EQ(walk(root_, &ok), once(expected));
  EXPECT_TRUE(ok);
}

// What the queue of folders to visit paid for with a path each: a level of many folders. Kept
// at 500 because the shim lists a folder afresh on every reopen.
TEST_F(FolderWalkTest, AWideLevelIsWalkedToTheLastFolder) {
  std::vector<std::string> expected;
  for (int i = 0; i < 500; ++i) {
    char rel[32];
    snprintf(rel, sizeof(rel), "Author %04d/book.epub", i);
    expected.push_back(file(rel));
  }
  expected.push_back(file("zz.epub"));

  EXPECT_EQ(walk(root_), once(expected));
}

// Deeper than the levels the walk reserves for, so its stack of positions grows.
TEST_F(FolderWalkTest, ADeepTreeIsWalkedToTheBottom) {
  std::string rel;
  std::vector<std::string> expected;
  for (int level = 0; level < 40; ++level) {
    rel += "d/";
    expected.push_back(file(rel + "book.epub"));
    expected.push_back(file(rel + "x/after.epub"));  // listed after "d": reached on the way back up
  }

  EXPECT_EQ(walk(root_), once(expected));
}

TEST_F(FolderWalkTest, AFolderGivenWithATrailingSlashGivesPlainPaths) {
  const std::string book = file("sub/book.epub");

  EXPECT_EQ(walk(root_ + "/"), once({book}));
}

TEST_F(FolderWalkTest, AnythingButAFolderIsNotWalked) {
  const std::string book = file("book.epub");
  bool ok = true;

  EXPECT_TRUE(walk(book, &ok).empty());
  EXPECT_FALSE(ok);
  EXPECT_TRUE(walk(root_ + "/missing", &ok).empty());
  EXPECT_FALSE(ok);
}

TEST_F(FolderWalkTest, AFolderTheCallerDoesNotWantIsLeftOut) {
  const std::vector<std::string> expected = {file("a.epub"), file("b/1.epub"), file("z.epub")};
  file(".hidden/2.epub");
  file("b/.hidden/deep/3.epub");
  std::map<std::string, int> seen;
  EXPECT_TRUE(FolderWalk::eachFile(
      root_,
      [](const std::string& path, void* ctx) {
        ++(*static_cast<std::map<std::string, int>*>(ctx))[path];
        return true;
      },
      &seen, [](const std::string& path, void*) { return path[path.rfind('/') + 1] != '.'; }));
  EXPECT_EQ(seen, once(expected));
}

TEST_F(FolderWalkTest, AVisitorCanEndTheWalk) {
  for (const char* rel : {"a.epub", "b/1.epub", "b/c/2.epub", "z.epub"}) file(rel);
  int seen = 0;
  EXPECT_FALSE(
      FolderWalk::eachFile(root_, [](const std::string&, void* ctx) { return ++*static_cast<int*>(ctx) < 2; }, &seen));
  EXPECT_EQ(seen, 2);
}

// A card error ends a listing like its last entry does. What is behind it is lost to the walk, and the caller has to
// know: it takes a book it was not handed for one that is not there.
TEST_F(FolderWalkTest, AListingTheCardCutsShortIsSaid) {
  const std::vector<std::string> expected = {file("a.epub"), file("b/1.epub"), file("z.epub")};
  file("b/2.epub");
  file("b/3/4.epub");
  HalFile::cutListings[root_ + "/b"] = 1;
  bool ok = true;
  EXPECT_EQ(walk(root_, &ok), once(expected));
  EXPECT_FALSE(ok);
}

// The empty name of a folder made the path of the folder it lies in, and the walk went round in it for good.
TEST_F(FolderWalkTest, AnEntryWithoutANameIsLeftOutAndSaid) {
  const std::vector<std::string> expected = {file("a.epub"), file("z.epub")};
  file("nameless/1.epub");
  HalFile::namelessEntry = "nameless";
  bool ok = true;
  EXPECT_EQ(walk(root_, &ok), once(expected));
  EXPECT_FALSE(ok);
}

TEST_F(FolderWalkTest, AnEmptyFolderHandsOverNothing) {
  bool ok = false;

  EXPECT_TRUE(walk(root_, &ok).empty());
  EXPECT_TRUE(ok);
}

// FolderWalk::removeTree(): a folder and everything below it, in as many calls as its visitor asks for.
class FolderRemoveTest : public FolderWalkTest {
 protected:
  struct Run {
    std::vector<std::string> removed;
    size_t stopAfter = SIZE_MAX;  // files, counted per call
    size_t inCall = 0;
    bool goneWhenTold = true;  // each file was off the card by the time it was handed over
  };

  // Deletes for real, on this computer: only ever below the test's own folder.
  FolderWalk::Removal remove(const std::string& rel, Run& run) const {
    if (rel.empty() || rel.front() == '/' || rel.find("..") != std::string::npos || root_.size() < 10) std::abort();
    run.inCall = 0;
    return FolderWalk::removeTree(
        root_ + "/" + rel,
        [](const std::string& path, void* ctx) {
          auto& r = *static_cast<Run*>(ctx);
          r.removed.push_back(path);
          r.goneWhenTold = r.goneWhenTold && !fs::exists(path);
          return ++r.inCall < r.stopAfter;
        },
        &run);
  }
  bool there(const std::string& rel) const { return fs::exists(fs::path(root_) / rel); }
  static std::vector<std::string> sorted(std::vector<std::string> paths) {
    std::sort(paths.begin(), paths.end());
    return paths;
  }
};

TEST_F(FolderRemoveTest, AFolderGoesWithEverythingInItAndEachFileIsHandedOver) {
  const std::vector<std::string> files = {file("gone/a.epub"), file("gone/b/c/deep.epub"), file("gone/b/z.txt"),
                                          file("gone/.hidden"), file("gone/z.epub")};
  folder("gone/empty/too");
  file("kept.epub");
  file("gone too/kept.epub");  // a neighbour whose name begins alike

  Run run;
  EXPECT_EQ(remove("gone", run), FolderWalk::Removal::Done);
  EXPECT_EQ(sorted(run.removed), sorted(files));
  EXPECT_TRUE(run.goneWhenTold);
  EXPECT_FALSE(there("gone"));
  EXPECT_TRUE(there("kept.epub"));
  EXPECT_TRUE(there("gone too/kept.epub"));
}

TEST_F(FolderRemoveTest, AnEmptyFolderGoes) {
  folder("gone");

  Run run;
  EXPECT_EQ(remove("gone", run), FolderWalk::Removal::Done);
  EXPECT_TRUE(run.removed.empty());
  EXPECT_FALSE(there("gone"));
}

// The web server answers between two calls: a visitor that has had enough stops the removal, and the
// next call goes on with what is left.
TEST_F(FolderRemoveTest, AStoppedRemovalIsFinishedByFurtherCalls) {
  std::vector<std::string> files;
  for (int i = 0; i < 20; ++i) {
    char rel[32];
    snprintf(rel, sizeof(rel), "gone/Author %02d/book.epub", i);
    files.push_back(file(rel));
  }

  Run run;
  run.stopAfter = 3;
  int calls = 1;
  while (remove("gone", run) == FolderWalk::Removal::More) {
    ASSERT_TRUE(there("gone"));
    ASSERT_LT(++calls, 100);
  }
  EXPECT_EQ(calls, 7);  // six that stop after three files, then the last two files and the folder
  EXPECT_EQ(sorted(run.removed), sorted(files));
  EXPECT_FALSE(there("gone"));
}

TEST_F(FolderRemoveTest, AFolderGivenWithATrailingSlashGivesPlainPaths) {
  const std::string book = file("gone/sub/book.epub");

  Run run;
  EXPECT_EQ(remove("gone/", run), FolderWalk::Removal::Done);
  EXPECT_EQ(run.removed, std::vector<std::string>{book});
  EXPECT_FALSE(there("gone"));
}

TEST_F(FolderRemoveTest, AnythingButAFolderIsRefusedAndStays) {
  file("book.epub");

  Run run;
  EXPECT_EQ(remove("book.epub", run), FolderWalk::Removal::Failed);
  EXPECT_TRUE(there("book.epub"));
  EXPECT_EQ(remove("missing", run), FolderWalk::Removal::Failed);
  EXPECT_TRUE(run.removed.empty());
}

}  // namespace
