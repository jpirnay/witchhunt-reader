// Where the reader goes from a page laid out alone once the chapter is laid out anew behind it. A chapter here is the
// offsets its pages start at in the visible text, looked up as Section::getPageForVisibleTextOffset does: the last page
// that starts at or before the offset. A picture's page has no text, so the page after it starts at the same offset.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <vector>

#include "activities/reader/LayoutPreviewPages.h"

namespace {

struct Chapter {
  std::vector<uint32_t> starts;

  int pageAt(const uint32_t offset) const {
    return static_cast<int>(std::upper_bound(starts.begin(), starts.end(), offset) - starts.begin()) - 1;
  }
  // As EpubReaderActivity::previewedPageInSection asks, for a page laid out alone with the text [from, to).
  int after(const uint32_t from, const uint32_t to) const {
    const bool picture = to <= from;
    const uint32_t lastEnd = picture ? from : to;
    return LayoutPreviewPages::pageAfter(lastEnd > 0 ? pageAt(lastEnd - 1) : -1, pageAt(to), picture);
  }
  // As EpubReaderActivity::turnFromPreview asks.
  int before(const uint32_t from, const bool startsWithPicture) const {
    return LayoutPreviewPages::pageBefore(pageAt(from - 1), pageAt(from), startsWithPicture);
  }
};

}  // namespace

TEST(LayoutPreviewPages, ForwardIsThePageWithTheNextWord) {
  const Chapter chapter{{0, 150, 300, 450}};
  EXPECT_EQ(chapter.after(100, 200), 1);  // within a page: its first lines are read twice
  EXPECT_EQ(chapter.after(100, 300), 2);  // at a page's start: nothing is
  EXPECT_EQ(chapter.after(250, 301), 2);
  EXPECT_EQ(chapter.after(400, 460), 3);
}

TEST(LayoutPreviewPages, BackIsThePageWithTheWordBefore) {
  const Chapter chapter{{0, 150, 300, 450}};
  EXPECT_EQ(chapter.before(200, false), 1);
  EXPECT_EQ(chapter.before(300, false), 1);
  EXPECT_EQ(chapter.before(301, false), 2);
}

// The chapter's first page holds the next word too: a turn forward still has to leave the page it stands for.
TEST(LayoutPreviewPages, ForwardNeverStaysOnTheFirstPage) {
  const Chapter chapter{{0, 400}};
  EXPECT_EQ(chapter.after(0, 200), 1);
  EXPECT_EQ(chapter.after(100, 390), 1);
}

// No word is passed over in either direction, whatever the two layouts are.
TEST(LayoutPreviewPages, NoTextIsSkipped) {
  for (uint32_t pageLength = 1; pageLength <= 12; ++pageLength) {
    Chapter chapter;
    for (uint32_t start = 0; start < 60; start += pageLength) chapter.starts.push_back(start);
    for (uint32_t from = 0; from < 59; ++from) {
      for (uint32_t to = from + 1; to < 60; ++to) {
        const int forward = chapter.after(from, to);
        // Page 0 holding the next word is the one case where it is not the page gone to.
        EXPECT_EQ(forward, std::max(1, chapter.pageAt(to))) << pageLength << ": " << from << ".." << to;
      }
      if (from > 0) EXPECT_EQ(chapter.before(from, false), chapter.pageAt(from - 1)) << pageLength << ": " << from;
    }
  }
}

// Page 1 is a picture's between the text of pages 0 and 2, which start at the same offset after it.
TEST(LayoutPreviewPages, APictureAfterThePageIsNotSkipped) {
  const Chapter chapter{{0, 150, 150, 300}};
  EXPECT_EQ(chapter.after(50, 150), 1);
  EXPECT_EQ(chapter.after(50, 151), 2);
}

TEST(LayoutPreviewPages, APictureBeforeThePageIsNotSkipped) {
  const Chapter chapter{{0, 150, 150, 300}};
  EXPECT_EQ(chapter.before(150, /*startsWithPicture=*/false), 1);
  EXPECT_EQ(chapter.before(151, false), 2);
}

// The page laid out alone is the picture's itself.
TEST(LayoutPreviewPages, APicturesOwnPageHasTheTextOnEitherSide) {
  const Chapter chapter{{0, 150, 150, 300}};
  EXPECT_EQ(chapter.after(150, 150), 2);
  EXPECT_EQ(chapter.before(150, /*startsWithPicture=*/true), 0);
}

// A cover's page: nothing before it.
TEST(LayoutPreviewPages, APictureAtTheChaptersStart) {
  const Chapter chapter{{0, 0, 200}};
  EXPECT_EQ(chapter.after(0, 0), 1);
}
