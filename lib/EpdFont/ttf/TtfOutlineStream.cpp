#include "TtfOutlineStream.h"

#include <cstdint>
#include <new>

#include "TtfFixed.h"
#include "TtfGrays.h"

// Every sink and stage here is a few words on the stack with nothing to destroy: ftgrays leaves a pass with longjmp()
// when its cells run out, and starts another for half the band.
namespace ttf {

namespace {

bool inRange(const int64_t value) { return value >= -kMaxCoord && value <= kMaxCoord; }

}  // namespace

// The control box, and the sum whose sign is the outline's orientation (FT_Outline_Get_Orientation()).
class MeasureSink : public PointSink {
 public:
  bool point(const int32_t x, const int32_t y, uint8_t) override {
    take(x, y);
    return true;
  }
  bool endContour() override {
    close();
    return true;
  }

  bool empty() const { return xMin > xMax; }
  int32_t xMin = INT32_MAX;
  int32_t yMin = INT32_MAX;
  int32_t xMax = INT32_MIN;
  int32_t yMax = INT32_MIN;
  int64_t area = 0;

 protected:
  [[gnu::always_inline]] void take(const int32_t x, const int32_t y) {
    if (x < xMin) xMin = x;
    if (x > xMax) xMax = x;
    if (y < yMin) yMin = y;
    if (y > yMax) yMax = y;
    if (open_) {
      edge(x, y);
    } else {
      open_ = true;
      firstX_ = x;
      firstY_ = y;
    }
    lastX_ = x;
    lastY_ = y;
  }
  void close() {
    edge(firstX_, firstY_);
    open_ = false;
  }

 private:
  [[gnu::always_inline]] void edge(const int32_t x, const int32_t y) {
    area += static_cast<int64_t>(y - lastY_) * (x + lastX_);
  }

  bool open_ = false;
  int32_t firstX_ = 0;
  int32_t firstY_ = 0;
  int32_t lastX_ = 0;
  int32_t lastY_ = 0;
};

namespace {

// Writes the points down as they come, and measures them. Past `most` they are measured only: the glyph is streamed.
class PackSink final : public MeasureSink {
 public:
  PackSink(uint32_t* top, const uint32_t most) : top_(top), end_(top - most), at_(top) {}

  bool point(const int32_t x, const int32_t y, const uint8_t tag) override {
    take(x, y);
    if (at_ == end_) {
      full = true;
    } else {
      *--at_ = PackedOutline::pack(x, y, tag);
    }
    return true;
  }
  bool endContour() override {
    close();
    if (at_ != top_) *at_ |= PackedOutline::kLast;
    return true;
  }

  uint32_t count() const { return static_cast<uint32_t>(top_ - at_); }
  bool full = false;

 private:
  uint32_t* const top_;
  uint32_t* const end_;
  uint32_t* at_;
};

// The points with their coordinates shifted down.
class ShiftSink final : public PointSink {
 public:
  ShiftSink(const int x, const int y, PointSink& next) : x_(x), y_(y), next_(next) {}
  bool point(const int32_t x, const int32_t y, const uint8_t tag) override {
    return next_.point(x >> x_, y >> y_, tag);
  }
  bool endContour() override { return next_.endContour(); }

 private:
  const int x_;
  const int y_;
  PointSink& next_;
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
      closing_ = {Closing::kNone, 0};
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
  Closing closing_{};
};

// Synthetic bold: FT_Outline_EmboldenXY() a contour at a time, of which it holds two places. A point moves by the edges
// on either side of it, and points in one place move as one (FreeType passes over an edge of no length): `here_` is
// such a place, given on once the next one is known. Its points are counted, not held: two control points in one place
// on either side of an on-curve point there draw what any number of them draw, and so do the on-curve points
// themselves.
//
// It gives no point on before it has the next, nor more than it was given, so a held outline is emboldened in place.
class BoldSink final : public PointSink {
 public:
  // `half` the strength, its `kept` too: the outline goes back left by that. `closings`: those of `most` contours from
  // `from` on, which are the ones drawn.
  BoldSink(const Strength& half, const Orientation orientation, const Closing* closings, const uint32_t from,
           const uint32_t most, PointSink& next)
      : half_(half), orientation_(orientation), closings_(closings), from_(from), most_(most), next_(next) {}

  // The next contour's closing, for a caller that gives one at a time.
  void expect(const Closing* closing) {
    closings_ = closing;
    from_ = contour_;
  }

  bool point(const int32_t x, const int32_t y, const uint8_t tag) override {
    if (contour_ < from_) return true;
    if (contour_ - from_ >= most_) return false;  // the next pass's
    if (!open_) {
      open_ = true;
      const Closing& closing = closings_[contour_ - from_];
      single_ = closing.x == Closing::kNone;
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
    const FT_Vector shift = emboldenShift(in_, lIn_, out, lOut, orientation_, half_.x, half_.y);
    const bool going =
        give(half_.x - half_.kept + static_cast<int32_t>(shift.x), half_.y + static_cast<int32_t>(shift.y));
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

  const Strength half_;
  const Orientation orientation_;
  const Closing* closings_;
  uint32_t from_;
  const uint32_t most_;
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
  // `fromX`, `fromY`: the corner, or 0.
  StepSink(const StreamState& state, const int32_t fromX, const int32_t fromY, PointSink& next)
      : state_(state),
        dx_(-fromX),
        dy_(-fromY),
        next_(next),
        mapX_(state.knot[0], state.knots[0] != 0 ? state.knots[0] : 1),
        mapY_(state.knot[1], state.knots[1] != 0 ? state.knots[1] : 1) {}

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

// A point midway between two control points, where the curve passes.
FT_Vector middle(const FT_Vector& a, const FT_Vector& b) { return {(a.x + b.x) / 2, (a.y + b.y) / 2}; }

constexpr int kInvalidOutline = -1;  // Smooth_Err_Invalid_Outline

// FT_Outline_Decompose() over the contours of a held outline, its points counted from (fromX, fromY).
int decompose(const PackedOutline& held, const int32_t fromX, const int32_t fromY, const FT_Outline_Funcs& funcs,
              void* raster) {
  constexpr uint32_t kTag = PackedOutline::kTagMask;
  const PackedOutline::Coordinate x = held.x(fromX);
  const PackedOutline::Coordinate y = held.y(fromY);
  const auto place = [&](const uint32_t record)
                         __attribute__((always_inline)) { return FT_Vector{x.of(record), y.of(record)}; };
  const uint32_t* const end = held.top - held.count;
  for (const uint32_t* at = held.top; at != end;) {
    uint32_t record = at[-1];
    FT_Vector start = place(record);
    const uint32_t* stop = nullptr;  // the contour's last record, when the contour starts there
    if ((record & kTag) == FT_CURVE_TAG_CUBIC) return kInvalidOutline;
    if ((record & kTag) == FT_CURVE_TAG_ON) {
      --at;
    } else {  // from the last point, when that is on the curve, or from midway to it
      const uint32_t* last = at - 1;
      while (!(*last & PackedOutline::kLast)) --last;
      if ((*last & kTag) == FT_CURVE_TAG_ON) {
        start = place(*last);
        stop = last;
      } else {
        start = middle(start, place(*last));
      }
      record = 0;
    }
    int error = funcs.move_to(&start, raster);
    // `record` is the point reached; the next, unless the contour ends with it, follows.
    const auto more = [&]()
                          __attribute__((always_inline)) { return !(record & PackedOutline::kLast) && at - 1 != stop; };
    bool closed = false;
    while (error == 0 && !closed && more()) {
      record = *--at;
      FT_Vector to = place(record);
      if ((record & kTag) == FT_CURVE_TAG_ON) {
        error = funcs.line_to(&to, raster);
        continue;
      }
      FT_Vector control = to;
      if ((record & kTag) == FT_CURVE_TAG_CUBIC) {
        if (!more()) return kInvalidOutline;
        record = *--at;
        if ((record & kTag) != FT_CURVE_TAG_CUBIC) return kInvalidOutline;
        const FT_Vector second = place(record);
        closed = !more();
        if (!closed) to = place(record = *--at);
        error = funcs.cubic_to(&control, &second, closed ? &start : &to, raster);
        continue;
      }
      for (;;) {
        if (!more()) {
          closed = true;
          error = funcs.conic_to(&control, &start, raster);
          break;
        }
        record = *--at;
        to = place(record);
        if ((record & kTag) == FT_CURVE_TAG_ON) {
          error = funcs.conic_to(&control, &to, raster);
          break;
        }
        if ((record & kTag) != FT_CURVE_TAG_CONIC) return kInvalidOutline;
        const FT_Vector between = middle(control, to);
        error = funcs.conic_to(&control, &between, raster);
        if (error != 0) break;
        control = to;
      }
    }
    if (error == 0 && !closed) error = funcs.line_to(&start, raster);
    if (error != 0) return error;
    if (stop) at = stop;
  }
  return 0;
}

// The same for points that come one by one: the same lines and arcs. A contour that begins with a conic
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
  bool went(const int result) {
    error = result;
    return result == 0;
  }
  bool fail() { return went(kInvalidOutline); }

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

// `status`, unless the reads it came from say otherwise.
Status settled(const FontBytes& bytes, const Status status) {
  if (bytes.ioError()) return Status::Transient;
  return status == Status::Ok && bytes.outOfRange() ? Status::Malformed : status;
}

}  // namespace

StreamState& Rasterizer::stream() const { return *reinterpret_cast<StreamState*>(block_ + streamOffset_); }

Status Rasterizer::walkSource(const OutlineSource& source, const int32_t originX, void* decoder, PointSink& sink,
                              int32_t* pp1x) const {
  source.bytes->clearErrors();
  const Status status = source.face->outlines == Face::Outlines::Cff ? walkCff(source, decoder, sink)
                                                                     : walkTrueType(source, originX, sink, pp1x);
  return settled(*source.bytes, status);
}

Status Rasterizer::replay(PointSink& sink, const bool boxed) const {
  const int32_t fromX = left26();
  const int32_t fromY = bottom26();
  if (!streamed_) {
    held_.walk(fromX, fromY, boxed ? 0 : fromX, boxed ? 0 : fromY, sink);
    return Status::Ok;
  }
  StreamState& state = stream();
  void* const decoder = block_ + streamOffset_ + kStreamStateBytes;
  StepSink steps(state, boxed ? fromX : 0, boxed ? fromY : 0, sink);
  int32_t pp1x = 0;  // in originX since the first pass
  if (!state.bold) return walkSource(state.source, state.originX, decoder, steps, &pp1x);
  for (uint32_t from = 0;; from += StreamState::kClosings) {
    if (state.closingsFrom != from) {
      state.closingsFrom = StreamState::kNoClosings;
      ClosingSink closings(state, from);
      const Status status = walkSource(state.source, state.originX, decoder, closings, &pp1x);
      if (status != Status::Ok) return status;
      state.contours = closings.contours;
      state.closingsFrom = from;
    }
    BoldSink bold(state.strength, state.boldOrientation, state.closings, from, StreamState::kClosings, steps);
    const Status status = walkSource(state.source, state.originX, decoder, bold, &pp1x);
    if (status != Status::Ok || state.contours - from <= StreamState::kClosings) return status;
  }
}

Status Rasterizer::measure() {
  MeasureSink sink;
  const Status status = replay(sink, false);
  return status == Status::Ok ? measured(sink) : status;
}

Status Rasterizer::measured(const MeasureSink& sink) {
  empty_ = sink.empty();
  xMin_ = sink.xMin;
  yMin_ = sink.yMin;
  xMax_ = sink.xMax;
  yMax_ = sink.yMax;
  orientation_ = Orientation::None;
  if (empty_ || xMin_ == xMax_ || yMin_ == yMax_) return Status::Ok;
  if (!inRange(xMin_) || !inRange(yMin_) || !inRange(xMax_) || !inRange(yMax_)) return Status::Ok;
  // FreeType scales the coordinates to 14 bits before it sums. None need it in a glyph that fits its bitmap and lies
  // near its origin, and there the sum is taken with the box; it does not change with the move to the origin.
  const auto bitsPast14 = [](const int32_t a, const int32_t b) {
    const auto magnitude = [](const int32_t v) { return static_cast<uint32_t>(v < 0 ? -v : v); };
    const int shift = 31 - __builtin_clz(magnitude(a) | magnitude(b)) - 14;
    return shift > 0 ? shift : 0;
  };
  const int xshift = bitsPast14(xMin_, xMax_);
  const int yshift = bitsPast14(yMax_ - yMin_, 0);
  int64_t area = sink.area;
  if (xshift > 0 || yshift > 0) {
    MeasureSink scaled;
    ShiftSink shift(xshift, yshift, scaled);
    const Status again = replay(shift, false);
    if (again != Status::Ok) return again;
    area = scaled.area;
  }
  orientation_ = area > 0 ? Orientation::PostScript : area < 0 ? Orientation::TrueType : Orientation::None;
  return Status::Ok;
}

Status Rasterizer::loadOutline(FontBytes& bytes, const Face& face, const uint16_t glyph, const int32_t scale) {
  OutlineSource source{&bytes, &face, {}, scale, glyph};
  bytes.clearErrors();
  if (face.outlines == Face::Outlines::Cff) {
    const Status found = settled(bytes, cffGlyphSource(bytes, face, glyph, &source.cff, &cffSources_));
    if (found != Status::Ok) return found;
  }
  held_ = PackedOutline{};
  held_.top = reinterpret_cast<uint32_t*>(block_ + blockBytes_);
  // An even number of records: what they leave starts on 8 bytes, as the cells and the fitter's tables ask.
  const uint32_t room = (plan_.workBytes - kMinCellPoolBytes) / (2 * PackedOutline::kRecordBytes) * 2;
  PackSink sink(held_.top, room < plan_.heldPoints ? room : plan_.heldPoints);
  int32_t pp1x = 0;
  const Status status = walkSource(source, 0, work(), sink, &pp1x);
  if (status != Status::Ok) return status;
  if (sink.empty()) return measured(sink);
  const int64_t xMin = int64_t{sink.xMin} - pp1x;
  const int64_t xMax = int64_t{sink.xMax} - pp1x;
  if (!inRange(xMin) || !inRange(xMax)) return Status::Unsupported;
  sink.xMin = static_cast<int32_t>(xMin);
  sink.xMax = static_cast<int32_t>(xMax);
  streamed_ = sink.full;
  if (!streamed_) {
    held_.count = sink.count();
    held_.shiftX = -pp1x;
  } else {  // where the records were
    StreamState& state = *new (block_ + streamOffset_) StreamState();
    state.source = source;
    state.originX = -pp1x;
    state.closingsFrom = StreamState::kNoClosings;
  }
  return measured(sink);
}

Status Rasterizer::emboldenOutline(const Strength& strength) {
  StreamState* const state = streamed_ ? &stream() : nullptr;
  if (state && state->stage != StreamState::Stage::Loaded) return Status::Unsupported;
  if (state) state->stage = StreamState::Stage::Bold;
  // As FT_Outline_EmboldenXY(): half the strength, nothing where both halves are none, or where FreeType cannot orient
  // the outline.
  const Strength half{strength.x / 2, strength.y / 2, strength.kept / 2};
  if (orientation_ == Orientation::None || (half.x == 0 && half.y == 0)) return Status::Ok;
  if (!state) {
    emboldenHeld(half);
    return Status::Ok;
  }
  state->strength = half;
  state->boldOrientation = orientation_;
  state->bold = true;
  return measure();
}

void Rasterizer::emboldenHeld(const Strength& half) {
  const int32_t fromX = left26();
  const int32_t fromY = bottom26();
  const PackedOutline::Coordinate x = held_.x(fromX);
  const PackedOutline::Coordinate y = held_.y(fromY);
  const uint32_t* const top = held_.top;
  const uint32_t* const end = top - held_.count;
  PackSink out(held_.top, held_.count);
  BoldSink bold(half, orientation_, nullptr, 0, 1, out);
  for (const uint32_t* at = top; at != end;) {
    // The contour's closing: its last record in another place than its first.
    constexpr uint32_t kFlags = PackedOutline::kLast | PackedOutline::kTagMask;
    const uint32_t place = at[-1] | kFlags;
    Closing closing{Closing::kNone, 0};
    uint32_t last = place;
    const uint32_t* look = at;
    do {
      --look;
      if ((*look | kFlags) != place) last = *look;
    } while (!(*look & PackedOutline::kLast));
    if (last != place) closing = {x.of(last) + fromX, y.of(last) + fromY};
    bold.expect(&closing);
    while (at != look) {
      const uint32_t record = *--at;
      bold.point(x.of(record) + fromX, y.of(record) + fromY, record & PackedOutline::kTagMask);
    }
    bold.endContour();
  }
  held_.count = out.count();
  held_.shiftX = held_.shiftY = 0;
  measured(out);
}

Status Rasterizer::slantOutline() {
  // FT_GlyphSlot_Oblique: x += FT_MulFix(y, xy) for every point, from the glyph's origin.
  if (streamed_) {
    StreamState& state = stream();
    if (state.stage == StreamState::Stage::Slanted) return Status::Unsupported;
    state.stage = StreamState::Stage::Slanted;
    state.slant = true;
    return measure();
  }
  const int32_t fromX = left26();
  const int32_t fromY = bottom26();
  const PackedOutline::Coordinate x = held_.x(fromX);
  const PackedOutline::Coordinate y = held_.y(fromY);
  int32_t low = INT32_MAX;
  int32_t high = INT32_MIN;
  const uint32_t* const end = held_.top - held_.count;
  for (uint32_t* at = held_.top; at != end;) {
    --at;
    const int32_t sheared = x.of(*at) + mulFix(y.of(*at) + fromY, kSlant);
    low = sheared < low ? sheared : low;
    high = sheared > high ? sheared : high;
    *at = x.with(*at, sheared);
  }
  xMin_ = low + fromX;
  xMax_ = high + fromX;
  return Status::Ok;
}

Status Rasterizer::drawOutline(uint8_t* dst) const {
  // What ftgrays is given to walk in place of an outline, once for each band.
  struct Walk {
    const Rasterizer& rasterizer;
    Status status;
  };
  Walk walk{*this, Status::Ok};
  TTF_Grays_Walk grays{[](void* source, const FT_Outline_Funcs* funcs, void* raster) {
                         auto& [rasterizer, status] = *static_cast<Walk*>(source);
                         if (!rasterizer.streamed_) {
                           return decompose(rasterizer.held_, rasterizer.left26(), rasterizer.bottom26(), *funcs,
                                            raster);
                         }
                         DecomposeSink sink(*funcs, raster);
                         status = rasterizer.replay(sink, true);
                         return status == Status::Ok ? sink.error : kInvalidOutline;
                       },
                       &walk};
  // The cells take all the block has free: from behind the bitmap, when it is drawn into the output region, to the
  // outline.
  const auto block = reinterpret_cast<uintptr_t>(block_);
  auto from = reinterpret_cast<uintptr_t>(dst);
  from = from >= block && from < block + workOffset_ ? from + glyphDataBytes(width_, height_, true) : block;
  from = (from + 7) & ~uintptr_t{7};
  const uintptr_t to = streamed_ ? block + streamOffset_ : reinterpret_cast<uintptr_t>(held_.top - held_.count);
  const Status drawn = runGrays(dst, reinterpret_cast<uint8_t*>(from), static_cast<uint32_t>(to - from), grays);
  return walk.status != Status::Ok ? walk.status : drawn;
}

}  // namespace ttf
