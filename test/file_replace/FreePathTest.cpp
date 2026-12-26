// A name for a file that must not take another one's place: a finished book moved to /COMPLETED, a book from a
// catalog. The card's names are case-blind, as FAT's are.
#include <gtest/gtest.h>

#include <string>

#include "FreePath.h"
#include "HalStorage.h"

namespace {

class FreePathTest : public testing::Test {
 protected:
  void SetUp() override { Storage.reset(); }
  void TearDown() override { Storage.reset(); }
};

}  // namespace

TEST_F(FreePathTest, ANameNobodyHasIsTakenAsItIs) { EXPECT_EQ(FreePath::of("/Poems.epub"), "/Poems.epub"); }

TEST_F(FreePathTest, ATakenNameGetsTheFirstFreeNumber) {
  Storage.put("/Poems.epub", "one");
  EXPECT_EQ(FreePath::of("/Poems.epub"), "/Poems (1).epub");
  Storage.put("/Poems (1).epub", "two");
  EXPECT_EQ(FreePath::of("/Poems.epub"), "/Poems (2).epub");
}

TEST_F(FreePathTest, ANameInOtherCaseIsTheSameOneOnTheCard) {
  Storage.put("/poems.EPUB", "one");
  EXPECT_EQ(FreePath::of("/Poems.epub"), "/Poems (1).epub");
}

// A name the card gave an error for may be another book's: exists() answers false for it.
TEST_F(FreePathTest, NoNameWhenTheCardCannotSay) {
  Storage.put("/Poems.epub", "one");
  Storage.failLookup.insert(HalStorage::key("/Poems.epub"));
  EXPECT_EQ(FreePath::of("/Poems.epub"), "");
  Storage.failLookup.clear();
  Storage.put("/Poems (1).epub", "two");
  Storage.failLookup.insert(HalStorage::key("/Poems (1).epub"));
  EXPECT_EQ(FreePath::of("/Poems.epub"), "");
}

// The dot in a folder's name is no extension.
TEST_F(FreePathTest, TheNumberGoesBeforeTheExtensionOfTheFileOnly) {
  Storage.put("/Vol. 2/README", "one");
  EXPECT_EQ(FreePath::of("/Vol. 2/README"), "/Vol. 2/README (1)");
}

TEST_F(FreePathTest, NoNameWhenAllNumbersAreTaken) {
  Storage.put("/Poems.epub", "one");
  for (int i = 1; i < 1000; ++i) Storage.put("/Poems (" + std::to_string(i) + ").epub", "more");
  EXPECT_EQ(FreePath::of("/Poems.epub"), "");
}
