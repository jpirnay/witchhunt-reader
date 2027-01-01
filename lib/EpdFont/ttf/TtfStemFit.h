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
/// 2: the shaped scripts (design 2.13). 3: the x-height row stays in the flat letters' reach (2.12).
constexpr uint8_t kStemFitVersion = 3;

/// No fitting above 48 px per em (26.6): there unhinted text measured level with fitted.
constexpr uint32_t kStemFitMaxPpem26_6 = 3072;

/// The fitter's tables, at the start of the scratch block's work region (no outline record reaches its first
/// kMinCellPoolBytes): 96 segments, their partners and 48 stems per axis; then the crowding bounds, then 98 knots,
/// where the segments were.
constexpr uint32_t kStemFitScratchBytes = 1840;

/// Whose rules fit a glyph (design 2.13). Default: the Latin and CJK rules of 2.12, from 'o' and OS/2. The shaped
/// scripts take their standard widths and top line from their own characters, as FreeType's autofit does. Shaped: a
/// glyph of a shaped run, which reaches the font by glyph ID: the face's one shaped script fits it. Unfitted: a shaped
/// script without rules yet (Gurmukhi to Sinhala), drawn as it is.
enum class FitScript : uint8_t { Default, Devanagari, Bengali, Arabic, Myanmar, Shaped, Unfitted };

/// The script a code point's glyph is fitted by: its Unicode block's, else Default. Not for glyph keys (Shaped).
FitScript fitScriptOf(uint32_t codepoint);

/// What the fitter reads besides the glyph, per face, size and strength (design 2.12, 2.13): measured once. 26.6, in 16
/// bits: at the sizes fitted, a line past 512 px would take an x-height of ten em.
struct StemFitReferences {
  int16_t stdWidth[2] = {0, 0};  ///< x, y: the strongest stem of 'o' (a script's own characters); 0 when none
  int16_t xHeight = 0;           ///< the x-height line, above the baseline; a shaped script's top line
  int16_t xHeightRow = 0;        ///< the row a stem's top edge near that line goes to
  int16_t capHeight = 0;
  int16_t capRow = 0;
  bool hasXHeight = false;  ///< OS/2 gives an x-height, or the script has a top line
  bool hasCapHeight = false;
  bool marksFollow = false;  ///< a glyph wholly above the top line moves with it, and is not fitted (2.13)
  bool fits = true;          ///< false: no rules for the glyphs (a script without them, a face of none or several)
};

/// The lines at `ppem26_6` (at most kStemFitMaxPpem26_6), from the face's OS/2 values; no standard widths yet, and the
/// x-height row from the line itself until Rasterizer::measureStemFit() reads 'o'. `rise` (26.6): how much higher the
/// glyphs' tops lie than the face has them, the strength down the page they are drawn at (Strength::y).
StemFitReferences stemFitLines(const Face& face, uint32_t ppem26_6, int32_t rise = 0);

/// The shaped script whose characters the face maps, for its glyphs of shaped runs: Default when it maps none of the
/// fitted scripts' characters, or a shaped script's besides (then those glyphs are not fitted: a glyph ID does not say
/// its script). False on an SD read that failed.
bool shapedScriptOf(FontBytes& bytes, const Face& face, FitScript* script);

}  // namespace ttf
