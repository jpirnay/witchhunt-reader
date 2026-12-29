// applyBayerDither4Level(): the reader's grey pictures and the GIF and sleep pictures are dithered to four levels with
// a 4 x 4 ordered dither. However it is computed, every grey in every cell of the matrix must get the level the
// definition gives: the grey plus the cell's offset, clamped to 0..255, quantised at the midpoints.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <vector>

#include "BitmapHelpers.h"
#include "DitherUtils.h"

namespace {

uint8_t definition(const uint8_t gray, const int x, const int y) {
  static const uint8_t kMatrix[4][4] = {
      {0, 8, 2, 10},
      {12, 4, 14, 6},
      {3, 11, 1, 9},
      {15, 7, 13, 5},
  };
  int adjusted = gray + (kMatrix[y & 3][x & 3] - 8) * 5;
  if (adjusted < 0) adjusted = 0;
  if (adjusted > 255) adjusted = 255;
  return adjusted >= 213 ? 3 : static_cast<uint8_t>((adjusted + 42) / 85);
}

}  // namespace

// Negative and large coordinates too: a picture placed partly off the screen passes them.
TEST(BayerDither4Level, EveryGreyInEveryCellGetsTheLevelOfItsClampedSum) {
  int checked = 0;
  for (int gray = 0; gray < 256; gray++) {
    for (int y = -8; y < 12; y++) {
      for (int x = -8; x < 12; x++) {
        ASSERT_EQ(definition(static_cast<uint8_t>(gray), x, y),
                  applyBayerDither4Level(static_cast<uint8_t>(gray), x, y))
            << "gray " << gray << " at " << x << "," << y;
        checked++;
      }
    }
  }
  EXPECT_EQ(256 * 20 * 20, checked);
  EXPECT_EQ(definition(200, 799, 479), applyBayerDither4Level(200, 799, 479));
  EXPECT_EQ(definition(1, 1000003, 70001), applyBayerDither4Level(1, 1000003, 70001));
}

// Black and white stay black and white in every cell, and a mid grey takes more than one level across the matrix.
TEST(BayerDither4Level, KeepsTheRailsAndDithersTheGreysBetween) {
  bool sawLevel1 = false;
  bool sawLevel2 = false;
  for (int y = 0; y < 4; y++) {
    for (int x = 0; x < 4; x++) {
      EXPECT_EQ(0, applyBayerDither4Level(0, x, y));
      EXPECT_EQ(3, applyBayerDither4Level(255, x, y));
      const uint8_t mid = applyBayerDither4Level(128, x, y);
      sawLevel1 |= mid == 1;
      sawLevel2 |= mid == 2;
    }
  }
  EXPECT_TRUE(sawLevel1 && sawLevel2);
}

namespace {

constexpr int kSide = 240;

struct FlatGray {
  int mean = 0;      // of the 1-bit rendition, 0..255
  int disagree = 0;  // pixels the 4-level dither has black or white and the 1-bit rendition does not
};

FlatGray flatGray(const uint8_t gray, const OneBitRule rule) {
  Atkinson1BitDitherer ditherer(kSide);
  EXPECT_TRUE(ditherer.active());
  FlatGray out;
  int whites = 0;
  for (int y = 0; y < kSide; y++) {
    for (int x = 0; x < kSide; x++) {
      const uint8_t base = dither1Bit(ditherer, rule, gray, x, x, y);
      const uint8_t level = applyBayerDither4Level(gray, x, y);
      EXPECT_TRUE(base == 0 || base == 3);
      whites += base == 3;
      out.disagree += (level == 0 || level == 3) && base != level;
    }
    ditherer.nextRow();
  }
  out.mean = whites * 255 / (kSide * kSide);
  return out;
}

}  // namespace

// The 1-bit rendition under a picture's grays takes the blacks and whites of the 4-level dither drawn over it. It is
// also all of the picture where no gray pass runs (Images: Black & White, Dark Mode), so every gray stays as bright as
// the dither on its own makes it: the error of a pixel taken over is passed on like any other's.
TEST(Dither1Bit, TakesTheBlacksAndWhitesOverAndKeepsTheBrightness) {
  int disagreeAlone = 0;
  for (int gray = 0; gray < 256; gray++) {
    SCOPED_TRACE(gray);
    const FlatGray alone = flatGray(static_cast<uint8_t>(gray), OneBitRule::Itself);
    const FlatGray under = flatGray(static_cast<uint8_t>(gray), OneBitRule::UnderGrays);
    disagreeAlone += alone.disagree;
    EXPECT_EQ(0, under.disagree);
    EXPECT_LE(std::abs(under.mean - alone.mean), 8);
  }
  EXPECT_GT(disagreeAlone, 0) << "two dithers that agree by themselves need no rule";
}

namespace {

// The black pixels of a kSide x kSide picture, by the dither under `rule`. `grayAt(x, y)`: the picture.
template <typename GrayAt>
std::vector<bool> blacksOf(const OneBitRule rule, const GrayAt& grayAt) {
  Atkinson1BitDitherer ditherer(kSide);
  std::vector<bool> black(kSide * kSide);
  for (int y = 0; y < kSide; y++) {
    for (int x = 0; x < kSide; x++) black[y * kSide + x] = dither1Bit(ditherer, rule, grayAt(x, y), x, x, y) == 0;
    ditherer.nextRow();
  }
  return black;
}

int count(const std::vector<bool>& black) { return static_cast<int>(std::count(black.begin(), black.end(), true)); }

}  // namespace

// Images: Black & White shows the 1-bit rendition alone. The Atkinson dither passes on 6/8 of an error, so a flat area
// of 224 or lighter never collected a dot, and pale parts of a drawing (225, the beams of a lighthouse) were gone. They
// get theirs, about as many as the gray asks for at its darker end and always some, spread over the whole area.
TEST(Dither1Bit, BlackAndWhiteShowsAVeryLightGray) {
  for (int gray = 216; gray < 230; gray++) {
    SCOPED_TRACE(gray);
    const auto black = blacksOf(OneBitRule::BlackAndWhite, [&](int, int) { return static_cast<uint8_t>(gray); });
    const int percent = count(black) * 100 / (kSide * kSide);
    EXPECT_GE(percent, 4);
    EXPECT_LE(percent, 14);
    // No empty patch: every 16 x 16 square inside has a dot.
    for (int top = 16; top + 16 <= kSide; top += 16) {
      for (int left = 16; left + 16 <= kSide; left += 16) {
        int dots = 0;
        for (int y = top; y < top + 16; y++)
          for (int x = left; x < left + 16; x++) dots += black[y * kSide + x];
        EXPECT_GT(dots, 0) << "at " << left << "," << top;
      }
    }
  }
}

// Paper that is not quite white stays clean, which is what the lost grays bought: 230 and lighter has no dot, and
// neither has paper whose noise stays above that. Where the noise reaches below it (paper of 232, -6..6) the odd dot
// is all there is: noise here is stronger than what a JPEG leaves (a scan of 232, saved at 85 %: four dots off the
// letters in 71,400 pixels, three without the rule).
TEST(Dither1Bit, BlackAndWhiteKeepsPaperClean) {
  for (int gray = 230; gray < 256; gray++) {
    SCOPED_TRACE(gray);
    EXPECT_EQ(0, count(blacksOf(OneBitRule::BlackAndWhite, [&](int, int) { return static_cast<uint8_t>(gray); })));
  }
  // -6..6 around the paper, in 8 x 8 blocks as a JPEG has it: a third of them noisy, the rest flat.
  const auto dotsOnPaper = [](const int paper) {
    return count(blacksOf(OneBitRule::BlackAndWhite, [paper](const int x, const int y) {
      const uint32_t block = static_cast<uint32_t>((x >> 3) * 73856093) ^ static_cast<uint32_t>((y >> 3) * 19349663);
      if (block % 3 != 0) return static_cast<uint8_t>(paper);
      const uint32_t pixel = (static_cast<uint32_t>(x) * 2654435761u) ^ (static_cast<uint32_t>(y) * 40503u);
      return static_cast<uint8_t>(paper - 6 + static_cast<int>((pixel >> 13) % 13));
    }));
  };
  EXPECT_EQ(0, dotsOnPaper(240));
  EXPECT_EQ(0, dotsOnPaper(236));
  EXPECT_LT(dotsOnPaper(232), kSide * kSide / 2000);
}

// Everything darker keeps its dots one for one, and so does a line drawing on white paper.
TEST(Dither1Bit, BlackAndWhiteKeepsTheDotsOfDarkerGrays) {
  for (int gray = 0; gray <= 212; gray++) {
    SCOPED_TRACE(gray);
    const auto flat = [&](int, int) { return static_cast<uint8_t>(gray); };
    EXPECT_TRUE(blacksOf(OneBitRule::BlackAndWhite, flat) == blacksOf(OneBitRule::UnderGrays, flat));
  }
  const auto drawing = [](const int x, const int y) {
    return static_cast<uint8_t>((x + y / 3) % 11 == 0 ? 20 : (x * y) % 37 == 0 ? 120 : 255);
  };
  EXPECT_TRUE(blacksOf(OneBitRule::BlackAndWhite, drawing) == blacksOf(OneBitRule::UnderGrays, drawing));
}

// The base under the grays and the picture diffused by itself know nothing of it: 225 stays without a dot there.
TEST(Dither1Bit, OnlyBlackAndWhiteLiftsAVeryLightGray) {
  const auto beam = [](int, int) { return uint8_t{225}; };
  EXPECT_GT(count(blacksOf(OneBitRule::BlackAndWhite, beam)), 0);
  EXPECT_EQ(0, count(blacksOf(OneBitRule::UnderGrays, beam)));
  EXPECT_EQ(0, count(blacksOf(OneBitRule::Itself, beam)));
}
