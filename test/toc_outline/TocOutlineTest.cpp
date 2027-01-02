// The chapter list's rows while its branches fold (src/activities/reader/TocOutline.h).
#include <gtest/gtest.h>

#include <algorithm>
#include <random>
#include <vector>

#include "activities/reader/TocOutline.h"

namespace {

using Mark = TocOutline::Mark;

// A book's contents as its levels, and how often they are read.
struct Contents {
  std::vector<uint8_t> levels;
  int failFrom = 1 << 30;  // entries the card does not give
  mutable int reads = 0;
  mutable int entriesRead = 0;

  static bool read(const void* ctx, const int first, const int count, uint8_t* const out) {
    const auto& self = *static_cast<const Contents*>(ctx);
    ++self.reads;
    self.entriesRead += count;
    EXPECT_GE(first, 0);
    EXPECT_GT(count, 0);
    EXPECT_LE(first + count, static_cast<int>(self.levels.size()));
    if (first + count > self.failFrom) return false;
    std::copy_n(self.levels.begin() + first, count, out);
    return true;
  }
};

void load(TocOutline& outline, const Contents& contents, const int current, const int fits = 0) {
  outline.load(static_cast<int>(contents.levels.size()), current, fits, &Contents::read, &contents);
}

std::vector<int> entries(TocOutline& outline) {
  std::vector<int> out;
  for (int row = 0; row < outline.rowCount(); ++row) out.push_back(outline.entryAt(row));
  return out;
}

Contents bookOfParts(const int parts, const int chapters) {
  Contents book;
  for (int part = 0; part < parts; ++part) {
    book.levels.push_back(1);
    book.levels.insert(book.levels.end(), chapters, 2);
  }
  return book;
}

// 0 Preface, 1 Part One (2, 3 (4, 5), 6), 7 Part Two (8, 9), 10 Notes
const Contents kBook{{1, 1, 2, 2, 3, 3, 2, 1, 2, 2, 1}};

}  // namespace

TEST(TocOutline, OpensAtTheBranchBeingRead) {
  TocOutline outline;
  load(outline, kBook, 8);
  ASSERT_TRUE(outline.folds());
  EXPECT_EQ(entries(outline), (std::vector<int>{0, 1, 7, 8, 9, 10}));
  EXPECT_EQ(outline.rowOf(8), 3);
  EXPECT_EQ(outline.markOf(0), Mark::None);
  EXPECT_EQ(outline.markOf(1), Mark::Folded);
  EXPECT_EQ(outline.markOf(7), Mark::Open);
  EXPECT_EQ(outline.markOf(8), Mark::None);
}

TEST(TocOutline, OpensEveryBranchTheChapterLiesIn) {
  TocOutline outline;
  load(outline, kBook, 5);
  EXPECT_EQ(entries(outline), (std::vector<int>{0, 1, 2, 3, 4, 5, 6, 7, 10}));
  EXPECT_EQ(outline.markOf(1), Mark::Open);
  EXPECT_EQ(outline.markOf(3), Mark::Open);
}

// The chapter being read is the heading itself: its sections are a press away.
TEST(TocOutline, AHeadingBeingReadStaysFolded) {
  TocOutline outline;
  load(outline, kBook, 3);
  EXPECT_EQ(entries(outline), (std::vector<int>{0, 1, 2, 3, 6, 7, 10}));
  EXPECT_EQ(outline.markOf(3), Mark::Folded);
}

TEST(TocOutline, OpeningABranchFoldsTheOneBefore) {
  TocOutline outline;
  load(outline, kBook, 5);
  EXPECT_TRUE(outline.open(7));
  EXPECT_EQ(entries(outline), (std::vector<int>{0, 1, 7, 8, 9, 10}));
  EXPECT_EQ(outline.rowOf(7), 2) << "the rows of Part One above it are gone";
  EXPECT_FALSE(outline.open(7)) << "it is open";
  EXPECT_FALSE(outline.open(8)) << "nothing lies under it";
}

TEST(TocOutline, OpeningABranchInsideAnotherKeepsTheOuterOne) {
  TocOutline outline;
  load(outline, kBook, 2);
  EXPECT_EQ(entries(outline), (std::vector<int>{0, 1, 2, 3, 6, 7, 10}));
  EXPECT_TRUE(outline.open(3));
  EXPECT_EQ(entries(outline), (std::vector<int>{0, 1, 2, 3, 4, 5, 6, 7, 10}));
}

TEST(TocOutline, FoldClosesTheBranchAnEntryLiesIn) {
  TocOutline outline;
  load(outline, kBook, 5);
  EXPECT_EQ(outline.headingToFold(6), 1) << "behind the inner branch, and in the outer one";
  EXPECT_EQ(outline.headingToFold(0), -1);
  EXPECT_EQ(outline.headingToFold(7), -1) << "folded, and at the top";
  EXPECT_EQ(outline.headingToFold(10), -1);

  EXPECT_EQ(outline.fold(5), 3);
  EXPECT_EQ(entries(outline), (std::vector<int>{0, 1, 2, 3, 6, 7, 10}));
  EXPECT_EQ(outline.fold(3), 1) << "folded itself: the branch it lies in";
  EXPECT_EQ(entries(outline), (std::vector<int>{0, 1, 7, 10}));
  EXPECT_EQ(outline.fold(1), -1);
}

TEST(TocOutline, FoldingTheOuterBranchTakesTheInnerWithIt) {
  TocOutline outline;
  load(outline, kBook, 5);
  EXPECT_EQ(outline.fold(1), 1);
  EXPECT_TRUE(outline.open(1));
  EXPECT_EQ(entries(outline), (std::vector<int>{0, 1, 2, 3, 6, 7, 10}));
}

TEST(TocOutline, AnEntryInAFoldedBranchHasItsHeadingsRow) {
  TocOutline outline;
  load(outline, kBook, 8);
  for (const int entry : {1, 2, 4, 6}) EXPECT_EQ(outline.rowOf(entry), 1) << entry;
}

TEST(TocOutline, AListWithoutBranchesOrOnOneScreenIsWhole) {
  TocOutline outline;
  load(outline, kBook, 8, /*fits=*/11);
  EXPECT_FALSE(outline.folds());
  EXPECT_EQ(outline.rowCount(), 11);
  EXPECT_EQ(outline.entryAt(9), 9);
  EXPECT_EQ(outline.rowOf(9), 9);
  EXPECT_EQ(outline.markOf(7), Mark::None);
  EXPECT_EQ(outline.headingToFold(8), -1);
  EXPECT_FALSE(outline.open(1));
  EXPECT_EQ(outline.entryAt(11), -1);
  EXPECT_EQ(outline.entryAt(-1), -1);

  const Contents flat{std::vector<uint8_t>(300, 1)};
  load(outline, flat, 200);
  EXPECT_FALSE(outline.folds());
  EXPECT_EQ(outline.rowCount(), 300);

  load(outline, Contents{}, 0);
  EXPECT_EQ(outline.rowCount(), 0);
  EXPECT_EQ(outline.entryAt(0), -1);
}

// Levels that skip one, and a first entry deeper than those behind it.
TEST(TocOutline, LevelsNeedNoOrder) {
  const Contents odd{{3, 3, 1, 4, 2, 0, 2, 5, 5}};
  TocOutline outline;
  load(outline, odd, 7);
  EXPECT_EQ(entries(outline), (std::vector<int>{0, 1, 2, 5, 6, 7, 8}));
  EXPECT_TRUE(outline.open(2));
  EXPECT_EQ(entries(outline), (std::vector<int>{0, 1, 2, 3, 4, 5}));
}

TEST(TocOutline, LevelsPastTheDeepestCountAsOne) {
  Contents deep;
  for (int level = 1; level <= 40; ++level) deep.levels.push_back(static_cast<uint8_t>(level));
  TocOutline outline;
  load(outline, deep, 39);
  EXPECT_EQ(outline.rowCount(), 40) << "the branch being read is open to its end";
  while (outline.fold(outline.entryAt(outline.rowCount() - 1)) >= 0) {
  }
  EXPECT_EQ(outline.rowCount(), 1);
}

TEST(TocOutline, LevelsTheCardDoesNotGiveLeaveTheListWhole) {
  Contents broken = kBook;
  broken.failFrom = 4;
  TocOutline outline;
  load(outline, broken, 8);
  EXPECT_FALSE(outline.folds());
  EXPECT_EQ(outline.rowCount(), 11);
}

// The rows by the rule, whatever the walk: an entry shows if everything it lies under is open.
TEST(TocOutline, EveryRowFollowsTheRule) {
  std::mt19937 random(7);
  for (int round = 0; round < 300; ++round) {
    Contents contents;
    const int count = 2 + static_cast<int>(random() % (round % 10 ? 90 : 600));  // at times more rows than are kept
    const int depth = 2 + static_cast<int>(random() % 5);
    for (int i = 0; i < count; ++i) contents.levels.push_back(static_cast<uint8_t>(1 + random() % depth));
    const auto& levels = contents.levels;
    const auto above = [&levels](int entry) {
      const int level = levels[entry];
      while (--entry >= 0 && levels[entry] >= level) {
      }
      return entry;
    };
    TocOutline outline;
    int current = static_cast<int>(random() % count);
    load(outline, contents, current);
    if (!outline.folds()) continue;
    std::vector<bool> open(count, false);
    const auto openOnly = [&](int entry) {
      std::fill(open.begin(), open.end(), false);
      for (; entry >= 0; entry = above(entry)) open[entry] = true;
    };
    openOnly(above(current));
    for (int step = 0; step < 12; ++step) {
      std::vector<int> expected;
      for (int i = 0; i < count; ++i) {
        bool shown = true;
        for (int a = above(i); a >= 0; a = above(a)) shown = shown && open[a];
        if (shown) expected.push_back(i);
      }
      ASSERT_EQ(entries(outline), expected) << "round " << round << " step " << step;
      for (size_t row = expected.size(); row-- > 0;) {
        ASSERT_EQ(outline.entryAt(static_cast<int>(row)), expected[row]) << "backwards";
        ASSERT_EQ(outline.rowOf(expected[row]), static_cast<int>(row));
      }
      const int entry = expected[random() % expected.size()];
      const bool branch = entry + 1 < count && levels[entry + 1] > levels[entry];
      ASSERT_EQ(outline.markOf(entry), !branch ? Mark::None : open[entry] ? Mark::Open : Mark::Folded);
      if (random() % 2) {
        ASSERT_EQ(outline.open(entry), branch && !open[entry]);
        if (branch && !open[entry]) openOnly(entry);
      } else {
        const int heading = open[entry] ? entry : above(entry);
        ASSERT_EQ(outline.fold(entry), heading);
        if (heading >= 0) openOnly(above(heading));
      }
    }
  }
}

// A contents longer than the window of levels, as a Bible's with its verses or a dictionary's: the same rows.
TEST(TocOutline, AContentsLongerThanItsWindowIsReadInParts) {
  const Contents large = bookOfParts(250, 40);
  ASSERT_GT(large.levels.size(), 4u * TocOutline::kWindowEntries);
  TocOutline outline;
  const int current = 41 * 200 + 7;
  load(outline, large, current);
  EXPECT_EQ(outline.rowCount(), 250 + 40);
  const int row = outline.rowOf(current);
  EXPECT_EQ(row, 200 + 7);
  EXPECT_EQ(outline.entryAt(row), current);
  for (int i = row - 20; i < row; ++i) EXPECT_EQ(outline.entryAt(i), i <= 200 ? i * 41 : 41 * 200 + i - 200);

  EXPECT_TRUE(outline.open(0));
  EXPECT_EQ(outline.entryAt(outline.rowCount() - 1), 41 * 249);
  EXPECT_EQ(outline.entryAt(3), 3);
}

// What a press costs there. The card's reads are the time it takes: on an X3, a list that asked for the levels again at
// every row it drew took 4.7 s to fold a part of 5,000 entries (2027-01-02).
TEST(TocOutline, APressInALongContentsWalksAlongItOnce) {
  Contents large = bookOfParts(250, 40);
  const int count = static_cast<int>(large.levels.size());
  constexpr int kWindow = TocOutline::kWindowEntries;
  constexpr int kPage = 16;
  TocOutline outline;

  // As the chapter list asks: each row with its mark, laid out and then drawn, and the sides' hints.
  const auto draw = [&outline](const int top, const int selected) {
    for (int pass = 0; pass < 2; ++pass) {
      for (int row = top; row < std::min(top + kPage, outline.rowCount()); ++row) {
        const int entry = outline.entryAt(row);
        ASSERT_GE(entry, 0);
        outline.markOf(entry);
      }
      outline.headingToFold(outline.entryAt(selected));
      outline.markOf(outline.entryAt(selected));
    }
  };
  const auto cost = [&large](const auto& press) {
    large.entriesRead = 0;
    press();
    return large.entriesRead;
  };

  const int current = 41 * 200 + 7;
  int row = 0;
  EXPECT_LE(cost([&] {
              load(outline, large, current);
              row = outline.rowOf(current);
            }),
            2 * count + 2 * kWindow);
  EXPECT_EQ(cost([&] { draw(row - kPage + 1, row); }), 0) << "the selected row last";
  EXPECT_EQ(cost([&] { draw(row, row); }), 0) << "and first";
  EXPECT_LE(cost([&] { draw(row + 1, row + 1 + kPage); }), count) << "a page on";
  EXPECT_LE(cost([&] { draw(row - 3 * kPage, row - 3 * kPage); }), count + kWindow) << "pages back";

  EXPECT_LE(cost([&] {
              const int heading = outline.fold(current);
              ASSERT_EQ(heading, 41 * 200);
              row = outline.rowOf(heading);
              draw(row - kPage / 2, row);
            }),
            count + 2 * kWindow);
  EXPECT_EQ(row, 200);
  EXPECT_EQ(cost([&] { draw(row - kPage / 2 + 1, row + 1); }), 0) << "a row on";
  EXPECT_LE(cost([&] {
              ASSERT_TRUE(outline.open(41 * 201));
              row = outline.rowOf(41 * 201);
              draw(row, row);
            }),
            count + 2 * kWindow);
  EXPECT_EQ(row, 201);
}
