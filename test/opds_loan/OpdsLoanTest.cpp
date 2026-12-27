// A loan borrowed again while an earlier one of the same book is on the card: which file and which key stay.
#include <gtest/gtest.h>

#include <string>

#include "HalStorage.h"
#include "util/OpdsLoan.h"

namespace {

const std::string kOld = "/Poems.epub";
const std::string kNew = "/Poems (1).epub";

class OpdsLoanTest : public testing::Test {
 protected:
  void SetUp() override {
    Storage.reset();
    Storage.put(kOld, "old book");
    Storage.put(kOld + ".key", "old key");
    Storage.put(kNew, "new book");
  }
  void TearDown() override { Storage.reset(); }

  // What the unlock writes.
  static void unlock() { Storage.put(kNew + ".key", "new key"); }
  static std::string at(const std::string& path) {
    return Storage.content(path) + " | " + Storage.content(path + ".key");
  }
};

const std::string kGone = "<none> | <none>";

}  // namespace

TEST_F(OpdsLoanTest, AnUnlockedLoanTakesThePlaceOfTheEarlierOneWithItsKey) {
  unlock();
  EXPECT_EQ(keepOpdsLoan({kNew, kOld}), kOld);
  EXPECT_EQ(at(kOld), "new book | new key");
  EXPECT_EQ(at(kNew), kGone);
  EXPECT_EQ(Storage.entries.size(), 2u);
}

TEST_F(OpdsLoanTest, AnEarlierLoanThatWasNeverUnlockedHasNoKeyToReplace) {
  Storage.remove((kOld + ".key").c_str());
  unlock();
  EXPECT_EQ(keepOpdsLoan({kNew, kOld}), kOld);
  EXPECT_EQ(at(kOld), "new book | new key");
  EXPECT_EQ(at(kNew), kGone);
}

TEST_F(OpdsLoanTest, ALoanWithoutAnEarlierOneStaysWhereItIs) {
  unlock();
  EXPECT_EQ(keepOpdsLoan({kNew, ""}), kNew);
  EXPECT_EQ(at(kNew), "new book | new key");
  EXPECT_EQ(at(kOld), "old book | old key");
}

// Both loans stay whole when the card does not let go of the old file: the new one opens under its own name.
TEST_F(OpdsLoanTest, BothStayWithTheirKeysWhenTheCardRefuses) {
  unlock();
  Storage.failRenameFrom.insert(HalStorage::key(kOld));
  EXPECT_EQ(keepOpdsLoan({kNew, kOld}), kNew);
  EXPECT_EQ(at(kOld), "old book | old key");
  EXPECT_EQ(at(kNew), "new book | new key");
}

// The earlier loan's key opens nothing of the new file, and left there it would pass for the new one's.
TEST_F(OpdsLoanTest, AKeyThatCannotFollowLeavesNoWrongOneBehind) {
  unlock();
  Storage.failRenameFrom.insert(HalStorage::key(kNew + ".key"));
  EXPECT_EQ(keepOpdsLoan({kNew, kOld}), "");
  EXPECT_EQ(at(kOld), "new book | <none>");
}

// Cancelled at the passphrase, no answer from the service, sleep: the earlier loan may still be good.
TEST_F(OpdsLoanTest, AnEarlierLoanStaysWhenTheNewOneIsNotUnlocked) {
  EXPECT_FALSE(dropOpdsLoan({kNew, kOld}, false));
  EXPECT_EQ(at(kOld), "old book | old key");
  EXPECT_EQ(at(kNew), kGone);
}

TEST_F(OpdsLoanTest, ALoanNobodyCanOpenGoesAndTheEarlierOneStays) {
  EXPECT_FALSE(dropOpdsLoan({kNew, kOld}, true));
  EXPECT_EQ(at(kOld), "old book | old key");
  EXPECT_EQ(at(kNew), kGone);
}

// The first loan of a book stays, locked, so that the reader sees what was borrowed.
TEST_F(OpdsLoanTest, AFirstLoanStaysLockedUnlessNobodyCanOpenIt) {
  EXPECT_TRUE(dropOpdsLoan({kNew, ""}, false));
  EXPECT_EQ(Storage.content(kNew), "new book");
  EXPECT_FALSE(dropOpdsLoan({kNew, ""}, true));
  EXPECT_EQ(at(kNew), kGone);
}

// Half of a key, from a card that filled up while it was written.
TEST_F(OpdsLoanTest, WhatThereIsOfItsKeyGoesWithALoan) {
  unlock();
  EXPECT_FALSE(dropOpdsLoan({kNew, kOld}, false));
  EXPECT_EQ(at(kNew), kGone);
}
