// What the KOReader Sync key says where it starts no sync (SyncKey.h): the assigned key and the default of a long
// Confirm ask the same question.
#include <gtest/gtest.h>

#include "activities/reader/SyncKey.h"

namespace {

TEST(SyncKey, StartsASyncInABookWithPlacesOnceThereIsAnAccount) {
  EXPECT_FALSE(SyncKey::refusal(/*bookHasPositions=*/true, /*hasAccount=*/true).has_value());
}

TEST(SyncKey, SaysThatATextFileCannotBeSynced) {
  EXPECT_EQ(StrId::STR_SYNC_NOT_FOR_TXT, SyncKey::refusal(/*bookHasPositions=*/false, /*hasAccount=*/true));
}

// Setting one up would not help this book.
TEST(SyncKey, DoesNotAskForAnAccountInATextFile) {
  EXPECT_EQ(StrId::STR_SYNC_NOT_FOR_TXT, SyncKey::refusal(/*bookHasPositions=*/false, /*hasAccount=*/false));
}

TEST(SyncKey, SaysWhereAnAccountIsSetUp) {
  EXPECT_EQ(StrId::STR_KOREADER_SETUP_HINT, SyncKey::refusal(/*bookHasPositions=*/true, /*hasAccount=*/false));
}

}  // namespace
