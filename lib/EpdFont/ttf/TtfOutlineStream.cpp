#include "TtfOutlineStream.h"

#include <new>

#include "TtfFixed.h"
#include "TtfGrays.h"

// Every sink and stage here is a few words on the stack with nothing to destroy: ftgrays leaves a pass with longjmp()
// when its cells run out, and starts another for half the band.
namespace ttf {

namespace {

bool inRange(const int64_t value) { return value >= -kMaxCoord && value <= kMaxCoord; }

// The control box, and the sum whose sign is the outline's orientation (FT_Outline_Get_Orientation()).
class MeasureSink final : public PointSink {
 public:
  MeasureSink(const int xshift, const int yshift) : xshift_(xshift), yshift_(yshift) {}

  bool point(const int32_t x, const int32_t y, uint8_t) override {
    if (points == 0) {
      xMin = xMax = x;
      yMin = yMax = y;
    }
    ++points;
    xMin = x < xMin ? x : xMin;
    xMax = x > xMax ? x : xMax;
    yMin = y < yMin ? y : yMin;
    yMax = y > yMax ? y : yMax;
    const int32_t sx = x >> xshift_;
    const int32_t sy = y >> yshift_;
    if (!open_) {
      open_ = true;
      firstX_ = sx;
      firstY_ = sy;
    } else {
      edge(sx, sy);
    }
    lastX_ = sx;
    lastY_ = sy;
    return true;
  }
  bool endContour() override {
    edge(firstX_, firstY_);
    open_ = false;
    return true;
  }

  uint32_t points = 0;
  int32_t xMin = 0;
  int32_t yMin = 0;
  int32_t xMax = 0;
  int32_t yMax = 0;
  int64_t area = 0;

 private:
  void edge(const int32_t x, const int32_t y) { area += static_cast<int64_t>(y - lastY_) * (x + lastX_); }

  const int xshift_;
  const int yshift_;
  bool open_ = false;
  int32_t firstX_ = 0;
  int32_t firstY_ = 0;
  int32_t lastX_ = 0;
  int32_t lastY_ = 0;
};

// Per contour from `from` on, the last point that is not where the first is, as many as the state holds.
class ClosingSink final : public PointSink {
 public:
  ClosingSink(StreamState& state, const uint32_t from) : state_(state), from_(from) {}

  bool point(const int32_t x, const int32_t y, uint8_t) override {
    if (!open_) {
      open_ = true;
      firstX_ = x;
      firstY_ = y;
      closing_ = {StreamState::kNone, 0};
    } else if (x != firstX_ || y != firstY_) {
      closing_ = {x, y};
    }
    return true;
  }
  bool endContour() override {
    if (contours - from_ < StreamState::kClosings) state_.closings[contours - from_] = closing_;
    ++contours;
    open_ = false;
    return true;
  }

  uint32_t contours = 0;

 private:
  StreamState& state_;
  const uint32_t from_;
  bool open_ = false;
  int32_t firstX_ = 0;
  int32_t firstY_ = 0;
  StreamState::Closing closing_{};
};

// Synthetic bold: emboldenXY() a contour at a time, of which it holds two places. A point moves by the edges on either
// side of it, and points in one place move as one (FreeType passes over an edge of no length): `here_` is such a place,
// given on once the next one is known. Its points are counted, not held: two control points in one place on either side
// of an on-curve point there draw what any number of them draw, and so do the on-curve points themselves.
class BoldSink final : public PointSink {
 public:
  BoldSink(const StreamState& state, const uint32_t from, PointSink& next) : state_(state), from_(from), next_(next) {}

  bool point(const int32_t x, const int32_t y, const uint8_t tag) override {
    if (contour_ < from_) return true;
    if (contour_ - from_ >= StreamState::kClosings) return false;  // the next pass's
    if (!open_) {
      open_ = true;
      const StreamState::Closing& closing = state_.closings[contour_ - from_];
      single_ = closing.x == StreamState::kNone;
      firstX_ = x;
      firstY_ = y;
      haveSecond_ = false;
      here_ = {x, y};
      if (!single_) {
        in_ = {x - closing.x, y - closing.y};
        lIn_ = static_cast<int32_t>(normLen(&in_));
      }
    } else if (x != here_.x || y != here_.y) {
      if (!haveSecond_) {
        haveSecond_ = true;
        secondX_ = x;
        secondY_ = y;
      }
      if (!leaveFor(x, y)) return false;
    }
    add(tag);
    return true;
  }
  bool endContour() override {
    const uint32_t contour = contour_++;
    if (contour < from_) return true;
    open_ = false;
    bool going = false;
    if (single_) {
      going = give(0, 0);
    } else if (here_.x == firstX_ && here_.y == firstY_) {  // back in the first place, which goes on to the second
      going = leaveFor(secondX_, secondY_);
    } else {
      going = leaveFor(firstX_, firstY_);
    }
    return going && next_.endContour();
  }

 private:
  void add(const uint8_t tag) {
    if (tag == FT_CURVE_TAG_ON) {
      on_ = true;
      after_ = 0;
      return;
    }
    controlTag_ = tag;
    uint8_t& count = on_ ? after_ : before_;
    if (count < 2) ++count;
  }
  // The next place is at (x, y): gives this one on, moved, and begins that.
  bool leaveFor(const int32_t x, const int32_t y) {
    FT_Vector out{x - here_.x, y - here_.y};
    const auto lOut = static_cast<int32_t>(normLen(&out));
    const FT_Vector shift =
        emboldenShift(in_, lIn_, out, lOut, state_.boldOrientation, state_.strength.x, state_.strength.y);
    const bool going =
        give(state_.strength.x + static_cast<int32_t>(shift.x), state_.strength.y + static_cast<int32_t>(shift.y));
    here_ = {x, y};
    in_ = out;
    lIn_ = lOut;
    return going;
  }
  bool give(const int32_t dx, const int32_t dy) {
    const int32_t x = static_cast<int32_t>(here_.x) + dx;
    const int32_t y = static_cast<int32_t>(here_.y) + dy;
    bool going = true;
    for (; going && before_ > 0; --before_) going = next_.point(x, y, controlTag_);
    if (going && on_) going = next_.point(x, y, FT_CURVE_TAG_ON);
    for (; going && after_ > 0; --after_) going = next_.point(x, y, controlTag_);
    before_ = after_ = 0;
    on_ = false;
    return going;
  }

  const StreamState& state_;
  const uint32_t from_;
  PointSink& next_;
  uint32_t contour_ = 0;
  bool open_ = false;
  bool single_ = false;
  bool haveSecond_ = false;
  int32_t firstX_ = 0;
  int32_t firstY_ = 0;
  int32_t secondX_ = 0;
  int32_t secondY_ = 0;
  // The place held back: where, the edge into it, and its points.
  FT_Vector here_{0, 0};
  FT_Vector in_{0, 0};
  int32_t lIn_ = 0;
  uint8_t before_ = 0;  // control points before its on-curve point, or all when it has none
  uint8_t after_ = 0;   // ... and after it
  bool on_ = false;
  uint8_t controlTag_ = FT_CURVE_TAG_CONIC;
};

// The steps that move each point on its own, in the engine's order, and then the move to the bitmap box's corner.
class StepSink final : public PointSink {
 public:
  StepSink(StreamState& state, const int32_t left, const int32_t bottom, PointSink& next)
      : state_(state),
        dx_(-left * 64),
        dy_(-bottom * 64),
        next_(next),
        mapX_(state.knot[0], state.knots[0] != 0 ? state.knots[0] : 1, state.reciprocal[0]),
        mapY_(state.knot[1], state.knots[1] != 0 ? state.knots[1] : 1, state.reciprocal[1]) {}

  bool point(int32_t x, int32_t y, const uint8_t tag) override {
    if (state_.knots[0] != 0) x = mapX_(x);
    if (state_.knots[1] != 0) y = mapY_(y);
    y += state_.lift;
    if (state_.slant) x += mulFix(y, kSlant);
    return next_.point(x + dx_, y + dy_, tag);
  }
  bool endContour() override { return next_.endContour(); }

 private:
  const StreamState& state_;
  const int32_t dx_;
  const int32_t dy_;
  PointSink& next_;
  KnotMap mapX_;
  KnotMap mapY_;
};

// FT_Outline_Decompose() for points that come one by one: the same lines and arcs. A contour that begins with a conic
// control point begins with the arc after it, and ends with that point's, where FreeType takes the last point first:
// the arcs are the same, and ftgrays adds their areas up in any order.
class DecomposeSink final : public PointSink {
 public:
  DecomposeSink(const FT_Outline_Funcs& funcs, void* raster) : funcs_(funcs), raster_(raster) {}

  bool point(const int32_t px, const int32_t py, const uint8_t tag) override {
    const FT_Vector p{px, py};
    if (begun_) return next(p, tag);
    if (tag == FT_CURVE_TAG_CUBIC) return fail();
    if (!heldFirst_ && tag == FT_CURVE_TAG_CONIC) {
      heldFirst_ = true;
      first_ = p;
      return true;
    }
    begun_ = true;
    if (tag == FT_CURVE_TAG_ON) {
      start_ = p;
    } else {  // two control points: the curve passes midway
      start_ = middle(first_, p);
      control_[0] = p;
      controls_ = 1;
      cubic_ = false;
    }
    return went(funcs_.move_to(&start_, raster_));
  }
  bool endContour() override {
    bool going = true;
    if (begun_) {  // else one control point, which draws nothing
      if (heldFirst_) going = next(first_, FT_CURVE_TAG_CONIC);
      if (going) going = controls_ == 1 && cubic_ ? fail() : lineOrArc(start_);
    }
    begun_ = heldFirst_ = false;
    controls_ = 0;
    return going;
  }

  int error = 0;

 private:
  static FT_Vector middle(const FT_Vector& a, const FT_Vector& b) { return {(a.x + b.x) / 2, (a.y + b.y) / 2}; }

  bool went(const int result) {
    error = result;
    return result == 0;
  }
  bool fail() { return went(-1); }  // Smooth_Err_Invalid_Outline

  bool next(const FT_Vector& p, const uint8_t tag) {
    if (tag == FT_CURVE_TAG_ON) return controls_ == 1 && cubic_ ? fail() : lineOrArc(p);
    const bool cubic = tag == FT_CURVE_TAG_CUBIC;
    if (controls_ > 0 && cubic != cubic_) return fail();
    cubic_ = cubic;
    if (cubic) {
      if (controls_ == 2) return fail();
      control_[controls_++] = p;
      return true;
    }
    bool going = true;
    if (controls_ == 1) {
      const FT_Vector to = middle(control_[0], p);
      going = went(funcs_.conic_to(&control_[0], &to, raster_));
    }
    control_[0] = p;
    controls_ = 1;
    return going;
  }
  // To the on-curve point `to`, by the control points since the last one.
  bool lineOrArc(const FT_Vector& to) {
    const uint8_t controls = controls_;
    controls_ = 0;
    if (controls == 0) return went(funcs_.line_to(&to, raster_));
    if (controls == 1) return went(funcs_.conic_to(&control_[0], &to, raster_));
    return went(funcs_.cubic_to(&control_[0], &control_[1], &to, raster_));
  }

  const FT_Outline_Funcs& funcs_;
  void* const raster_;
  bool begun_ = false;
  bool heldFirst_ = false;
  bool cubic_ = false;
  uint8_t controls_ = 0;
  FT_Vector first_{0, 0};
  FT_Vector start_{0, 0};
  FT_Vector control_[2] = {};
};

// What ftgrays is given to walk in place of an outline, once for each band.
struct Walk {
  const Rasterizer* rasterizer;
  Status (*replay)(const Rasterizer& rasterizer, PointSink& sink);
  Status status;
};

int walkOutline(void* source, const FT_Outline_Funcs* funcs, void* raster) {
  auto* const walk = static_cast<Walk*>(source);
  DecomposeSink sink(*funcs, raster);
  walk->status = walk->replay(*walk->rasterizer, sink);
  return walk->status == Status::Ok ? sink.error : -1;
}

}  // namespace

StreamState& Rasterizer::stream() const { return *reinterpret_cast<StreamState*>(block_ + streamOffset_); }

Status Rasterizer::walkSource(PointSink& sink, int32_t* pp1x) const {
  const StreamState& state = stream();
  state.bytes->clearErrors();
  Status status = state.face->outlines == Face::Outlines::Cff ? walkCff(sink) : walkTrueType(sink, pp1x);
  if (state.bytes->ioError()) status = Status::Transient;
  if (status == Status::Ok && state.bytes->outOfRange()) status = Status::Malformed;
  return status;
}

Status Rasterizer::replay(PointSink& sink, const bool boxed) const {
  StreamState& state = stream();
  StepSink steps(state, boxed ? left_ : 0, boxed ? bottom_ : 0, sink);
  int32_t pp1x = 0;  // in originX since the first pass
  if (!state.bold) return walkSource(steps, &pp1x);
  for (uint32_t from = 0;; from += StreamState::kClosings) {
    if (state.closingsFrom != from) {
      state.closingsFrom = StreamState::kNoClosings;
      ClosingSink closings(state, from);
      const Status status = walkSource(closings, &pp1x);
      if (status != Status::Ok) return status;
      state.contours = closings.contours;
      state.closingsFrom = from;
    }
    BoldSink bold(state, from, steps);
    const Status status = walkSource(bold, &pp1x);
    if (status != Status::Ok || state.contours - from <= StreamState::kClosings) return status;
  }
}

// The box and the orientation of the outline as its steps now leave it, and how many points it has (at least; 0 is
// none). `pp1x`: the first pass, which says how far the outline moves to its origin.
Status Rasterizer::measureStream(uint32_t* points, int32_t* pp1x) {
  StreamState& state = stream();
  MeasureSink sink(0, 0);
  const Status status = pp1x ? walkSource(sink, pp1x) : replay(sink, false);
  if (status != Status::Ok) return status;
  *points = sink.points;
  if (pp1x) {
    state.originX = -*pp1x;
    const int64_t xMin = int64_t{sink.xMin} + state.originX;
    const int64_t xMax = int64_t{sink.xMax} + state.originX;
    if (!inRange(xMin) || !inRange(xMax)) return Status::Unsupported;
    sink.xMin = static_cast<int32_t>(xMin);
    sink.xMax = static_cast<int32_t>(xMax);
  }
  state.xMin = sink.xMin;
  state.yMin = sink.yMin;
  state.xMax = sink.xMax;
  state.yMax = sink.yMax;
  state.orientation = Orientation::None;
  if (sink.points == 0 || state.xMin == state.xMax || state.yMin == state.yMax) return Status::Ok;
  if (state.xMin < -kMaxCoord || state.yMin < -kMaxCoord || state.xMax > kMaxCoord || state.yMax > kMaxCoord) {
    return Status::Ok;
  }
  // FreeType scales the coordinates to 14 bits before it sums. None need it in a glyph that fits its bitmap and lies
  // near its origin, and there the sum is taken with the box; it does not change with the move to the origin.
  const auto bitsPast14 = [](const int32_t a, const int32_t b) {
    const auto magnitude = [](const int32_t v) { return static_cast<uint32_t>(v < 0 ? -v : v); };
    const int shift = 31 - __builtin_clz(magnitude(a) | magnitude(b)) - 14;
    return shift > 0 ? shift : 0;
  };
  const int xshift = bitsPast14(state.xMin, state.xMax);
  const int yshift = bitsPast14(state.yMax - state.yMin, 0);
  int64_t area = sink.area;
  if (xshift > 0 || yshift > 0) {
    MeasureSink scaled(xshift, yshift);
    const Status again = replay(scaled, false);
    if (again != Status::Ok) return again;
    area = scaled.area;
  }
  state.orientation = area > 0 ? Orientation::PostScript : area < 0 ? Orientation::TrueType : Orientation::None;
  return Status::Ok;
}

Status Rasterizer::beginStream(FontBytes& bytes, const Face& face, const uint16_t glyph, const int32_t scale) {
  StreamState& state = *new (block_ + streamOffset_) StreamState();
  state.bytes = &bytes;
  state.face = &face;
  state.glyph = glyph;
  state.scale = scale;
  state.closingsFrom = StreamState::kNoClosings;
  Status status = Status::Ok;
  if (face.outlines == Face::Outlines::Cff) status = cffGlyphSource(bytes, face, glyph, &state.cff, &cffSources_);
  if (status != Status::Ok) return status;
  uint32_t points = 0;
  int32_t pp1x = 0;
  status = measureStream(&points, &pp1x);
  if (status != Status::Ok) return status;
  streamed_ = true;
  numPoints_ = points > 0 ? 1 : 0;  // read only as "has an outline": the arrays hold none of it
  return Status::Ok;
}

Status Rasterizer::emboldenStream(const Strength& strength) {
  StreamState& state = stream();
  if (state.stage != StreamState::Stage::Loaded) return Status::Unsupported;
  state.stage = StreamState::Stage::Bold;
  // As emboldenXY(): half the strength, nothing where both halves are none, or where FreeType cannot orient it.
  state.strength = {strength.x / 2, strength.y / 2};
  if (state.orientation == Orientation::None || (state.strength.x == 0 && state.strength.y == 0)) return Status::Ok;
  state.boldOrientation = state.orientation;
  state.bold = true;
  uint32_t points = 0;
  return measureStream(&points, nullptr);
}

Status Rasterizer::slantStream() {
  StreamState& state = stream();
  if (state.stage == StreamState::Stage::Slanted) return Status::Unsupported;
  state.stage = StreamState::Stage::Slanted;
  state.slant = true;
  uint32_t points = 0;
  return measureStream(&points, nullptr);
}

Status Rasterizer::rasterizeStream(uint8_t* dst) const {
  Walk walk{this, [](const Rasterizer& rasterizer, PointSink& sink) { return rasterizer.replay(sink, true); },
            Status::Ok};
  TTF_Grays_Walk grays{walkOutline, &walk};
  const FT_Outline none{};
  const Status drawn = runGrays(dst, none, streamOffset_, &grays);
  return walk.status != Status::Ok ? walk.status : drawn;
}

}  // namespace ttf
