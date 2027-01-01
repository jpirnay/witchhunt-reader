#pragma once

#include <cstdint>

#include "TtfCffCharString.h"
#include "TtfEmbolden.h"
#include "TtfKnotMap.h"
#include "TtfRasterizer.h"

// Outlines larger than the scratch arrays (Rasterizer, "An outline of any size"): nothing of them is held. Each pass
// over such an outline runs the font's own data through once more, a point at a time, and applies the steps taken so
// far (bold, the stem fitter's maps, the slant) on the way. Never include this from a header (TtfGrays.h).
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

/// What a streamed outline keeps between passes, in the scratch block after the cells: its source, the steps taken so
/// far, and its box. The CFF interpreter's state follows it, for a face with CFF outlines.
struct StreamState {
  /// The steps in the order the engine takes them. Each is taken once at most, and none after a later one.
  enum class Stage : uint8_t { Loaded, Bold, Fitted, Slanted };
  /// Per contour, its last point that is not where its first one is: the edge into the first point comes from there.
  struct Closing {
    int32_t x;  ///< kNone: every point of the contour is in one place, and bold leaves it
    int32_t y;
  };
  static constexpr int32_t kNone = INT32_MIN;
  static constexpr uint32_t kClosings = 64;  ///< contours a pass of an emboldened outline draws; more take more passes
  static constexpr uint32_t kNoClosings = UINT32_MAX;

  // The source. The caller's: both outlive the glyph's rasterize() (Rasterizer::load()).
  FontBytes* bytes;
  const Face* face;
  CffGlyphSource cff;  ///< a CFF glyph's charstring and how its font places it
  int32_t scale;       ///< 26.6 per font unit
  int32_t originX;     ///< added to every x: the left side bearing's phantom point moves to the origin
  uint16_t glyph;

  Stage stage;
  bool bold;
  bool slant;
  Orientation orientation;      ///< the outline's as its steps leave it, before the slant
  Orientation boldOrientation;  ///< ... as the emboldening read it
  uint8_t knots[2];             ///< per axis; 0: the axis is not fitted
  Strength strength;            ///< halved, as emboldenShift() takes it
  int32_t lift;                 ///< a mark that moves with its script's top line (design 2.13)

  int32_t xMin, yMin, xMax, yMax;  ///< the control box at the glyph's origin, as the steps leave it

  uint32_t closingsFrom;  ///< the first contour `closings` holds; kNoClosings: none yet
  uint32_t contours;      ///< counted with them
  Closing closings[kClosings];

  Knot knot[2][kMaxKnots];
  uint32_t reciprocal[2][kMaxKnots];
};

constexpr uint32_t kStreamStateBytes = (sizeof(StreamState) + 7) & ~uint32_t{7};
constexpr uint32_t kMinCellPoolBytes = 2048;  ///< ftgrays' least

/// An outline point (a font's own units) by a CFF font's matrix, offset and `scale`, to 26.6 (TtfCffLoad.cpp). False
/// past the coordinate range.
bool placeCffPoint(const CffMatrix& matrix, int32_t scale, int32_t px, int32_t py, int32_t* x, int32_t* y);

}  // namespace ttf
