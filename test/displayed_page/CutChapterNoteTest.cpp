// The note over the first pages of a chapter that is cut short (src/activities/reader/CutChapterNote.h).

#include <gtest/gtest.h>

#include "activities/reader/CutChapterNote.h"

TEST(CutChapterNote, StandsOverTheFirstTwoPagesDrawnOfItsChapter) {
  CutChapterNote note;
  EXPECT_FALSE(note.take(4));
  EXPECT_TRUE(note.arm(4));
  EXPECT_TRUE(note.take(4));
  EXPECT_FALSE(note.arm(4)) << "asked at every draw, said once";
  EXPECT_TRUE(note.take(4));
  EXPECT_FALSE(note.take(4));
  EXPECT_FALSE(note.arm(4));
  EXPECT_FALSE(note.take(4));
}

TEST(CutChapterNote, NeverStandsInAnotherChapter) {
  CutChapterNote note;
  EXPECT_TRUE(note.arm(4));
  EXPECT_TRUE(note.take(4));
  EXPECT_FALSE(note.take(5)) << "the chapter after it is whole";
  EXPECT_TRUE(note.take(4)) << "back in the cut one";
  EXPECT_FALSE(note.take(4));
}

TEST(CutChapterNote, EachCutChapterHasItsOwn) {
  CutChapterNote note;
  EXPECT_TRUE(note.arm(4));
  EXPECT_TRUE(note.take(4));
  EXPECT_TRUE(note.arm(5));
  EXPECT_TRUE(note.take(5));
  EXPECT_TRUE(note.take(5));
  EXPECT_FALSE(note.take(5));
}
