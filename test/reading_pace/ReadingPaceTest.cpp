// The status bar's time left: how long the rest of a chapter or a book takes at the reader's pace (ReadingPace.h).
#include <gtest/gtest.h>

#include "activities/reader/ReadingPace.h"

namespace {

constexpr uint32_t kIdle = 90 * 1000;  // the Idle Time Threshold's default
constexpr uint32_t kPage = 1500;       // bytes of text on a page

// `pages` pages of `bytes` each, `seconds` a page.
void read(ReadingPace& pace, const int pages, const uint32_t seconds, const uint32_t bytes = kPage) {
  for (int i = 0; i < pages; i++) pace.pageRead(seconds * 1000, bytes, kIdle);
}

TEST(ReadingPace, NothingIsSaidBeforeThereIsAPace) {
  ReadingPace pace;
  EXPECT_EQ(0u, pace.secondsFor(100000));
  read(pace, ReadingPace::kPagesNeeded - 1, 30);
  EXPECT_EQ(0u, pace.secondsFor(100000));
  read(pace, 1, 30);
  EXPECT_EQ(300u, pace.secondsFor(10 * kPage));
}

// An hour for 20 % of a 500 KB book: the same hour for every further fifth, from the first page on.
TEST(ReadingPace, TheStatisticsPaceCountsFromTheFirstPage) {
  ReadingPace pace;
  pace.startFrom(3600, 100000);
  EXPECT_NEAR(3600, pace.secondsFor(100000), 2);
  EXPECT_NEAR(4 * 3600, pace.secondsFor(400000), 8);
}

TEST(ReadingPace, NoTimeOrNoTextInTheStatisticsIsNoPace) {
  ReadingPace pace;
  pace.startFrom(0, 100000);
  EXPECT_EQ(0u, pace.secondsFor(100000));
  pace.startFrom(3600, 0);
  EXPECT_EQ(0u, pace.secondsFor(100000));
}

// The statistics count a book that was jumped into as read up to there, which makes the reader look far too fast. The
// pages read now take over, one by one, and after a few the old pace is out of it.
TEST(ReadingPace, ThePagesReadNowTakeOver) {
  ReadingPace pace;
  pace.startFrom(60, 1000000);  // a minute for most of a book
  const uint32_t atFirst = pace.secondsFor(100 * kPage);
  EXPECT_LT(atFirst, 60u);
  uint32_t last = atFirst;
  for (int i = 0; i < ReadingPace::kPagesToTakeOver; i++) {
    read(pace, 1, 40);
    EXPECT_GT(pace.secondsFor(100 * kPage), last) << i;
    last = pace.secondsFor(100 * kPage);
  }
  EXPECT_NEAR(4000, last, 4);
}

// The same reader with a font that puts half as much on a page: each page takes half the time, and the chapter as long
// as before.
TEST(ReadingPace, AnotherFontSizeChangesNothing) {
  ReadingPace pace;
  read(pace, 20, 40, kPage);
  const uint32_t before = pace.secondsFor(50000);
  read(pace, 20, 20, kPage / 2);
  EXPECT_NEAR(before, pace.secondsFor(50000), 2);
}

TEST(ReadingPace, PagesFlippedPastDoNotCount) {
  ReadingPace pace;
  read(pace, 5, 30);
  const uint32_t before = pace.secondsFor(50000);
  for (int i = 0; i < 50; i++) pace.pageRead(ReadingPace::kShortestPageMs - 1, kPage, kIdle);
  EXPECT_EQ(before, pace.secondsFor(50000));
}

// A book left open overnight is one page at the threshold, not eight hours.
TEST(ReadingPace, ABookLeftOpenCountsUpToTheThreshold) {
  ReadingPace left, slow;
  read(left, 9, 30);
  read(slow, 9, 30);
  left.pageRead(8 * 3600 * 1000, kPage, kIdle);
  slow.pageRead(kIdle, kPage, kIdle);
  EXPECT_EQ(slow.secondsFor(50000), left.secondsFor(50000));
}

// A reader slower than the threshold on every page still gets an estimate.
TEST(ReadingPace, ASlowReaderHasAPace) {
  ReadingPace pace;
  read(pace, 5, 200);
  EXPECT_EQ(900u, pace.secondsFor(10 * kPage));
}

// One page looked at for long moves the estimate a little, and old pages fade.
TEST(ReadingPace, ThePaceIsTheMeanOfTheLastPages) {
  ReadingPace pace;
  read(pace, 200, 30);
  read(pace, 1, 90);
  EXPECT_LT(pace.secondsFor(10 * kPage), 330u);
  EXPECT_GT(pace.secondsFor(10 * kPage), 300u);
  read(pace, 150, 60);
  EXPECT_NEAR(600, pace.secondsFor(10 * kPage), 6);
}

// A file of pictures has pages without text to speak of.
TEST(ReadingPace, APageWithoutTextDoesNotCount) {
  ReadingPace pace;
  read(pace, 10, 30, 0);
  EXPECT_EQ(0u, pace.secondsFor(50000));
}

TEST(ReadingPace, WhatIsLeftIsNeverNothing) {
  ReadingPace pace;
  read(pace, 5, 30);
  EXPECT_EQ(1u, pace.secondsFor(1));
}

// The longest book, the slowest reader: no overflow on the way.
TEST(ReadingPace, TheLargestNumbersFit) {
  ReadingPace pace;
  for (int i = 0; i < 500; i++) pace.pageRead(600 * 1000, 1, 600 * 1000);
  EXPECT_EQ(UINT32_MAX, pace.secondsFor(UINT32_MAX));
  ReadingPace fast;
  fast.startFrom(UINT32_MAX, UINT32_MAX);
  EXPECT_GT(fast.secondsFor(UINT32_MAX), UINT32_MAX / 2);
}

}  // namespace
