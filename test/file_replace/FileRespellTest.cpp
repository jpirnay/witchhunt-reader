// FileRespell: a file or folder gets the same name in another letter case, which FAT takes for a name that is taken.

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

}  // namespace
