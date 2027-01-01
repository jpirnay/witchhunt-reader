#pragma once

#include <cstdint>

#include "TtfFixed.h"
#include "TtfGrays.h"

// FT_Outline_EmboldenXY's arithmetic for one point (ftoutln.c), for the two that walk an outline with it: emboldenXY()
// over the scratch arrays, and the stream (TtfOutlineStream.cpp). Never include this from a header (TtfGrays.h).
namespace ttf {

enum class Orientation : uint8_t { TrueType, PostScript, None };

/// FT_Vector_NormLen: `v` scaled to unit length (16.16), and its length returned; 0 only for a vector of no length.
uint32_t normLen(FT_Vector* v);

/// How far a point moves, besides the half strength every point gets: outwards along the bisector of its two edges
/// (`in` and `out`, normalised, of lengths `lIn` and `lOut`), less where the edges are short or the turn is sharp.
/// `xstrength` and `ystrength` are half the strength, as FT_Outline_EmboldenXY has them after halving.
[[gnu::always_inline]] inline FT_Vector emboldenShift(const FT_Vector& in, const int32_t lIn, const FT_Vector& out,
                                                      const int32_t lOut, const Orientation orient,
                                                      const int32_t xstrength, const int32_t ystrength) {
  FT_Vector shift{0, 0};
  const auto ix = static_cast<int32_t>(in.x);
  const auto iy = static_cast<int32_t>(in.y);
  const auto ox = static_cast<int32_t>(out.x);
  const auto oy = static_cast<int32_t>(out.y);
  int32_t d = mulFix(ix, ox) + mulFix(iy, oy);
  if (d > -0xF000) {  // a turn of less than about 160 degrees
    d += 0x10000;
    // Along the lateral bisector, in the outline's orientation.
    int32_t sx = iy + oy;
    int32_t sy = ix + ox;
    if (orient == Orientation::TrueType) {
      sx = -sx;
    } else {
      sy = -sy;
    }
    // Limited, so collapsing segments are handled.
    int32_t q = mulFix(ox, iy) - mulFix(oy, ix);
    if (orient == Orientation::TrueType) q = -q;
    const int32_t l = lIn < lOut ? lIn : lOut;
    const int32_t most = mulFix(l, d);
    shift.x = mulFix(xstrength, q) <= most ? mulDiv(sx, xstrength, d) : mulDiv(sx, l, q);
    // No strength, no shift (d > 0): the engine's bold has none down (emboldenStrength()).
    if (ystrength != 0) shift.y = mulFix(ystrength, q) <= most ? mulDiv(sy, ystrength, d) : mulDiv(sy, l, q);
  }
  return shift;
}

}  // namespace ttf
