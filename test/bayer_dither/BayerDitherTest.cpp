// applyBayerDither4Level(): the reader's grey pictures and the GIF and sleep pictures are dithered to four levels with
// a 4 x 4 ordered dither. However it is computed, every grey in every cell of the matrix must get the level the
// definition gives: the grey plus the cell's offset, clamped to 0..255, quantised at the midpoints.
#include <gtest/gtest.h>

#include <cstdint>
#include <cstdlib>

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
