// FileReplace::replace(): a file put in the place of another never loses the one that was there,
// whichever step fails.

#include <FileReplace.h>
#include <FileRespell.h>
#include <gtest/gtest.h>

#include <string>

#include "HalStorage.h"

namespace {

constexpr char kBook[] = "/Books/Dune.epub";
constexpr char kAside[] = "/Books/Dune.epub.old";
constexpr char kFresh[] = "/Books/Dune.epub.part";

class FileReplaceTest : public ::testing::Test {
 protected:
  void SetUp() override { Storage.reset(); }
  void TearDown() override { Storage.reset(); }
  static void failRename(const char* from) { Storage.failRenameFrom.insert(HalStorage::key(from)); }
};

TEST_F(FileReplaceTest, WithNothingThereTheFileMovesIn) {
  Storage.put(kFresh, "new");

  EXPECT_TRUE(FileReplace::replace(kFresh, kBook));

  EXPECT_EQ(Storage.content(kBook), "new");
  EXPECT_FALSE(Storage.exists(kFresh));
}

TEST_F(FileReplaceTest, TheOldFileIsReplacedAndGone) {
  Storage.put(kBook, "old");
  Storage.put(kFresh, "new");

  EXPECT_TRUE(FileReplace::replace(kFresh, kBook));

  EXPECT_EQ(Storage.content(kBook), "new");
  EXPECT_FALSE(Storage.exists(kFresh));
  EXPECT_FALSE(Storage.exists(kAside));
}

TEST_F(FileReplaceTest, AFailedMoveInPutsTheOldFileBack) {
  Storage.put(kBook, "old");
  Storage.put(kFresh, "new");
  failRename(kFresh);

  EXPECT_FALSE(FileReplace::replace(kFresh, kBook));

  EXPECT_EQ(Storage.content(kBook), "old");
  EXPECT_EQ(Storage.content(kFresh), "new");  // the caller's to remove
  EXPECT_FALSE(Storage.exists(kAside));
}

TEST_F(FileReplaceTest, WhenPuttingItBackFailsTooTheOldFileStaysAside) {
  Storage.put(kBook, "old");
  Storage.put(kFresh, "new");
  failRename(kFresh);
  failRename(kAside);

  EXPECT_FALSE(FileReplace::replace(kFresh, kBook));

  EXPECT_EQ(Storage.content(kAside), "old");
  EXPECT_EQ(Storage.content(kFresh), "new");
}

TEST_F(FileReplaceTest, AnOldFileThatCannotBeSetAsideIsLeftAlone) {
  Storage.put(kBook, "old");
  Storage.put(kFresh, "new");
  failRename(kBook);

  EXPECT_FALSE(FileReplace::replace(kFresh, kBook));

  EXPECT_EQ(Storage.content(kBook), "old");
  EXPECT_EQ(Storage.content(kFresh), "new");
  EXPECT_FALSE(Storage.exists(kAside));
}

TEST_F(FileReplaceTest, AFileAlreadyNamedLikeTheAsideIsNeverOverwritten) {
  Storage.put(kBook, "old");
  Storage.put(kFresh, "new");
  Storage.put(kAside, "the user's");

  EXPECT_FALSE(FileReplace::replace(kFresh, kBook));

  EXPECT_EQ(Storage.content(kBook), "old");
  EXPECT_EQ(Storage.content(kFresh), "new");
  EXPECT_EQ(Storage.content(kAside), "the user's");
}

TEST_F(FileReplaceTest, AFolderIsNotReplaced) {
  Storage.putFolder(kBook);
  Storage.put(kFresh, "new");

  EXPECT_FALSE(FileReplace::replace(kFresh, kBook));

  EXPECT_TRUE(Storage.open(kBook).isDirectory());
  EXPECT_EQ(Storage.content(kFresh), "new");
  EXPECT_FALSE(Storage.exists(kAside));
}

TEST_F(FileReplaceTest, AnAsideThatCannotBeRemovedStillCountsAsReplaced) {
  Storage.put(kBook, "old");
  Storage.put(kFresh, "new");
  Storage.failRemove.insert(HalStorage::key(kAside));

  EXPECT_TRUE(FileReplace::replace(kFresh, kBook));

  EXPECT_EQ(Storage.content(kBook), "new");
  EXPECT_EQ(Storage.content(kAside), "old");
}

// A WebDAV MOVE from /Books/Dune.epub to /books/dune.EPUB names one file twice on FAT. Removing
// the destination to make room removed the source. The handlers ask the HAL first
// (HalStorage::areSameFile); replace() itself still keeps the file if one does not.
TEST_F(FileReplaceTest, TheSameFileNamedTwoWaysIsKept) {
  Storage.put(kBook, "the only copy");

  EXPECT_FALSE(FileReplace::replace(kBook, "/books/dune.EPUB"));

  EXPECT_EQ(Storage.content(kBook), "the only copy");
  EXPECT_FALSE(Storage.exists(kAside));
}

// replaceKeeping(), for a book the File Manager puts back changed: what was there stays, however often.

TEST_F(FileReplaceTest, TheOriginalStaysBesideTheNewBook) {
  Storage.put(kBook, "first");
  Storage.put(kFresh, "second");
  std::string kept;

  EXPECT_TRUE(FileReplace::replaceKeeping(kFresh, kBook, kept));

  EXPECT_EQ(kept, "/Books/Dune.epub.bak");
  EXPECT_EQ(Storage.content(kBook), "second");
  EXPECT_EQ(Storage.content("/Books/Dune.epub.bak"), "first");
  EXPECT_FALSE(Storage.exists(kFresh));
}

// The second time, the older original kept its .bak and the book itself was gone without a copy.
TEST_F(FileReplaceTest, EveryLaterReplaceKeepsItsBookToo) {
  Storage.put(kBook, "1");
  std::string kept;
  for (const char* next : {"2", "3", "4"}) {
    Storage.put(kFresh, next);
    ASSERT_TRUE(FileReplace::replaceKeeping(kFresh, kBook, kept)) << next;
  }

  EXPECT_EQ(kept, "/Books/Dune.epub.bak3");
  EXPECT_EQ(Storage.content(kBook), "4");
  EXPECT_EQ(Storage.content("/Books/Dune.epub.bak"), "1");
  EXPECT_EQ(Storage.content("/Books/Dune.epub.bak2"), "2");
  EXPECT_EQ(Storage.content("/Books/Dune.epub.bak3"), "3");
}

TEST_F(FileReplaceTest, AFailedMoveInPutsTheBookBackAndLeavesTheOlderCopies) {
  Storage.put(kBook, "now");
  Storage.put("/Books/Dune.epub.bak", "older");
  Storage.put(kFresh, "new");
  failRename(kFresh);
  std::string kept;

  EXPECT_FALSE(FileReplace::replaceKeeping(kFresh, kBook, kept));

  EXPECT_EQ(Storage.content(kBook), "now");
  EXPECT_EQ(Storage.content("/Books/Dune.epub.bak"), "older");
  EXPECT_FALSE(Storage.exists("/Books/Dune.epub.bak2"));
  EXPECT_EQ(Storage.content(kFresh), "new");  // the caller's to remove
}

TEST_F(FileReplaceTest, ABookThatCannotBeSetAsideStays) {
  Storage.put(kBook, "now");
  Storage.put(kFresh, "new");
  failRename(kBook);
  std::string kept;

  EXPECT_FALSE(FileReplace::replaceKeeping(kFresh, kBook, kept));

  EXPECT_EQ(Storage.content(kBook), "now");
  EXPECT_EQ(Storage.content(kFresh), "new");
  EXPECT_FALSE(Storage.exists("/Books/Dune.epub.bak"));
}

// The power goes between the two renames. The card then holds what it holds when neither the new book can move in nor
// the old one back: the book as its copy, the new one under its upload name, and the note.
TEST_F(FileReplaceTest, AReplaceCutShortIsUndoneAtTheNextStart) {
  Storage.put(kBook, "now");
  Storage.put("/Books/Dune.epub.bak", "older");
  Storage.put(kFresh, "new");
  Storage.failRenameTo.insert(kBook);
  std::string kept;
  EXPECT_FALSE(FileReplace::replaceKeeping(kFresh, kBook, kept));
  Storage.failRenameTo.clear();
  ASSERT_FALSE(Storage.exists(kBook));
  ASSERT_EQ(kept, "/Books/Dune.epub.bak2");
  ASSERT_EQ(Storage.content(kept.c_str()), "now");
  ASSERT_TRUE(Storage.exists(FileReplace::kNotePath));

  FileReplace::recoverCutRename();
  EXPECT_EQ(Storage.content(kBook), "now");
  EXPECT_FALSE(Storage.exists("/Books/Dune.epub.bak2"));
  EXPECT_EQ(Storage.content("/Books/Dune.epub.bak"), "older");
  EXPECT_FALSE(Storage.exists(kFresh)) << "no list shows it";
  EXPECT_FALSE(Storage.exists(FileReplace::kNotePath));
}

// The power goes after the second rename, before the note is removed.
TEST_F(FileReplaceTest, AReplaceThatWasDoneStays) {
  Storage.put(kBook, "first");
  Storage.put(kFresh, "second");
  Storage.failRemove.insert(HalStorage::key(FileReplace::kNotePath));
  std::string kept;
  EXPECT_TRUE(FileReplace::replaceKeeping(kFresh, kBook, kept));
  Storage.failRemove.clear();
  ASSERT_TRUE(Storage.exists(FileReplace::kNotePath));

  FileReplace::recoverCutRename();
  EXPECT_EQ(Storage.content(kBook), "second");
  EXPECT_EQ(Storage.content("/Books/Dune.epub.bak"), "first");
  EXPECT_FALSE(Storage.exists(FileReplace::kNotePath));
}

// The power goes after each change to the card in turn, in the middle of the note too, and once more while the next
// start repairs it. After the start that comes through, the book is there under its own name and whole, the new one or
// the old.
TEST_F(FileReplaceTest, WhereverThePowerGoesTheBookIsThereAfterTheNextStart) {
  constexpr int kRepairChanges = 3;  // the rename back, the new file and the note removed
  int withoutBook = 0;
  int withNewBook = 0;
  bool cut = true;
  for (int changes = 0; cut; ++changes) {
    ASSERT_LT(changes, 20);
    for (int repair = 0; repair <= kRepairChanges; ++repair) {
      SCOPED_TRACE(testing::Message() << "cut after " << changes << " changes, the repair after " << repair);
      Storage.reset();
      Storage.put(kBook, "now");
      Storage.put("/Books/Dune.epub.bak", "older");
      Storage.put(kFresh, "new");
      HalFile::changesLeft = changes;
      std::string kept;
      FileReplace::replaceKeeping(kFresh, kBook, kept);
      cut = HalFile::changesLeft == 0;
      if (!Storage.exists(kBook)) ++withoutBook;

      HalFile::changesLeft = repair;
      FileReplace::recoverCutRename();
      HalFile::changesLeft = -1;
      FileReplace::recoverCutRename();

      const bool isNew = Storage.content(kBook) == "new";
      if (isNew) ++withNewBook;
      EXPECT_EQ(Storage.content(kBook), isNew ? "new" : "now");
      EXPECT_EQ(Storage.content("/Books/Dune.epub.bak2"), isNew ? "now" : "<none>");
      EXPECT_EQ(Storage.content("/Books/Dune.epub.bak"), "older");
      EXPECT_FALSE(Storage.exists(FileReplace::kNotePath));
    }
  }
  EXPECT_EQ(withoutBook, 1 + kRepairChanges) << "one of the cuts comes between the two renames";
  EXPECT_GT(withNewBook, 0);
}

// The card took neither name for the first book. The File Manager goes on with the next one, whose note must not take
// the place of the first one's.
TEST_F(FileReplaceTest, TheNextBookPutsAStrandedOneBack) {
  Storage.put(kBook, "now");
  Storage.put(kFresh, "new");
  Storage.put("/Books/Emma.epub", "Emma");
  Storage.put("/Books/Emma.epub.new", "new Emma");
  Storage.failRenameTo.insert(kBook);
  std::string kept;
  EXPECT_FALSE(FileReplace::replaceKeeping(kFresh, kBook, kept));
  ASSERT_FALSE(Storage.exists(kBook));
  Storage.failRenameTo.clear();

  EXPECT_TRUE(FileReplace::replaceKeeping("/Books/Emma.epub.new", "/Books/Emma.epub", kept));
  EXPECT_EQ(Storage.content("/Books/Emma.epub"), "new Emma");
  EXPECT_EQ(Storage.content("/Books/Emma.epub.bak"), "Emma");
  EXPECT_EQ(Storage.content(kBook), "now");
  EXPECT_FALSE(Storage.exists(FileReplace::kNotePath));
}

TEST_F(FileReplaceTest, AStrandedBookKeepsItsNoteWhileTheNextOnesAreReplaced) {
  Storage.put(kBook, "now");
  Storage.put(kFresh, "new");
  Storage.put("/Books/Emma.epub", "Emma");
  Storage.put("/Books/Emma.epub.new", "new Emma");
  Storage.put("/Books/Ulysses.epub", "Ulysses");
  Storage.failRenameTo.insert(kBook);
  std::string kept;
  EXPECT_FALSE(FileReplace::replaceKeeping(kFresh, kBook, kept));

  EXPECT_TRUE(FileReplace::replaceKeeping("/Books/Emma.epub.new", "/Books/Emma.epub", kept));
  EXPECT_EQ(Storage.content("/Books/Emma.epub"), "new Emma");
  EXPECT_TRUE(FileRespell::respell("/Books/Ulysses.epub", "/Books/ULYSSES.epub"));
  EXPECT_EQ(Storage.spelling("/Books/Ulysses.epub"), "/Books/ULYSSES.epub");
  EXPECT_FALSE(Storage.exists(kBook));
  ASSERT_TRUE(Storage.exists(FileReplace::kNotePath));

  Storage.failRenameTo.clear();
  FileReplace::recoverCutRename();
  EXPECT_EQ(Storage.content(kBook), "now");
  EXPECT_FALSE(Storage.exists(FileReplace::kNotePath));
}

// Whatever the card does not answer for, the note waits until it does.
TEST_F(FileReplaceTest, ACardErrorKeepsTheNote) {
  Storage.put(kBook, "now");
  Storage.put(kFresh, "new");
  Storage.failRenameTo.insert(kBook);
  std::string kept;
  EXPECT_FALSE(FileReplace::replaceKeeping(kFresh, kBook, kept));
  Storage.failRenameTo.clear();

  for (const std::string& unanswered : {std::string(FileReplace::kNotePath), kept, std::string(kBook)}) {
    SCOPED_TRACE(unanswered);
    Storage.failLookup.insert(HalStorage::key(unanswered));
    FileReplace::recoverCutRename();
    Storage.failLookup.clear();
    EXPECT_EQ(Storage.content(kept), "now");
    EXPECT_TRUE(Storage.exists(FileReplace::kNotePath));
  }
  HalFile::failReadsFrom = 0;
  FileReplace::recoverCutRename();
  HalFile::failReadsFrom = -1;
  EXPECT_TRUE(Storage.exists(FileReplace::kNotePath));
  Storage.failOpen.insert(FileReplace::kNotePath);
  FileReplace::recoverCutRename();
  Storage.failOpen.clear();
  EXPECT_TRUE(Storage.exists(FileReplace::kNotePath));

  FileReplace::recoverCutRename();
  EXPECT_EQ(Storage.content(kBook), "now");
  EXPECT_FALSE(Storage.exists(FileReplace::kNotePath));
}

TEST_F(FileReplaceTest, AReplaceThatEndedLeavesNoNote) {
  Storage.put(kBook, "first");
  Storage.put(kFresh, "second");
  std::string kept;
  EXPECT_TRUE(FileReplace::replaceKeeping(kFresh, kBook, kept));
  EXPECT_FALSE(Storage.exists(FileReplace::kNotePath));

  Storage.put(kFresh, "third");
  failRename(kFresh);
  EXPECT_FALSE(FileReplace::replaceKeeping(kFresh, kBook, kept));
  EXPECT_FALSE(Storage.exists(FileReplace::kNotePath)) << "the old one is back";
  EXPECT_EQ(Storage.content(kFresh), "third");
}

// recover() and replaceOwn(), for the files only the firmware writes.

TEST_F(FileReplaceTest, RecoverPutsTheOnlyCopyBack) {
  Storage.put(kAside, "old");
  EXPECT_TRUE(FileReplace::recover(kBook));
  EXPECT_EQ(Storage.content(kBook), "old");
  EXPECT_FALSE(Storage.exists(kAside));
}

TEST_F(FileReplaceTest, RecoverDropsACopyBesideItsFile) {
  Storage.put(kBook, "new");
  Storage.put(kAside, "old");
  EXPECT_FALSE(FileReplace::recover(kBook));
  EXPECT_EQ(Storage.content(kBook), "new");
  EXPECT_FALSE(Storage.exists(kAside));
}

TEST_F(FileReplaceTest, RecoverWithNothingAsideChangesNothing) {
  EXPECT_FALSE(FileReplace::recover(kBook));
  Storage.put(kBook, "new");
  EXPECT_FALSE(FileReplace::recover(kBook));
  EXPECT_EQ(Storage.content(kBook), "new");
}

TEST_F(FileReplaceTest, RecoverKeepsACopyThatCannotBePutBack) {
  Storage.put(kAside, "old");
  failRename(kAside);
  EXPECT_FALSE(FileReplace::recover(kBook));
  EXPECT_EQ(Storage.content(kAside), "old");
}

// Cut before the old copy was removed: every later replace() refused over it.
// Neither the file nor the one set aside: what a store begun anew needs to know, and a card error does not tell.
TEST_F(FileReplaceTest, AFileIsMissingOnlyWithoutItsCopyAndWithoutACardError) {
  EXPECT_TRUE(FileReplace::isMissing("/a.bin"));
  Storage.put("/a.bin.old", "old");
  EXPECT_FALSE(FileReplace::isMissing("/a.bin"));
  Storage.remove("/a.bin.old");
  for (const char* const path : {"/a.bin", "/a.bin.old"}) {
    SCOPED_TRACE(path);
    Storage.failLookup = {HalStorage::key(path)};
    EXPECT_FALSE(FileReplace::isMissing("/a.bin"));
    Storage.failLookup.clear();
  }
}

TEST_F(FileReplaceTest, AnOwnFileIsRemovedWithItsCopy) {
  EXPECT_TRUE(FileReplace::removeOwn("/a.bin")) << "nothing there is as good as removed";
  Storage.put("/a.bin", "new");
  Storage.put("/a.bin.old", "old");
  EXPECT_TRUE(FileReplace::removeOwn("/a.bin"));
  EXPECT_TRUE(FileReplace::isMissing("/a.bin"));
}

TEST_F(FileReplaceTest, AnOwnFileTheCardGaveAnErrorForIsNotTakenForRemoved) {
  Storage.put("/a.bin", "new");
  Storage.failLookup = {HalStorage::key("/a.bin")};
  EXPECT_FALSE(FileReplace::removeOwn("/a.bin"));
  Storage.failLookup = {HalStorage::key("/a.bin.old")};
  EXPECT_FALSE(FileReplace::removeOwn("/a.bin"));
  Storage.failLookup.clear();
  EXPECT_FALSE(FileReplace::isMissing("/a.bin"));
}

TEST_F(FileReplaceTest, AReplaceOfAnOwnFileIsNotRefusedOverALeftOver) {
  Storage.put(kBook, "old");
  Storage.put(kAside, "older");
  Storage.put(kFresh, "new");
  EXPECT_FALSE(FileReplace::replace(kFresh, kBook));
  EXPECT_TRUE(FileReplace::replaceOwn(kFresh, kBook));
  EXPECT_EQ(Storage.content(kBook), "new");
  EXPECT_FALSE(Storage.exists(kAside));
  EXPECT_FALSE(Storage.exists(kFresh));
}

// Cut between the renames, then a replace whose new file cannot move in: the recovered copy stays.
TEST_F(FileReplaceTest, AFailedReplaceOfAnOwnFileKeepsTheRecoveredCopy) {
  Storage.put(kAside, "old");
  Storage.put(kFresh, "new");
  failRename(kFresh);
  EXPECT_FALSE(FileReplace::replaceOwn(kFresh, kBook));
  EXPECT_EQ(Storage.content(kBook), "old");
}

}  // namespace
