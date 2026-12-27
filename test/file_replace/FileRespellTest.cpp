// FileRespell: a file or folder gets the same name in another letter case, which FAT takes for a name that is taken.

#include <FileReplace.h>
#include <FileRespell.h>
#include <gtest/gtest.h>

#include "HalStorage.h"

namespace {

constexpr char kBook[] = "/Books/dune.epub";
constexpr char kCapital[] = "/Books/Dune.epub";
constexpr char kBetween[] = "/Books/Dune.epub.renaming";

class FileRespellTest : public ::testing::Test {
 protected:
  void SetUp() override {
    Storage.reset();
    Storage.put(kBook, "the only copy");
  }
  void TearDown() override { Storage.reset(); }
};

TEST_F(FileRespellTest, AnotherLetterCaseIsAnotherSpellingOfTheSameFile) {
  EXPECT_TRUE(FileRespell::isRespelling(kBook, kCapital));
  Storage.putFolder("/Books");
  EXPECT_TRUE(FileRespell::isRespelling("/Books", "/BOOKS"));
}

TEST_F(FileRespellTest, WhatIsNoOtherSpelling) {
  Storage.put("/Books/other.epub", "another book");
  EXPECT_FALSE(FileRespell::isRespelling(kBook, kBook));
  EXPECT_FALSE(FileRespell::isRespelling(kBook, "/Books/new.epub"));    // a free name
  EXPECT_FALSE(FileRespell::isRespelling(kBook, "/Books/other.epub"));  // another file's
  EXPECT_FALSE(FileRespell::isRespelling("/Books/none.epub", kCapital));
  // The folder would keep its spelling, and the book's state go to a path nothing opens.
  EXPECT_FALSE(FileRespell::isRespelling(kBook, "/books/Dune.epub"));
}

TEST_F(FileRespellTest, TheFileHasTheNewSpelling) {
  EXPECT_TRUE(FileRespell::respell(kBook, kCapital));
  EXPECT_EQ(Storage.spelling(kBook), kCapital);
  EXPECT_EQ(Storage.content(kCapital), "the only copy");
  EXPECT_FALSE(Storage.exists(kBetween));
}

TEST_F(FileRespellTest, AFailedSecondStepPutsTheOldNameBack) {
  Storage.failRenameTo.insert(kCapital);
  EXPECT_FALSE(FileRespell::respell(kBook, kCapital));
  EXPECT_EQ(Storage.spelling(kBook), kBook);
  EXPECT_EQ(Storage.content(kBook), "the only copy");
  EXPECT_FALSE(Storage.exists(kBetween));
}

TEST_F(FileRespellTest, WhenGoingBackFailsTooTheFileStaysBetween) {
  Storage.failRenameFrom.insert(HalStorage::key(kBetween));
  EXPECT_FALSE(FileRespell::respell(kBook, kCapital));
  EXPECT_EQ(Storage.content(kBetween), "the only copy");
}

TEST_F(FileRespellTest, ANameBetweenThatIsTakenIsLeftAlone) {
  Storage.put(kBetween, "the user's");
  EXPECT_FALSE(FileRespell::respell(kBook, kCapital));
  EXPECT_EQ(Storage.spelling(kBook), kBook);
  EXPECT_EQ(Storage.content(kBetween), "the user's");
}

// The power goes between the two renames. The card then holds what it holds when neither the second rename nor the way
// back works: the file under the name between, and the note.
TEST_F(FileRespellTest, ARenameCutShortIsUndoneAtTheNextStart) {
  Storage.failRenameFrom.insert(HalStorage::key(kBetween));
  EXPECT_FALSE(FileRespell::respell(kBook, kCapital));
  Storage.failRenameFrom.clear();

  FileReplace::recoverCutRename();
  EXPECT_EQ(Storage.spelling(kBook), kBook);
  EXPECT_EQ(Storage.content(kBook), "the only copy");
  EXPECT_FALSE(Storage.exists(kBetween));
  EXPECT_FALSE(Storage.exists(FileReplace::kNotePath));
}

TEST_F(FileRespellTest, AFileWithANameOfItsOwnNeedsNoNote) {
  EXPECT_TRUE(FileRespell::respell(kBook, kCapital));
  EXPECT_FALSE(Storage.exists(FileReplace::kNotePath));

  Storage.failRenameTo.insert(kBook);
  EXPECT_FALSE(FileRespell::respell(kCapital, kBook));  // and gets its old name back
  EXPECT_EQ(Storage.spelling(kBook), kCapital);
  EXPECT_FALSE(Storage.exists(FileReplace::kNotePath));
}

// The power goes after each change to the card in turn: the file has one of the two names after the next start.
TEST_F(FileRespellTest, WhereverThePowerGoesTheFileHasOneOfItsNames) {
  bool cut = true;
  int between = 0;
  for (int changes = 0; cut; ++changes) {
    ASSERT_LT(changes, 20);
    SCOPED_TRACE(changes);
    Storage.reset();
    Storage.put(kBook, "the only copy");
    HalFile::changesLeft = changes;
    FileRespell::respell(kBook, kCapital);
    cut = HalFile::changesLeft == 0;
    HalFile::changesLeft = -1;
    if (Storage.exists(kBetween)) ++between;

    FileReplace::recoverCutRename();
    EXPECT_EQ(Storage.content(kBook), "the only copy");
    EXPECT_FALSE(Storage.exists(kBetween));
    EXPECT_FALSE(Storage.exists(FileReplace::kNotePath));
  }
  EXPECT_EQ(between, 1);
}

// The power goes after the second rename, before the note is removed.
TEST_F(FileRespellTest, ARenameThatWasDoneStays) {
  Storage.failRemove.insert(HalStorage::key(FileReplace::kNotePath));
  EXPECT_TRUE(FileRespell::respell(kBook, kCapital));
  Storage.failRemove.clear();
  ASSERT_TRUE(Storage.exists(FileReplace::kNotePath));

  FileReplace::recoverCutRename();
  EXPECT_EQ(Storage.spelling(kBook), kCapital);
  EXPECT_FALSE(Storage.exists(FileReplace::kNotePath));
}

// The power goes while the note is written: nothing has been renamed yet.
TEST_F(FileRespellTest, ANoteCutShortMovesNothing) {
  Storage.put(FileReplace::kNotePath, "/Books/Dune.epub.renaming\n/Books/old.epub\n");  // the third line is not there
  Storage.put(kBetween, "the user's");
  FileReplace::recoverCutRename();
  EXPECT_EQ(Storage.content(kBetween), "the user's");
  EXPECT_FALSE(Storage.exists("/Books/old.epub"));
  EXPECT_FALSE(Storage.exists(FileReplace::kNotePath));
}

// The note only guards against a cut: a full card is no reason to refuse the rename.
TEST_F(FileRespellTest, WithoutRoomForTheNoteTheRenameIsDoneAllTheSame) {
  Storage.writeBudget = 3;
  EXPECT_TRUE(FileRespell::respell(kBook, kCapital));
  EXPECT_EQ(Storage.spelling(kBook), kCapital);
  EXPECT_FALSE(Storage.exists(FileReplace::kNotePath));
}

// Someone put another file under the old name before the next start.
TEST_F(FileRespellTest, AnOldNameThatIsTakenIsLeftAlone) {
  Storage.failRenameFrom.insert(HalStorage::key(kBetween));
  EXPECT_FALSE(FileRespell::respell(kBook, kCapital));
  Storage.failRenameFrom.clear();
  Storage.put(kBook, "another copy");

  FileReplace::recoverCutRename();
  EXPECT_EQ(Storage.content(kBook), "another copy");
  EXPECT_EQ(Storage.content(kBetween), "the only copy");
}

TEST_F(FileRespellTest, WithoutANoteNothingHappens) {
  FileReplace::recoverCutRename();
  EXPECT_EQ(Storage.spelling(kBook), kBook);
}

}  // namespace
