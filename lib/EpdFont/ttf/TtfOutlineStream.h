#pragma once

#include <cstdint>

#include "TtfCffCharString.h"
#include "TtfEmbolden.h"
#include "TtfKnotMap.h"
#include "TtfRasterizer.h"

// An outline as a stream of points: how each step of the engine takes it, whether the points come from the records of a
// held outline (TtfPackedOutline.h) or, for one with more points than the block holds (Rasterizer, "An outline of any
// size"), from the font's own data, run through once more for each pass, with the steps taken so far (bold, the stem
// fitter's maps, the slant) applied on the way. Never include this from a header (TtfGrays.h).
namespace ttf {

/// Takes an outline's points in order, contour by contour. False ends the pass: the sink knows why.
class PointSink {
 public:
  /// `tag` is the point's FT_CURVE_TAG.
  virtual bool point(int32_t x, int32_t y, uint8_t tag) = 0;
  /// The contour's last point was the one before.
  virtual bool endContour() = 0;

 protected:
  ~PointSink() = default;
};

/// Where an outline comes from. The caller's `bytes` and `face` outlive the glyph's rasterize() (Rasterizer::load()).
struct OutlineSource {
  FontBytes* bytes;
  const Face* face;
  CffGlyphSource cff;  ///< a CFF glyph's charstring and how its font places it
  int32_t scale;       ///< 26.6 per font unit
  uint16_t glyph;
};

/// Per contour, its last point that is not where its first one is: the edge into the first point comes from there.
struct Closing {
  static constexpr int32_t kNone = INT32_MIN;
  int32_t x;  ///< kNone: every point of the contour is in one place, and bold leaves it
  int32_t y;
};

/// What a streamed outline keeps between passes, at the block's end, beside its box and orientation (Rasterizer). The
/// CFF interpreter's state follows it: a pass runs while ftgrays fills the cells, which take the rest.
struct StreamState {
  /// The steps in the order the engine takes them. Each is taken once at most, and none after a later one.
  enum class Stage : uint8_t { Loaded, Bold, Fitted, Slanted };
  static constexpr uint32_t kClosings = 32;  ///< contours a pass of an emboldened outline draws; more take more passes
  static constexpr uint32_t kNoClosings = UINT32_MAX;

  OutlineSource source;
  int32_t originX;  ///< added to every x: the left side bearing's phantom point moves to the origin

  Stage stage;
  bool bold;
  bool slant;
  Orientation boldOrientation;  ///< the outline's as the emboldening read it
  uint8_t knots[2];             ///< per axis; 0: the axis is not fitted
  Strength strength;            ///< halved, as emboldenShift() takes it
  int32_t lift;                 ///< a mark that moves with its script's top line (design 2.13)

  uint32_t closingsFrom;  ///< the first contour `closings` holds; kNoClosings: none yet
  uint32_t contours;      ///< counted with them
  Closing closings[kClosings];

  Knot knot[2][kMaxKnots];
};

constexpr uint32_t kStreamStateBytes = (sizeof(StreamState) + 7) & ~uint32_t{7};
constexpr uint32_t kMinCellPoolBytes = 2048;  ///< ftgrays' least

/// Points in font units that are only scaled and moved, and whose product with the scale fits 32 bits: nearly all.
/// Each coordinate is mulFix()'s in five instructions instead of nineteen on the C3, with no range left to check.
class NearPoints {
 public:
  NearPoints(const int32_t scale, const int32_t moveX, const int32_t moveY)
      : scale_(scale), moveX_(moveX), moveY_(moveY) {
    if (scale <= 0) return;
    constexpr int32_t kMostUnits = 1 << 20;
    const int32_t units = (INT32_MAX - 0x8000) / scale;
    most_ = units < kMostUnits ? units : kMostUnits;
    span_ = 2 * static_cast<uint32_t>(most_);
  }
  static NearPoints none() { return {0, 0, 0}; }

  /// False for a point that is none of them.
  [[gnu::always_inline]] bool place(const int32_t x, const int32_t y, int32_t* px, int32_t* py) const {
    if (!near(x) || !near(y)) return false;
    *px = scaled(x) + moveX_;
    *py = scaled(y) + moveY_;
    return true;
  }

 private:
  [[gnu::always_inline]] bool near(const int32_t units) const {
    return static_cast<uint32_t>(units) + static_cast<uint32_t>(most_) < span_;
  }
  [[gnu::always_inline]] int32_t scaled(const int32_t units) const {
    const int32_t product = units * scale_;
    return (product + 0x8000 - (product < 0 ? 1 : 0)) >> 16;
  }

  int32_t scale_;
  int32_t moveX_;
  int32_t moveY_;
  int32_t most_ = 0;
  uint32_t span_ = 0;  // 0: none is near
};

}  // namespace ttf
