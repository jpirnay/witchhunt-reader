// A book from a catalog that wants a name which is taken: whose place it may take.
#include <gtest/gtest.h>

#include <string>

#include "Epub.h"
#include "FreePath.h"
#include "HalStorage.h"
#include "util/OpdsOlderCopy.h"

namespace {

class OpdsOlderCopy : public testing::Test {
 protected:
  void SetUp() override { clear(); }
  void TearDown() override { clear(); }
  static void clear() {
    Storage.reset();
    Epub::books().clear();
    Epub::packagesRead() = 0;
  }

  // Saved the way a download is: under the first free name for `wanted`, which it answers.
  static std::string save(const std::string& wanted, const std::string& identifier, const std::string& title,
                          const std::string& author, const bool loan = false) {
    const std::string path = FreePath::of(wanted);
    Storage.put(path, "book");
    Epub::books()[path] = {{title, author, identifier, ""}, loan};
    return path;
  }
};

const std::string kWanted = "/Poems.epub";

}  // namespace

TEST_F(OpdsOlderCopy, ABookWhoseNameWasFreeHasNone) {
  EXPECT_EQ(opdsOlderCopy(save(kWanted, "uuid:1", "Poems", "Ada"), kWanted, false), "");
}

TEST_F(OpdsOlderCopy, ANewerCopyTakesThePlaceOfTheOldOne) {
  save(kWanted, "uuid:1", "Poems", "Ada");
  EXPECT_EQ(opdsOlderCopy(save(kWanted, "uuid:1", "Poems", "Ada"), kWanted, false), "/Poems.epub");
}

TEST_F(OpdsOlderCopy, AnotherBookKeepsItsPlace) {
  save(kWanted, "uuid:1", "Poems", "Ada");
  EXPECT_EQ(opdsOlderCopy(save(kWanted, "uuid:2", "Poems", "Bea"), kWanted, false), "");
}

// The second volume of two that want one name lies under a number: it is found there, not only at the plain name.
TEST_F(OpdsOlderCopy, ACopyUnderANumberIsFoundToo) {
  save(kWanted, "uuid:1", "Poems, volume 1", "Ada");
  save(kWanted, "uuid:2", "Poems, volume 2", "Ada");
  save(kWanted, "uuid:3", "Poems, volume 3", "Ada");
  const std::string path = save(kWanted, "uuid:2", "Poems, volume 2", "Ada");
  ASSERT_EQ(path, "/Poems (3).epub");
  EXPECT_EQ(opdsOlderCopy(path, kWanted, false), "/Poems (1).epub");
}

// The new book is read once, not once for every name.
TEST_F(OpdsOlderCopy, EveryBookIsReadOnce) {
  for (int i = 0; i < 5; ++i) save(kWanted, "uuid:" + std::to_string(i), "Poems", "Ada");
  EXPECT_EQ(opdsOlderCopy(save(kWanted, "uuid:9", "Poems", "Ada"), kWanted, false), "");
  EXPECT_EQ(Epub::packagesRead(), 6);
}

// A loan ends, so an owned book never gives way to it, whichever name the earlier loan has.
TEST_F(OpdsOlderCopy, ALoanTakesThePlaceOfALoanOnly) {
  save(kWanted, "uuid:1", "Poems", "Ada");
  EXPECT_EQ(opdsOlderCopy(save(kWanted, "uuid:1", "Poems", "Ada", true), kWanted, true), "");
  EXPECT_EQ(opdsOlderCopy(save(kWanted, "uuid:1", "Poems", "Ada", true), kWanted, true), "/Poems (1).epub");
}

TEST_F(OpdsOlderCopy, ABookThatWasBorrowedCanBeOwnedLater) {
  save(kWanted, "uuid:1", "Poems", "Ada", true);
  EXPECT_EQ(opdsOlderCopy(save(kWanted, "uuid:1", "Poems", "Ada"), kWanted, false), "/Poems.epub");
}

TEST_F(OpdsOlderCopy, WhatCannotBeToldIsNotTheSameBook) {
  save(kWanted, "", "Poems", "Ada");
  EXPECT_EQ(opdsOlderCopy(save(kWanted, "", "Poems", "Ada"), kWanted, false), "");  // no identifier
  Epub::books().erase(kWanted);                                                     // no archive that can be read
  const std::string path = save(kWanted, "uuid:1", "Poems", "Ada");
  EXPECT_EQ(opdsOlderCopy(path, kWanted, false), "");
  Epub::books().erase(path);
  EXPECT_EQ(opdsOlderCopy(path, kWanted, false), "");
}

// Tools have given one identifier to every book they made, and an edition's volumes share theirs.
TEST_F(OpdsOlderCopy, IdentifierTitleAndAuthorMustAllAgree) {
  save(kWanted, "uuid:1", "Poems", "Ada");
  EXPECT_EQ(opdsOlderCopy(save(kWanted, "uuid:1", "Poems, volume 2", "Ada"), kWanted, false), "");
  EXPECT_EQ(opdsOlderCopy(save(kWanted, "uuid:1", "Poems", "Bea"), kWanted, false), "");
}
