// The rasterizer's CFF loader: Rasterizer::walkCff, in a translation unit of its own so that neither loader shapes the
// other's stack frames (TtfRasterizer.h).
#include <cstdint>

#include "TtfCff.h"
#include "TtfCffCharString.h"
#include "TtfFixed.h"
#include "TtfGrays.h"
#include "TtfOutlineStream.h"
#include "TtfRasterizer.h"

namespace ttf {

namespace {

bool fitsInt32(const int64_t value) { return value >= INT32_MIN && value <= INT32_MAX; }
bool inRange(const int64_t value) { return value >= -kMaxCoord && value <= kMaxCoord; }

// `scale` for a font DICT whose units per em are not the Top DICT's. False past 32 bits.
bool dictScale(const CffGlyphSource& source, int32_t* scale) {
  if (source.scaleNum == source.scaleDen) return true;
  const int64_t scaled =
      mulDivWide(*scale, static_cast<int32_t>(source.scaleNum), static_cast<int32_t>(source.scaleDen));
  if (!fitsInt32(scaled)) return false;
  *scale = static_cast<int32_t>(scaled);
  return true;
}

// An outline point in font units by the font's matrix and offset, then scaled to 26.6. False past the coordinate range.
bool placeCffPoint(const CffMatrix& matrix, const int32_t scale, const int32_t px, const int32_t py, int32_t* outX,
                   int32_t* outY) {
  int64_t x = px;
  int64_t y = py;
  if (!matrix.identity()) {
    x = mulFixWide(px, matrix.xx) + mulFixWide(py, matrix.xy);
    y = mulFixWide(px, matrix.yx) + mulFixWide(py, matrix.yy);
  }
  x += matrix.dx;
  y += matrix.dy;
  if (!fitsInt32(x) || !fitsInt32(y)) return false;
  x = mulFixWide(static_cast<int32_t>(x), scale);
  y = mulFixWide(static_cast<int32_t>(y), scale);
  if (!inRange(x) || !inRange(y)) return false;
  *outX = static_cast<int32_t>(x);
  *outY = static_cast<int32_t>(y);
  return true;
}

// runCharString's points on their way from font units to 26.6.
class ScaleSink final : public PointSink {
 public:
  ScaleSink(const CffMatrix& matrix, const int32_t scale, PointSink& next)
      : matrix_(matrix),
        scale_(scale),
        near_(matrix.identity() && matrix.dx == 0 && matrix.dy == 0 ? NearPoints(scale, 0, 0) : NearPoints::none()),
        next_(next) {}

  bool point(const int32_t px, const int32_t py, const uint8_t tag) override {
    int32_t x = 0;
    int32_t y = 0;
    if (!near_.place(px, py, &x, &y) && !placeCffPoint(matrix_, scale_, px, py, &x, &y)) {
      outOfRange = true;
      return false;
    }
    return next_.point(x, y, tag);
  }
  bool endContour() override { return next_.endContour(); }

  bool outOfRange = false;

 private:
  const CffMatrix& matrix_;
  const int32_t scale_;
  const NearPoints near_;
  PointSink& next_;
};

}  // namespace

// A CFF glyph as cff_slot_load leaves it unhinted (FT/cff/cffgload.c:420-460, 682-731), a point at a time: the
// charstring run in font units; the font matrix applied when it is not identity (FT_Outline_Transform, each point by
// FT_Vector_Transform); the font offset added (FT_Outline_Translate); then each point scaled to 26.6 with FT_MulFix,
// by the source's scale times the Top DICT's units per em over the font DICT's when they differ (FT_MulDiv). The
// charstring draws from the glyph's origin, so there is no left side bearing shift.
Status Rasterizer::walkCff(const OutlineSource& source, void* decoder, PointSink& sink) const {
  int32_t scale = source.scale;
  if (!dictScale(source.cff, &scale)) return Status::Unsupported;
  ScaleSink scaled(source.cff.matrix, scale, sink);
  CffOutline outline{scaled};
  const Status status =
      runCharString(*source.bytes, *source.face, source.cff, static_cast<CffDecoder*>(decoder), &outline);
  return status == Status::Ok && scaled.outOfRange ? Status::Unsupported : status;
}

}  // namespace ttf
