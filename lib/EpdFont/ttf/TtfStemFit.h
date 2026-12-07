#pragma once

#include <cstdint>

#include "TtfFace.h"

/// The stem fitter (docs/design/stem-fitter.md): a cheap grid fit for the outlines the engine draws, in place of
/// FreeType's auto-hinter, which would cost the C3 62 KB of flash. It finds the straight strokes of a glyph, puts their
/// edges on the pixel grid (and the baseline, x-height and cap-height edges on their rows), and moves every point
/// with one monotone piecewise-linear map per axis. Judged in 2-bit AA: a stroke under a pixel stays a clean gray row,
/// a stroke's fraction above a whole pixel a gray column on one side. Integer only, and point for point the
/// reference in tools/stem-fitter/stemfit.py (test/ttf_rasterizer/TtfStemFitTest.cpp).
namespace ttf {

/// Hashed into the glyph store's identity (setIdentity()): bump with every change to what the fitter draws, so
/// installed stores are drawn again. Font IDs, and with them the laid-out sections, stay. 0 turns fitting off.
constexpr uint8_t kStemFitVersion = 1;

/// No fitting above 48 px per em (26.6): there unhinted text measured level with fitted.
constexpr uint32_t kStemFitMaxPpem26_6 = 3072;

/// The fitter's tables, in the scratch block's cell pool (Rasterizer::setPlan() refuses a pool under 2,048 bytes):
/// 96 segments, their partners and 48 stems per axis; then the crowding bounds, then 98 knots, where the segments were.
constexpr uint32_t kStemFitScratchBytes = 1840;

/// What the fitter reads besides the glyph, per face, size and synthetic-bold state (design 2.12): measured once.
/// 26.6, in 16 bits: at the sizes fitted, a line past 512 px would take an x-height of ten em.
struct StemFitReferences {
  int16_t stdWidth[2] = {0, 0};  ///< x, y: the strongest stem of 'o'; 0 when there is none
  int16_t xHeight = 0;           ///< the x-height line, above the baseline
  int16_t xHeightRow = 0;        ///< the row a stem's top edge near that line goes to
  int16_t capHeight = 0;
  int16_t capRow = 0;
  bool hasXHeight = false;  ///< OS/2 gives an x-height
  bool hasCapHeight = false;
};

/// The lines at `ppem26_6` (at most kStemFitMaxPpem26_6), from the face's OS/2 values; no standard widths yet, and the
/// x-height row from the line itself until Rasterizer::measureStemFit() reads 'o'.
StemFitReferences stemFitLines(const Face& face, uint32_t ppem26_6);

}  // namespace ttf
