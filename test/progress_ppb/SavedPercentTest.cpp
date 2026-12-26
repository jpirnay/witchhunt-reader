// The percent saved with a page of a chapter that has no page count yet (SavedPercent.h).
#include <gtest/gtest.h>

#include "activities/reader/SavedPercent.h"

namespace {

TEST(SavedPercent, KeepsTheLastOneKnownInTheChapter) {
  SavedPercent saved;
  saved.note(3, 47);
  EXPECT_EQ(47, saved.withoutCount(3, 40));
  // A chapter that starts later than the last page known, which cannot be right: where it starts.
  EXPECT_EQ(50, saved.withoutCount(3, 50));
}

TEST(SavedPercent, IsWhereAnotherChapterBegins) {
  SavedPercent saved;
  EXPECT_EQ(12, saved.withoutCount(1, 12)) << "none known yet";
  saved.note(3, 47);
  EXPECT_EQ(55, saved.withoutCount(4, 55));
  EXPECT_EQ(20, saved.withoutCount(2, 20));
}

TEST(SavedPercent, IsNotTheMarkOfAFinishedBook) {
  SavedPercent saved;
  saved.note(9, 100);
  EXPECT_EQ(90, saved.withoutCount(9, 90));
}

}  // namespace
