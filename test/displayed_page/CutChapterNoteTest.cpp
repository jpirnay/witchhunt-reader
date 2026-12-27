// The note over the first pages of a chapter that is cut short (src/activities/reader/CutChapterNote.h).

#include <gtest/gtest.h>

#include "activities/reader/CutChapterNote.h"

TEST(CutChapterNote, StandsOverTheFirstTwoPagesDrawnOfItsChapter) {
  CutChapterNote note;
  EXPECT_FALSE(note.take(4, 0));
  EXPECT_TRUE(note.arm(4));
  EXPECT_TRUE(note.take(4, 0));
  EXPECT_FALSE(note.arm(4)) << "asked at every draw, said once";
  EXPECT_TRUE(note.take(4, 0));
  EXPECT_FALSE(note.take(4, 0));
  EXPECT_FALSE(note.arm(4));
  EXPECT_FALSE(note.take(4, 0));
}

TEST(CutChapterNote, NeverStandsInAnotherChapter) {
  CutChapterNote note;
  EXPECT_TRUE(note.arm(4));
  EXPECT_TRUE(note.take(4, 0));
  EXPECT_FALSE(note.take(5, 0)) << "the chapter after it is whole";
  EXPECT_TRUE(note.take(4, 0)) << "back in the cut one";
  EXPECT_FALSE(note.take(4, 0));
}

TEST(CutChapterNote, EachCutChapterHasItsOwn) {
  CutChapterNote note;
  EXPECT_TRUE(note.arm(4));
  EXPECT_TRUE(note.take(4, 0));
  EXPECT_TRUE(note.arm(5));
  EXPECT_TRUE(note.take(5, 0));
  EXPECT_TRUE(note.take(5, 0));
  EXPECT_FALSE(note.take(5, 0));
}

// Where the text stops: the note comes up on the first press there, and the next press goes on.
TEST(CutChapterNote, StandsAtTheCutBeforeATurnGoesOn) {
  CutChapterNote note;
  EXPECT_TRUE(note.arm(4));
  EXPECT_TRUE(note.take(4, 0));
  EXPECT_TRUE(note.take(4, 1));
  EXPECT_FALSE(note.take(4, 9)) << "the last page, first seen without it";
  EXPECT_TRUE(note.holdTurn(4, 9));
  EXPECT_TRUE(note.holdTurn(4, 9)) << "pressed again before it was drawn";
  EXPECT_TRUE(note.take(4, 9));
  EXPECT_FALSE(note.holdTurn(4, 9)) << "it is on the page: the turn goes on";
  EXPECT_FALSE(note.take(4, 9)) << "drawn again, for a clock tick or a menu closed";
  EXPECT_TRUE(note.holdTurn(4, 9));
}

TEST(CutChapterNote, ALastPageThatAlreadyBearsItHoldsNoTurn) {
  CutChapterNote note;
  EXPECT_TRUE(note.arm(4));
  EXPECT_TRUE(note.take(4, 9)) << "the first page drawn is the last one";
  EXPECT_FALSE(note.holdTurn(4, 9));
}

// The layout is changed and the chapter built anew: its pages are drawn without the note, and it is cut at the same
// page.
TEST(CutChapterNote, APageDrawnByABuildDoesNotBearIt) {
  CutChapterNote note;
  EXPECT_TRUE(note.arm(4));
  EXPECT_TRUE(note.take(4, 9));
  note.drawnWithout();
  EXPECT_TRUE(note.holdTurn(4, 9)) << "the page on screen says nothing: the turn waits for it";
  EXPECT_TRUE(note.take(4, 9));
  EXPECT_FALSE(note.holdTurn(4, 9));
}

// The page after it can come up without a drawing of its own (a pre-rendered one), so nobody told the note.
TEST(CutChapterNote, TheNoteOfAnotherPageDoesNotCount) {
  CutChapterNote note;
  EXPECT_TRUE(note.arm(4));
  EXPECT_TRUE(note.take(4, 8));
  EXPECT_TRUE(note.holdTurn(4, 9));
  EXPECT_TRUE(note.take(4, 9));
  EXPECT_TRUE(note.holdTurn(5, 9)) << "nor that of another chapter";
  EXPECT_TRUE(note.take(5, 9));
}
