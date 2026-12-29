#pragma once

#include <stdint.h>

#include <cstring>
#include <new>

#include "OneBitRule.h"

// 4x4 Bayer matrix for ordered dithering
inline constexpr uint8_t bayer4x4[4][4] = {
    {0, 8, 2, 10},
    {12, 4, 14, 6},
    {3, 11, 1, 9},
    {15, 7, 13, 5},
};

constexpr uint8_t quantizeGray4Level(uint8_t gray) { return gray >= 213 ? 3 : static_cast<uint8_t>((gray + 42) / 85); }

namespace bayer4_detail {

// A cell's offset, (bayer - 8) * 5, is -40..35: about half the quantization step of 85 either way.
constexpr int kLowestOffset = -40;
constexpr int kOffsetSpan = 75;

// What applyBayerDither4Level() reads. The level of clamp(gray + offset) depends on the sum alone: quantizeGray4Level()
// steps at 43, 128 and 213, all inside 0..255, so the clamp never moves a sum across a step. So a cell keeps its
// offset, shifted to 0..75, and `level` holds the level of every sum from -40 to 290, shifted the same way: per pixel
// two table reads, where the clamps and the quantization took compares, branches and a division by 85.
struct Tables {
  uint8_t offset[4][4];
  uint8_t level[256 + kOffsetSpan];
};

constexpr Tables makeTables() {
  Tables t{};
  for (int y = 0; y < 4; y++) {
    for (int x = 0; x < 4; x++) {
      t.offset[y][x] = static_cast<uint8_t>((bayer4x4[y][x] - 8) * 5 - kLowestOffset);
    }
  }
  for (int i = 0; i < 256 + kOffsetSpan; i++) {
    int sum = i + kLowestOffset;
    if (sum < 0) sum = 0;
    if (sum > 255) sum = 255;
    t.level[i] = quantizeGray4Level(static_cast<uint8_t>(sum));
  }
  return t;
}

inline constexpr Tables kTables = makeTables();

}  // namespace bayer4_detail

// Ordered dither to black or white (level 0 or 3) for a 1-bit plane: thresholds 8, 24 .. 248 over the 4x4 cell.
// The stateless stand-in for Atkinson1BitDitherer where a decode has no raster-order band for it. The 4-level
// Bayer below is not one: the B/W plane draws levels 1 and 2 black, so a mid-grey came out mostly black.
inline uint8_t applyBayerDither1Bit(uint8_t gray, int x, int y) {
  return gray >= bayer4x4[y & 3][x & 3] * 16 + 8 ? 3 : 0;
}

// Apply Bayer dithering and quantize to 4 levels (0-3): quantizeGray4Level(clamp(gray + (bayer - 8) * 5)).
// Stateless - works correctly with any pixel processing order
inline uint8_t applyBayerDither4Level(uint8_t gray, int x, int y) {
  return bayer4_detail::kTables.level[gray + bayer4_detail::kTables.offset[y & 3][x & 3]];
}

// The gray a very light one is diffused as where the 1-bit rendition is all of the picture. Atkinson passes on 6/8 of
// an error, so a flat 224 or lighter never collects a dot, and the pale parts of a drawing were gone (the beams of a
// lighthouse, 225). 212..229 are drawn together onto 212..220, whose dots do collect: sparse ones, 4 to 14 %. The ends
// were chosen by eye: from 230 on a gray is taken for paper, where a scan would get dots around its letters,
// and below 212 nothing was missing.
namespace light_gray {
constexpr uint8_t kFrom = 212;
constexpr uint8_t kPaper = 230;
constexpr uint8_t kLightest = 220;  // what 229 becomes

constexpr uint8_t shown(const uint8_t gray) {
  if (gray < kFrom || gray >= kPaper) return gray;
  constexpr int kSpan = kPaper - 1 - kFrom;
  return static_cast<uint8_t>(kFrom + ((gray - kFrom) * (kLightest - kFrom) + kSpan / 2) / kSpan);
}
static_assert(shown(211) == 211 && shown(212) == 212 && shown(225) == 218 && shown(229) == 220 && shown(230) == 230);
}  // namespace light_gray

// One pixel of a 1-bit rendition (level 0 or 3), diffused by an Atkinson1BitDitherer. OneBitRule::UnderGrays: the
// 4-level dither above is drawn over it, which lifts levels 1 and 2 and leaves levels 0 and 3 to this one. So where
// that dither says black or white, this one does too: two dithers of one picture disagree there on up to 5 % of the
// pixels of a light or a dark gray, black dots in the one and white dots in the other. OneBitRule::BlackAndWhite takes
// them over as well, and shows a very light gray (light_gray).
template <typename OneBitDitherer>
inline uint8_t dither1Bit(OneBitDitherer& ditherer, const OneBitRule rule, uint8_t gray, int localX, int outX,
                          int outY) {
  // The 4-level dither is asked with the gray of the picture, so that its blacks and whites are the same.
  const uint8_t shown = rule == OneBitRule::BlackAndWhite ? light_gray::shown(gray) : gray;
  if (rule != OneBitRule::Itself) {
    const uint8_t level = applyBayerDither4Level(gray, outX, outY);
    if (level == 0 || level == 3) {
      ditherer.placePixel(shown, localX, level == 3 ? 1 : 0);
      return level;
    }
  }
  return ditherer.processPixel(shown, localX) ? 3 : 0;
}

#ifdef ENABLE_IMAGE_DITHERING_EXTENSION
class DiffusedBayerDitherer {
 public:
  explicit DiffusedBayerDitherer(int width) : width(width) {
    const size_t stride = static_cast<size_t>(width + 2);
    errorRows = new (std::nothrow) int16_t[stride * 2]();
    if (errorRows) {
      errorCurRow = errorRows;
      errorNextRow = errorRows + stride;
    }
  }

  ~DiffusedBayerDitherer() { delete[] errorRows; }

  DiffusedBayerDitherer(const DiffusedBayerDitherer&) = delete;
  DiffusedBayerDitherer& operator=(const DiffusedBayerDitherer&) = delete;

  uint8_t processPixel(int gray, int x, int screenX, int screenY) {
    int adjusted = gray + (errorRows ? errorCurRow[x + 1] : 0);
    if (adjusted < 0) adjusted = 0;
    if (adjusted > 255) adjusted = 255;

    int thresholdAdjusted = adjusted + (bayer4x4[screenY & 3][screenX & 3] - 8) * 5;
    if (thresholdAdjusted < 0) thresholdAdjusted = 0;
    if (thresholdAdjusted > 255) thresholdAdjusted = 255;

    uint8_t quantized = quantizeGray4Level((uint8_t)thresholdAdjusted);
    if (!errorRows) return quantized;
    int quantizedValue = quantized * 85;
    int error = adjusted - quantizedValue;

    errorCurRow[x + 2] += (error * 7) / 16;
    errorNextRow[x] += (error * 3) / 16;
    errorNextRow[x + 1] += (error * 5) / 16;
    errorNextRow[x + 2] += error / 16;

    return quantized;
  }

  void nextRow() {
    if (!errorRows) return;
    int16_t* tmp = errorCurRow;
    errorCurRow = errorNextRow;
    errorNextRow = tmp;
    memset(errorNextRow, 0, (width + 2) * sizeof(int16_t));
  }

  void reset() {
    if (!errorRows) return;
    memset(errorCurRow, 0, (width + 2) * sizeof(int16_t));
    memset(errorNextRow, 0, (width + 2) * sizeof(int16_t));
  }

 private:
  int width;
  int16_t* errorRows{nullptr};
  int16_t* errorCurRow{nullptr};
  int16_t* errorNextRow{nullptr};
};
#endif
