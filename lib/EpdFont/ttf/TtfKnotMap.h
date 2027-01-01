#pragma once

#include <cstdint>

// The stem fitter's map (docs/design/stem-fitter.md 2.11), for the two that move points with it: Rasterizer::fit() over
// the scratch arrays, and the stream (TtfOutlineStream.cpp).
namespace ttf {

/// The most knots an axis has: both edges of 48 stems, and the outline's two ends.
constexpr uint8_t kMaxKnots = 2 * 48 + 2;

struct Knot {
  int32_t from;  // origin
  int32_t to;    // fitted
};

// 2.11's map: monotone and piecewise linear through the knots, and beyond the end knots their shift. Points along a
// contour mostly stay in one knot interval or move to the next, so the interval is held until a value leaves it and the
// search steps from there. A value on the interval's upper knot (most, on straight strokes) takes that knot's place;
// elsewhere the division is a multiplication by the interval's reciprocal, corrected to the exact quotient.
class KnotMap {
 public:
  // `reciprocal`: room for `count` entries, written here.
  KnotMap(const Knot* knot, const uint8_t count, uint32_t* reciprocal)
      : knot_(knot),
        reciprocal_(reciprocal),
        firstFrom_(knot[0].from),
        firstShift_(knot[0].to - knot[0].from),
        lastFrom_(knot[count - 1].from),
        lastShift_(knot[count - 1].to - knot[count - 1].from),
        aFrom_(knot[0].from),
        bFrom_(knot[0].from) {
    for (uint8_t k = 1; k < count; ++k) {
      // 2 * den >= 2 when the interval has points: ceil(2^32 / d), or 2^32 / d for a power of two; else unused.
      const uint32_t d = 2 * static_cast<uint32_t>(knot[k].from - knot[k - 1].from);
      reciprocal[k] = d != 0 ? UINT32_MAX / d + 1 : 0;
    }
  }

  [[gnu::always_inline]] int32_t operator()(const int32_t from) {
    if (from <= firstFrom_) return from + firstShift_;
    if (from >= lastFrom_) return from + lastShift_;
    if (from > bFrom_ || from <= aFrom_) {
      // The first knot after the first with from <= its origin; then the one before lies below. Both loops stop: the
      // first knot lies below `from` and the last above it.
      while (upper_->from < from) ++upper_;
      while (upper_[-1].from >= from) --upper_;
      aFrom_ = upper_[-1].from;
      aTo_ = upper_[-1].to;
      bFrom_ = upper_->from;
      bTo_ = upper_->to;
      m_ = reciprocal_[upper_ - knot_];
    }
    if (from == bFrom_) return bTo_;  // the quotient below is bTo - aTo exactly
    // x / d rounded half up, x = 2 * num + den < 2^31 + 2^15 within the 2^15 spans fitAxis() checked. The product's
    // high word is the quotient or one above it (m = ceil(2^32 / d) < 2^32 / d + 1, x < 2^32).
    const uint32_t num = static_cast<uint32_t>(from - aFrom_) * static_cast<uint32_t>(bTo_ - aTo_);
    const uint32_t den = static_cast<uint32_t>(bFrom_ - aFrom_);
    const uint32_t x = 2 * num + den;
    const uint32_t d = 2 * den;
    uint32_t q = static_cast<uint32_t>((static_cast<uint64_t>(x) * m_) >> 32);
    if (q * d > x) --q;
    return aTo_ + static_cast<int32_t>(q);
  }

 private:
  const Knot* knot_;
  const uint32_t* reciprocal_;
  int32_t firstFrom_;
  int32_t firstShift_;
  int32_t lastFrom_;
  int32_t lastShift_;
  const Knot* upper_ = knot_ + 1;  // the interval's upper knot; empty until the first value inside
  int32_t aFrom_;
  int32_t aTo_ = 0;
  int32_t bFrom_;
  int32_t bTo_ = 0;
  uint32_t m_ = 0;
};

}  // namespace ttf
