// The book's end in the percent a page reports (src/activities/reader/BookEnd.h).
//
// The EPUB reader records the percent of a page's top in progress.bin, which Home and the Library show. A book left on
// its last page read short of 100 % there (95 % on the last of 10 pages of a last chapter that is half the book), while
// rounding read a long book's last pages as 100 % before its end. The plugin events had the rule already: 100 on the
// last page and on no other.
#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

#include "Epub/ProgressPpb.h"
#include "activities/reader/BookEnd.h"

namespace {

// A book of three spine items, the last half of it, in 10 pages.
constexpr uint32_t kBookBytes = 100000;
constexpr uint32_t kBeforeLast = 50000;
constexpr uint32_t kLastBytes = 50000;
constexpr int kSpines = 3;
constexpr int kLastPages = 10;

// Where the top of `page` of the last spine falls in the book, as Epub::calculateProgress gives it.
ProgressPpb lastSpineTop(const int page, const int pageCount) {
  return ProgressPpb::across(kBeforeLast, kLastBytes, kBookBytes, ProgressPpb::of(page, pageCount));
}

TEST(BookEnd, LastPageOfTheLastSpineReportsHundred) {
  const int top = lastSpineTop(kLastPages - 1, kLastPages).percentHalfUp();
  ASSERT_EQ(top, 95);
  EXPECT_EQ(BookEnd::pagePercent(top, kSpines - 1, kSpines, kLastPages - 1, kLastPages), 100);
}

TEST(BookEnd, OnePageLastSpineReportsHundredOnArrival) {
  // The page's top is the spine's start, half way into the book.
  const int top = lastSpineTop(0, 1).percentHalfUp();
  ASSERT_EQ(top, 50);
  EXPECT_EQ(BookEnd::pagePercent(top, kSpines - 1, kSpines, 0, 1), 100);
}

TEST(BookEnd, PagePastTheCountStillCounts) {
  EXPECT_EQ(BookEnd::pagePercent(95, kSpines - 1, kSpines, kLastPages, kLastPages), 100);
}

TEST(BookEnd, OtherPagesReportTheirOwnPercent) {
  EXPECT_EQ(BookEnd::pagePercent(90, kSpines - 1, kSpines, kLastPages - 2, kLastPages), 90);
  EXPECT_EQ(BookEnd::pagePercent(0, 0, kSpines, 0, 12), 0);
  // The last page of an earlier spine is no end.
  EXPECT_EQ(BookEnd::pagePercent(50, kSpines - 2, kSpines, 11, 12), 50);
}

TEST(BookEnd, UnknownPageCountOrSpineIsNoEnd) {
  // 0 pages: a page turned while its chapter was still being laid out.
  EXPECT_EQ(BookEnd::pagePercent(95, kSpines - 1, kSpines, 0, 0), 95);
  // No spine: a book whose metadata did not load (Epub::getSpineItemsCount() is 0).
  EXPECT_EQ(BookEnd::pagePercent(95, 0, 0, 0, 1), 95);
}

// A chapter of 3 MB in one file ended at its 10,000th page, and the book read "finished" with a third of it unread.
TEST(BookEnd, ALastPageWithMoreTextBehindItIsNoEnd) {
  const int top = lastSpineTop(kLastPages - 1, kLastPages).percentHalfUp();
  EXPECT_EQ(BookEnd::pagePercent(top, kSpines - 1, kSpines, kLastPages - 1, kLastPages, /*textGoesOn=*/true), 95);
  EXPECT_EQ(BookEnd::pagePercent(100, kSpines - 1, kSpines, 9999, 10000, /*textGoesOn=*/true), 99);
}

TEST(BookEnd, ATurnFromTheLastPageOfAChapter) {
  using BookEnd::PastLastPage;
  EXPECT_EQ(BookEnd::pastLastPage(0, kSpines, false), PastLastPage::NextChapter);
  EXPECT_EQ(BookEnd::pastLastPage(0, kSpines, true), PastLastPage::NextChapter) << "the rest of the book is there";
  EXPECT_EQ(BookEnd::pastLastPage(kSpines - 1, kSpines, false), PastLastPage::BookFinished);
  EXPECT_EQ(BookEnd::pastLastPage(kSpines - 1, kSpines, true), PastLastPage::Stay);
  EXPECT_EQ(BookEnd::pastLastPage(kSpines, kSpines, false), PastLastPage::Stay) << "past the end already";
}

// The last chapter could not be laid out, the screen said "low memory", and Next marked the book as read.
TEST(BookEnd, ATurnFromAChapterWithoutPages) {
  using BookEnd::PastLastPage;
  const auto turn = [](const int spineIndex, const bool notLaidOut) {
    return BookEnd::pastLastPage(spineIndex, kSpines, BookEnd::textStillAhead(0, false, notLaidOut));
  };
  EXPECT_EQ(turn(kSpines - 1, /*notLaidOut=*/true), PastLastPage::Stay);
  EXPECT_EQ(turn(kSpines - 1, /*notLaidOut=*/false), PastLastPage::BookFinished) << "an empty chapter";
  EXPECT_EQ(turn(0, /*notLaidOut=*/true), PastLastPage::NextChapter) << "the way out of it";
  EXPECT_EQ(turn(0, /*notLaidOut=*/false), PastLastPage::NextChapter);
}

TEST(BookEnd, TextIsAheadOfPagesAsTheirLayoutSays) {
  EXPECT_FALSE(BookEnd::textStillAhead(3, false, false));
  EXPECT_TRUE(BookEnd::textStillAhead(3, true, false));
}

TEST(BookEnd, NoOtherPageReportsHundred) {
  // A page short of the end whose percent rounds up to the whole.
  EXPECT_EQ(BookEnd::pagePercent(100, kSpines - 1, kSpines, kLastPages - 2, kLastPages), 99);
  EXPECT_EQ(BookEnd::pagePercent(100, kSpines - 2, kSpines, 11, 12), 99);
}

// The book above, with the two calls atPageEnd() makes of an Epub.
struct ThreeSpines {
  uint32_t bookBytes = kBookBytes;
  int getSpineItemsCount() const { return kSpines; }
  ProgressPpb calculateProgress(const int spineIndex, const ProgressPpb inSpine) const {
    const uint32_t before[kSpines] = {0, 20000, kBeforeLast};
    const uint32_t bytes[kSpines] = {20000, 30000, bookBytes - kBeforeLast};
    return ProgressPpb::across(before[spineIndex], bytes[spineIndex], bookBytes, inSpine);
  }
};

// What the status bar shows and the sleep screen repeats: a page counts as read to its end. The sleep screen once
// counted from the page's top and said 11 % where the bar had said 15.
TEST(BookEnd, APageCountsToItsEnd) {
  const ThreeSpines book;
  EXPECT_EQ(BookEnd::atPageEnd(book, 0, 0, 4), ProgressPpb::of(5, 100));
  EXPECT_EQ(BookEnd::atPageEnd(book, 1, 2, 3), ProgressPpb::of(50, 100));
  EXPECT_EQ(BookEnd::atPageEnd(book, 2, 8, 10), ProgressPpb::of(95, 100));
  EXPECT_EQ(BookEnd::atPageEnd(book, 2, 9, 10), ProgressPpb::of(100, 100));
}

TEST(BookEnd, NoPageBeforeTheLastEndsAtHundred) {
  // 400 pages for half the book: the last but one ends at 99.875 %, which every rounding makes 100.
  const ThreeSpines book;
  ASSERT_EQ(book.calculateProgress(2, ProgressPpb::of(399, 400)).percentHalfEven(), 100);
  EXPECT_EQ(BookEnd::atPageEnd(book, 2, 398, 400).percentHalfEven(), 99);
  EXPECT_EQ(BookEnd::atPageEnd(book, 2, 398, 400).percentHalfUp(), 99);
  EXPECT_EQ(BookEnd::atPageEnd(book, 2, 399, 400).percentHalfEven(), 100);
}

// The last page a cut chapter has, in the status bar and on the sleep screen.
TEST(BookEnd, ALastPageWithMoreTextBehindItEndsShortOfHundred) {
  const ThreeSpines book;
  EXPECT_EQ(BookEnd::atPageEnd(book, 2, 9, 10, /*textGoesOn=*/true), ProgressPpb::of(99, 100));
  EXPECT_EQ(BookEnd::atPageEnd(book, 2, 8, 10, /*textGoesOn=*/true), ProgressPpb::of(95, 100));
  EXPECT_EQ(BookEnd::atPageEnd(book, 1, 2, 3, /*textGoesOn=*/true), ProgressPpb::of(50, 100));
}

TEST(BookEnd, NoPageCountYetIsNoEnd) {
  // Too early in a chapter's layout to say how many pages it gets: where the chapter begins.
  EXPECT_EQ(BookEnd::atPageEnd(ThreeSpines{}, 2, 3, 0), ProgressPpb::of(50, 100));
}

// A long book walked page by page as the reader records it (the page's top, rounded half up) and as the plugin events
// report the page's end (its bottom, floored): never falling, and 100 on the last page only. 120 spine items of uneven
// size and length, about 3000 pages; its last pages' tops round to 100 without the rule.
TEST(BookEnd, LongBookReachesHundredOnItsLastPageOnly) {
  constexpr int kChapters = 120;
  std::vector<uint32_t> before(kChapters);
  std::vector<uint32_t> bytes(kChapters);
  std::vector<int> pages(kChapters);
  uint32_t book = 0;
  for (int c = 0; c < kChapters; c++) {
    pages[c] = 10 + (c * 7) % 31;
    bytes[c] = static_cast<uint32_t>(pages[c]) * (1800 + static_cast<uint32_t>((c * 13) % 400));
    before[c] = book;
    book += bytes[c];
  }

  int recordedHundreds = 0;
  int shownHundreds = 0;
  int previousRecorded = 0;
  int previousShown = 0;
  int unruledHundreds = 0;
  for (int c = 0; c < kChapters; c++) {
    for (int p = 0; p < pages[c]; p++) {
      const ProgressPpb top = ProgressPpb::across(before[c], bytes[c], book, ProgressPpb::of(p, pages[c]));
      const ProgressPpb bottom = ProgressPpb::across(before[c], bytes[c], book, ProgressPpb::of(p + 1, pages[c]));
      const int recorded = BookEnd::pagePercent(top.percentHalfUp(), c, kChapters, p, pages[c]);
      const int shown = BookEnd::pagePercent(bottom.percentFloor(), c, kChapters, p, pages[c]);
      EXPECT_GE(recorded, previousRecorded) << "chapter " << c << " page " << p;
      EXPECT_GE(shown, previousShown) << "chapter " << c << " page " << p;
      previousRecorded = recorded;
      previousShown = shown;
      if (recorded == 100) recordedHundreds++;
      if (shown == 100) shownHundreds++;
      if (top.percentHalfUp() == 100) unruledHundreds++;
    }
  }
  EXPECT_EQ(previousRecorded, 100);
  EXPECT_EQ(previousShown, 100);
  EXPECT_EQ(recordedHundreds, 1);
  EXPECT_EQ(shownHundreds, 1);
  // The case the cap is for: without it several pages before the end read 100.
  EXPECT_GT(unruledHundreds, 1);
}

// "Go to %" starts where the page falls. In a chapter whose text goes on after its last page that is never the end;
// anywhere else it is as it is.
TEST(BookEnd, ShownProgressStopsShortOfTheEndWhereTheTextGoesOn) {
  const ProgressPpb end = ProgressPpb::of(1, 1);
  EXPECT_EQ(BookEnd::shownProgress(end, true).percentHalfEven(), 99);
  EXPECT_EQ(BookEnd::shownProgress(end, true).percentHalfUp(), 99);
  EXPECT_EQ(BookEnd::shownProgress(end, false).percentHalfEven(), 100);
  // The page before the last of 10,000, from its top, as "Go to %" starts.
  EXPECT_EQ(BookEnd::shownProgress(ProgressPpb::of(9999, 10000), true).percentHalfUp(), 99);
  EXPECT_EQ(BookEnd::shownProgress(ProgressPpb::of(1, 2), true), ProgressPpb::of(1, 2));
}

// A book of pages alone (TXT, Markdown, XTC; ReaderUtils::pageProgressPercentByte): the page's bottom rounded half up,
// 100 on the last page only. Rounded alone, the page before the last of 300 read 100 too: Finished on Home there.
TEST(BookEnd, PagesPercentReachesHundredOnTheLastPageOnly) {
  constexpr int kPages = 300;
  int hundreds = 0;
  int unruledHundreds = 0;
  int previous = 0;
  for (int p = 0; p < kPages; p++) {
    const int percent = BookEnd::pagesPercent(p, kPages);
    EXPECT_GE(percent, previous) << "page " << p;
    previous = percent;
    if (percent == 100) hundreds++;
    if (((p + 1) * 200 + kPages) / (2 * kPages) >= 100) unruledHundreds++;
  }
  EXPECT_EQ(BookEnd::pagesPercent(kPages - 1, kPages), 100);
  EXPECT_EQ(BookEnd::pagesPercent(kPages - 2, kPages), 99);
  EXPECT_EQ(hundreds, 1);
  EXPECT_EQ(unruledHundreds, 2);
}

TEST(BookEnd, PagesPercentKeepsItsRounding) {
  EXPECT_EQ(BookEnd::pagesPercent(0, 10), 10);
  EXPECT_EQ(BookEnd::pagesPercent(4, 10), 50);
  // Page 1 of 3 ends at 66.7 %: half up.
  EXPECT_EQ(BookEnd::pagesPercent(1, 3), 67);
  EXPECT_EQ(BookEnd::pagesPercent(0, 1), 100);
}

TEST(BookEnd, PagesPercentOfNoPagesOrPastTheEnd) {
  EXPECT_EQ(BookEnd::pagesPercent(0, 0), 0);
  EXPECT_EQ(BookEnd::pagesPercent(-1, 10), 0);
  // The end-of-book screen sits one past the last page.
  EXPECT_EQ(BookEnd::pagesPercent(10, 10), 100);
}

}  // namespace
