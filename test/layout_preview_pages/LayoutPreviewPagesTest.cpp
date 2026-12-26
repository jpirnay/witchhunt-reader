// Where the reader goes from a page laid out alone once the chapter is laid out anew behind it. A chapter here is the
// offsets its pages start at in the visible text, looked up as Section::getPageForVisibleTextOffset does: the last page
// that starts at or before the offset. A picture's page has no text, so the page after it starts at the same offset.
// The turns themselves, on chapters laid out: test/epub_pipeline/PreviewTurnTest.cpp.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <vector>

#include "activities/reader/LayoutPreviewPages.h"

namespace {

using LayoutPreviewPages::Found;

struct Chapter {
  std::vector<uint32_t> starts;

  int pageAt(const uint32_t offset) const {
    return static_cast<int>(std::upper_bound(starts.begin(), starts.end(), offset) - starts.begin()) - 1;
  }
  // As EpubReaderActivity::previewedPageInSection asks, for a page laid out alone with the text [from, to).
  int standsFor(const uint32_t from, const uint32_t to) const {
    const bool picture = to <= from;
    const uint32_t lastEnd = picture ? from : to;
    return LayoutPreviewPages::standsFor(lastEnd > 0 ? pageAt(lastEnd - 1) : -1, pageAt(to), picture);
  }
};

std::vector<int> numbers(const LayoutPreviewPages::Pages& pages) { return {pages.page, pages.page + pages.count}; }

using Numbers = std::vector<int>;

}  // namespace

TEST(LayoutPreviewPages, StandsForThePageBeforeTheNextWord) {
  const Chapter chapter{{0, 150, 300, 450}};
  EXPECT_EQ(chapter.standsFor(100, 200), 0);  // it ends within page 1
  EXPECT_EQ(chapter.standsFor(100, 300), 1);  // where page 2 starts
  EXPECT_EQ(chapter.standsFor(250, 301), 1);
  EXPECT_EQ(chapter.standsFor(400, 460), 2);
  const Chapter two{{0, 400}};
  EXPECT_EQ(two.standsFor(0, 200), 0);  // the first page holds the next word too
  EXPECT_EQ(two.standsFor(100, 390), 0);
}

// The page before the one with the next word, whatever the two layouts are.
TEST(LayoutPreviewPages, StandsForThePageBeforeTheNextWordInAnyLayout) {
  for (uint32_t pageLength = 1; pageLength <= 12; ++pageLength) {
    Chapter chapter;
    for (uint32_t start = 0; start < 60; start += pageLength) chapter.starts.push_back(start);
    for (uint32_t from = 0; from < 59; ++from) {
      for (uint32_t to = from + 1; to < 60; ++to) {
        EXPECT_EQ(chapter.standsFor(from, to), std::max(0, chapter.pageAt(to) - 1))
            << pageLength << ": " << from << ".." << to;
      }
    }
  }
}

// Page 1 is a picture's between the text of pages 0 and 2, which start at the same offset after it.
TEST(LayoutPreviewPages, StandsForAPageBesideAPictures) {
  const Chapter chapter{{0, 150, 150, 300}};
  EXPECT_EQ(chapter.standsFor(50, 150), 0);
  EXPECT_EQ(chapter.standsFor(50, 151), 1);
  EXPECT_EQ(chapter.standsFor(150, 150), 1);  // the picture's own
  const Chapter pictures{{0, 150, 150, 150, 300}};
  EXPECT_EQ(pictures.standsFor(150, 150), 1);
  const Chapter cover{{0, 0, 200}};  // nothing before it
  EXPECT_EQ(cover.standsFor(0, 0), 0);
}

// The page found for a turn on must be another one: past the text of the one shown, or past its picture.
TEST(LayoutPreviewPages, ATurnMovesOnPastTheTextOrThePicture) {
  EXPECT_TRUE(LayoutPreviewPages::movesOn(100, 200, /*pastPicture=*/false));
  EXPECT_TRUE(LayoutPreviewPages::movesOn(100, 200, true));    // text, and a picture at its end
  EXPECT_TRUE(LayoutPreviewPages::movesOn(150, 150, true));    // a picture's page, then the text after it
  EXPECT_TRUE(LayoutPreviewPages::movesOn(0, 0, true));        // at the chapter's start
  EXPECT_FALSE(LayoutPreviewPages::movesOn(150, 150, false));  // the paragraph the picture is in, from its start again
  EXPECT_FALSE(LayoutPreviewPages::movesOn(0, 0, false));
}

TEST(LayoutPreviewPages, LooksForwardFromTheLastTextOnThePage) {
  using LayoutPreviewPages::pagesForward;
  EXPECT_EQ(numbers(pagesForward(3, 3, true)), Numbers());  // all of it on one page
  EXPECT_EQ(numbers(pagesForward(3, 3, false)), Numbers());
  EXPECT_EQ(numbers(pagesForward(1, 2, true)), Numbers({1}));  // not on the page of the next word
  EXPECT_EQ(numbers(pagesForward(1, 3, true)), Numbers({1, 2}));
  EXPECT_EQ(numbers(pagesForward(1, 9, true)), Numbers({1, 2, 3}));
  EXPECT_EQ(numbers(pagesForward(1, 2, false)), Numbers({1, 2}));
  EXPECT_EQ(numbers(pagesForward(1, 3, false)), Numbers({1, 2, 3}));
  EXPECT_EQ(numbers(pagesForward(1, 9, false)), Numbers({1, 2, 3}));
}

TEST(LayoutPreviewPages, GoesOnToWhatFollowsTheElement) {
  using LayoutPreviewPages::pageForward;
  EXPECT_EQ(pageForward(1, 4, Found{2, false, false}), 2);  // on the same page
  EXPECT_EQ(pageForward(1, 4, Found{2, true, false}), 2);
  EXPECT_EQ(pageForward(1, 4, Found{2, false, true}), 3);  // on the one after
  EXPECT_EQ(pageForward(1, 2, Found{2, true, true}), 2);   // which is not past the next word's
  EXPECT_EQ(pageForward(1, 4, std::nullopt), 1);
}

TEST(LayoutPreviewPages, LooksBackFromThePageAfterTheTextBefore) {
  using LayoutPreviewPages::pagesBack;
  for (const bool hasText : {false, true}) {
    EXPECT_EQ(numbers(pagesBack(2, 2, hasText)), Numbers());
    EXPECT_EQ(numbers(pagesBack(1, 2, hasText)), Numbers({2, 1}));
    EXPECT_EQ(numbers(pagesBack(1, 3, hasText)), Numbers({2, 3, 1}));
    EXPECT_EQ(numbers(pagesBack(1, 5, hasText)), Numbers({2, 3, 4, 5, 1}));
    EXPECT_EQ(numbers(pagesBack(-1, 0, hasText)), Numbers({0}));  // no text before it
    EXPECT_EQ(numbers(pagesBack(-1, 1, hasText)), Numbers({0, 1}));
  }
  // Page 5 is left out: an element on page 1 could be another one like it, and so could one on page 6 without text.
  EXPECT_EQ(numbers(pagesBack(1, 6, true)), Numbers({2, 3, 4, 6}));
  EXPECT_EQ(numbers(pagesBack(1, 6, false)), Numbers({2, 3, 4}));
  EXPECT_EQ(numbers(pagesBack(-1, 4, true)), Numbers({0, 1, 2, 4}));
  EXPECT_EQ(numbers(pagesBack(-1, 4, false)), Numbers({0, 1, 2}));
}

TEST(LayoutPreviewPages, GoesBackToWhatIsBeforeTheElement) {
  using LayoutPreviewPages::pageBack;
  for (const bool hasText : {false, true}) {
    EXPECT_EQ(pageBack(1, 4, hasText, Found{3, true, false}), 2);  // on the page before
    EXPECT_EQ(pageBack(1, 4, hasText, Found{3, true, true}), 2);
    EXPECT_EQ(pageBack(1, 4, hasText, Found{3, false, true}), 3);    // on the same page
    EXPECT_EQ(pageBack(1, 4, hasText, Found{1, true, false}), 1);    // not past the page of the text before
    EXPECT_EQ(pageBack(-1, 0, hasText, Found{0, true, false}), -1);  // out of the chapter
    EXPECT_EQ(pageBack(-1, 0, hasText, Found{0, false, false}), 0);
  }
  EXPECT_EQ(pageBack(1, 4, true, std::nullopt), 4);
  EXPECT_EQ(pageBack(1, 4, false, std::nullopt), 1);  // page 4 has the text after it
  EXPECT_EQ(pageBack(-1, 2, true, std::nullopt), 2);
  EXPECT_EQ(pageBack(-1, 2, false, std::nullopt), 0);  // not out of the chapter
}

// Whatever is found, a turn stays between the pages of the text on either side of it.
TEST(LayoutPreviewPages, ATurnStaysBetweenTheTextOnEitherSide) {
  const auto within = [](const Numbers& pages, const int from, const int to, const auto& turn) {
    EXPECT_LE(pages.size(), size_t{LayoutPreviewPages::Pages::kInARow + 2});
    std::vector<std::optional<Found>> all{std::nullopt};
    for (const int page : pages) {
      for (const bool first : {false, true}) {
        for (const bool last : {false, true}) all.emplace_back(Found{page, first, last});
      }
    }
    for (const auto& found : all) {
      const int page = turn(found);
      EXPECT_TRUE(from <= page && page <= to)
          << page << " is not in " << from << ".." << to << (found ? ", found on " : "") << (found ? found->page : 0);
    }
  };
  for (int from = -1; from <= 3; ++from) {
    for (int to = std::max(0, from); to <= from + 8; ++to) {
      for (const bool hasText : {false, true}) {
        within(numbers(LayoutPreviewPages::pagesBack(from, to, hasText)), from, to,
               [&](const auto& found) { return LayoutPreviewPages::pageBack(from, to, hasText, found); });
        if (from < 0) continue;
        within(numbers(LayoutPreviewPages::pagesForward(from, to, hasText)), from, to,
               [&](const auto& found) { return LayoutPreviewPages::pageForward(from, to, found); });
      }
    }
  }
}
