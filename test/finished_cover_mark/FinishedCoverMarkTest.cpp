// The finished-book mark's geometry: a band across the foot of the cover, inside its frame, with a
// tick and the word when both fit and the tick alone when they do not.

#include <gtest/gtest.h>

#include <cstdlib>

#include "components/FinishedCoverMark.h"

namespace {

using FinishedCoverMark::Box;
using FinishedCoverMark::Layout;
using FinishedCoverMark::place;
using FinishedCoverMark::Word;

// UI_10's faces, as GfxRenderer measures them (advanceY and ascender of the regular face): Inter 10
// at the normal UI size, Inter 12 at Large.
constexpr int kUi10Line = 25;
constexpr int kUi10Ascender = 21;
constexpr int kUi12Line = 30;
constexpr int kUi12Ascender = 25;

// A grid cover as FileBrowserActivity hands it over: the 196x240 thumbnail and its 1 px frame.
constexpr Box kGridCover{10, 100, 198, 242};
// A Lyra Tiles "Also reading" cover, its frame the slot's own edge.
constexpr Box kStripCover{20, 300, 54, 90};

Box innerOf(const Box& cover) { return {cover.x + 1, cover.y + 1, cover.width - 2, cover.height - 2}; }

// Everything the mark draws stays inside the cover's frame, the tick and the word inside the band.
void expectContained(const Box& cover, const Word& word, const Layout& l) {
  const Box inner = innerOf(cover);
  EXPECT_GE(l.band.x, inner.x);
  EXPECT_GE(l.band.y, inner.y);
  EXPECT_LE(l.band.x + l.band.width, inner.x + inner.width);
  EXPECT_EQ(l.band.y + l.band.height, inner.y + inner.height);  // at the foot
  if (l.tick.width > 0) {
    EXPECT_GE(l.tick.x, l.band.x + FinishedCoverMark::kSidePadding);
    EXPECT_GE(l.tick.y, l.band.y);
    EXPECT_LE(l.tick.y + l.tick.height, l.band.y + l.band.height);
  }
  if (l.showWord) {
    EXPECT_GT(l.tick.width, 0);
    EXPECT_GE(l.wordX, l.tick.x + l.tick.width);
    EXPECT_LE(l.wordX + word.width, l.band.x + l.band.width - FinishedCoverMark::kSidePadding);
    EXPECT_GE(l.wordY, l.band.y);
    EXPECT_LE(l.wordY + word.ascender, l.band.y + l.band.height);  // the baseline
  }
}

TEST(FinishedCoverMark, GridCoverGetsAOneLineBandWithTickAndWord) {
  const Word word{kUi10Line, kUi10Ascender, 70};
  const Layout l = place(kGridCover, word);
  expectContained(kGridCover, word, l);
  EXPECT_TRUE(l.showWord);
  EXPECT_EQ(l.band.height, kUi10Line);
  EXPECT_EQ(l.band.width, kGridCover.width - 2);
  // The tick stands on the word's baseline.
  EXPECT_EQ(l.tick.y + l.tick.height, l.wordY + kUi10Ascender);
  // Tick and word are centred together in the band.
  const int left = l.tick.x - l.band.x;
  const int right = l.band.x + l.band.width - (l.wordX + word.width);
  EXPECT_LE(std::abs(left - right), 1);
}

TEST(FinishedCoverMark, LargeUiFontStillFitsTheGridCover) {
  const Word word{kUi12Line, kUi12Ascender, 84};
  const Layout l = place(kGridCover, word);
  expectContained(kGridCover, word, l);
  EXPECT_TRUE(l.showWord);
  EXPECT_EQ(l.band.height, kUi12Line);
}

// The Tiles strip's covers are too short for a line-tall band at a sixth of the height and too narrow
// for the word: a thinner band, the tick centred in it.
TEST(FinishedCoverMark, StripCoverKeepsTheTickAlone) {
  const Word word{kUi10Line, kUi10Ascender, 70};
  const Layout l = place(kStripCover, word);
  expectContained(kStripCover, word, l);
  EXPECT_FALSE(l.showWord);
  EXPECT_LT(l.band.height, kUi10Line);
  EXPECT_GE(l.band.height, FinishedCoverMark::kMinBandHeight);
  ASSERT_GT(l.tick.width, 0);
  EXPECT_LE(std::abs((l.tick.x - l.band.x) - (l.band.x + l.band.width - l.tick.x - l.tick.width)), 1);
  EXPECT_LE(std::abs((l.tick.y - l.band.y) - (l.band.y + l.band.height - l.tick.y - l.tick.height)), 1);
}

// A translation too wide for the cover drops the word, not the band or the tick.
TEST(FinishedCoverMark, WordTooWideLeavesTheTick) {
  const Word word{kUi10Line, kUi10Ascender, 190};
  const Layout l = place(kGridCover, word);
  expectContained(kGridCover, word, l);
  EXPECT_FALSE(l.showWord);
  EXPECT_EQ(l.band.height, kUi10Line);
  EXPECT_GT(l.tick.width, 0);
}

TEST(FinishedCoverMark, TinyCoverDrawsNoTick) {
  const Word word{kUi10Line, kUi10Ascender, 70};
  const Box cover{0, 0, 12, 14};
  const Layout l = place(cover, word);
  expectContained(cover, word, l);
  EXPECT_FALSE(l.showWord);
  EXPECT_EQ(l.tick.width, 0);
  const Layout none = place(Box{0, 0, 2, 2}, word);
  EXPECT_EQ(none.band.width, 0);
}

// Every cover size from the strip's up to the full grid's, at both UI sizes and with a short and a
// long word: the mark stays inside the frame, and the band never takes more than a sixth of a cover
// tall enough for the word.
TEST(FinishedCoverMark, StaysInsideEveryCoverSize) {
  const Word words[] = {{kUi10Line, kUi10Ascender, 50},
                        {kUi10Line, kUi10Ascender, 120},
                        {kUi12Line, kUi12Ascender, 60},
                        {kUi12Line, kUi12Ascender, 140}};
  for (const Word& word : words) {
    for (int w = 16; w <= 200; w += 7) {
      for (int h = 20; h <= 250; h += 9) {
        const Box cover{5, 5, w, h};
        const Layout l = place(cover, word);
        SCOPED_TRACE(testing::Message() << w << "x" << h << " word " << word.width);
        expectContained(cover, word, l);
        if (l.showWord) {
          EXPECT_LE(l.band.height * FinishedCoverMark::kMaxShareOfHeight, h - 2);
        }
      }
    }
  }
}

}  // namespace
