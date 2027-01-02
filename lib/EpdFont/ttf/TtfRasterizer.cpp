#include "TtfRasterizer.h"

#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cstring>

#include "TtfCffCharString.h"  // kCffDecoderBytes
#include "TtfEmbolden.h"
#include "TtfFixed.h"
#include "TtfGrays.h"
#include "TtfOutlineStream.h"

namespace ttf {

namespace {

// Simple-glyph flags.
constexpr uint8_t kOnCurve = 0x01;
constexpr uint8_t kXShort = 0x02;
constexpr uint8_t kYShort = 0x04;
constexpr uint8_t kRepeat = 0x08;
constexpr uint8_t kXSameOrPositive = 0x10;
constexpr uint8_t kYSameOrPositive = 0x20;

// Compound-glyph component flags.
constexpr uint16_t kArgsAreWords = 0x0001;
constexpr uint16_t kArgsAreXy = 0x0002;
constexpr uint16_t kHaveScale = 0x0008;
constexpr uint16_t kMoreComponents = 0x0020;
constexpr uint16_t kHaveXyScale = 0x0040;
constexpr uint16_t kHaveTwoByTwo = 0x0080;
constexpr uint16_t kUseMyMetrics = 0x0200;
constexpr uint16_t kScaledOffset = 0x0800;

constexpr int kMaxDepth = 8;                  // nesting below the top glyph; fonts use 1 to 3
constexpr uint16_t kMaxComponentLoads = 256;  // per glyph: a compound of compounds cannot run away

// Where a component's points go (spec 5.6), innermost first: the 2.14 transform as FreeType holds it, in 16.16
// (x' = x*xx + y*xy, y' = x*yx + y*yy), then the offset, in 26.6.
struct Placement {
  int32_t xx = 0x10000;
  int32_t xy = 0;
  int32_t yx = 0;
  int32_t yy = 0x10000;
  int32_t dx = 0;
  int32_t dy = 0;
  bool transformed = false;
  const Placement* outer = nullptr;  // the placement of the compound it is part of
};

uint32_t alignUp(const uint32_t value, const uint32_t alignment) {
  return (value + alignment - 1) / alignment * alignment;
}

// A glyph record, read in order through a window on it (FontBytes::window()), since every byte of every outline comes
// this way: every read stays inside it, and the first that would not marks it overrun. Several may read one record side
// by side.
class Cursor {
 public:
  Cursor(FontBytes& bytes, const uint32_t pos, const uint32_t end) : bytes_(bytes), end_(end), after_(pos) {}

  bool take(const uint32_t n) {
    if (n <= static_cast<uint32_t>(stop_ - at_)) {
      at_ += n;
      return true;
    }
    const uint32_t from = pos();
    const bool fits = n <= end_ - from;
    if (!fits) overrun = true;
    at_ = stop_ = nullptr;
    after_ = fits ? from + n : end_;
    return fits;
  }
  uint8_t u8() {
    if (at_ != stop_ && epoch_ == bytes_.windowEpoch()) return *at_++;
    return refill();
  }
  uint16_t u16() {
    if (stop_ - at_ >= 2 && epoch_ == bytes_.windowEpoch()) {
      at_ += 2;
      return static_cast<uint16_t>(at_[-2] << 8 | at_[-1]);
    }
    if (end_ - pos() < 2) {
      take(2);
      return 0;
    }
    const uint8_t high = u8();
    return static_cast<uint16_t>(high << 8 | u8());
  }
  int16_t i16() { return static_cast<int16_t>(u16()); }

  bool overrun = false;

 private:
  uint32_t pos() const { return after_ - static_cast<uint32_t>(stop_ - at_); }
  // The next byte by a new window; 0 past the end, and where FontBytes::u8() would fail, its flag set.
  [[gnu::noinline]] uint8_t refill() {
    const uint32_t from = pos();
    at_ = stop_ = nullptr;
    after_ = from;
    if (from == end_) {
      overrun = true;
      return 0;
    }
    uint32_t got = 0;
    const uint8_t* const window = bytes_.window(from, end_ - from, &got);
    epoch_ = bytes_.windowEpoch();
    if (!window) {
      after_ = from + 1;
      return 0;
    }
    at_ = window + 1;
    stop_ = window + got;
    after_ = from + got;
    return window[0];
  }

  FontBytes& bytes_;
  uint32_t end_;
  uint32_t after_;  // the offset behind the window
  const uint8_t* at_ = nullptr;
  const uint8_t* stop_ = nullptr;
  uint32_t epoch_ = 0;
};

bool inRange(const int64_t value) { return value >= -kMaxCoord && value <= kMaxCoord; }

// How the points of a simple glyph are only scaled and moved, as nearly all are; none() when a component transforms
// them.
NearPoints nearPoints(const int32_t scale, const Placement* placement, const int32_t originX) {
  constexpr int32_t kMostMove = 1 << 20;  // kMaxDepth of them stay below kMaxCoord
  const auto small = [](const int32_t move) { return move >= -kMostMove && move <= kMostMove; };
  int32_t moveX = originX;
  int32_t moveY = 0;
  for (; placement; placement = placement->outer) {
    if (placement->transformed || !small(placement->dx) || !small(placement->dy)) return NearPoints::none();
    moveX += placement->dx;
    moveY += placement->dy;
  }
  return {scale, moveX, moveY};
}

// --- Synthetic bold: FreeType 2.13.3's outline emboldening (ftoutln.c, ftcalc.c), bit for bit ---

int msb(const uint32_t v) { return 31 - __builtin_clz(v); }  // FT_MSB; v is never 0

}  // namespace

// FT_Vector_NormLen: `v` scaled to unit length (16.16), and its length returned. FreeType's own integer Newton
// iteration, in its own 32-bit types: the wrap-arounds it relies on are the same on every target.
uint32_t normLen(FT_Vector* v) {
  int32_t x_ = static_cast<int32_t>(v->x);
  int32_t y_ = static_cast<int32_t>(v->y);
  int sx = 1;
  int sy = 1;
  uint32_t x = x_ < 0 ? 0u - static_cast<uint32_t>(x_) : static_cast<uint32_t>(x_);
  uint32_t y = y_ < 0 ? 0u - static_cast<uint32_t>(y_) : static_cast<uint32_t>(y_);
  if (x_ < 0) sx = -1;
  if (y_ < 0) sy = -1;
  if (x == 0) {
    if (y > 0) v->y = sy * 0x10000;
    return y;
  }
  if (y == 0) {
    if (x > 0) v->x = sx * 0x10000;
    return x;
  }
  // Prenormalised by shifting, so the estimated length lies between 2/3 and 4/3.
  uint32_t l = x > y ? x + (y >> 1) : y + (x >> 1);
  int shift = 31 - msb(l);
  shift -= 15 + (l >= (0xAAAAAAAAu >> shift) ? 1 : 0);
  if (shift > 0) {
    x <<= shift;
    y <<= shift;
    l = x > y ? x + (y >> 1) : y + (x >> 1);
  } else {
    x >>= -shift;
    y >>= -shift;
    l >>= -shift;
  }
  int32_t b = 0x10000 - static_cast<int32_t>(l);
  x_ = static_cast<int32_t>(x);
  y_ = static_cast<int32_t>(y);
  uint32_t u = 0;
  uint32_t w = 0;
  int32_t z = 0;
  do {  // Newton's iterations
    u = static_cast<uint32_t>(x_ + (x_ * b >> 16));
    w = static_cast<uint32_t>(y_ + (y_ * b >> 16));
    z = -static_cast<int32_t>(u * u + w * w) / 0x200;
    z = z * ((0x10000 + b) >> 8) / 0x10000;
    b += z;
  } while (z > 0);
  v->x = sx < 0 ? -static_cast<FT_Pos>(u) : static_cast<FT_Pos>(u);
  v->y = sy < 0 ? -static_cast<FT_Pos>(w) : static_cast<FT_Pos>(w);
  l = static_cast<uint32_t>(0x10000 + static_cast<int32_t>(u * x + w * y) / 0x10000);
  if (shift > 0) {
    l = (l + (1u << (shift - 1))) >> shift;
  } else {
    l <<= -shift;
  }
  return l;
}

namespace {

// Packs ftgrays' coverage spans into the 2-bit stream with the PC converter's thresholds (coverage nibble
// >= 12 -> 3, >= 8 -> 2, >= 4 -> 1). ftgrays counts rows from the bottom; the bitmap starts at the top.
struct SpanSink {
  uint8_t* out;
  int width;
  int height;
};

void packSpans(const int y, const int count, const FT_Span* spans, void* user) {
  const auto* sink = static_cast<const SpanSink*>(user);
  const int row = sink->height - 1 - y;
  if (row < 0 || row >= sink->height) return;
  for (int i = 0; i < count; ++i) {
    const int level = spans[i].coverage >> 4;
    const uint8_t value = level >= 12 ? 3 : level >= 8 ? 2 : level >= 4 ? 1 : 0;
    if (value == 0) continue;
    const int from = spans[i].x < 0 ? 0 : spans[i].x;
    const int to = spans[i].x + spans[i].len < sink->width ? spans[i].x + spans[i].len : sink->width;
    for (int x = from; x < to; ++x) {
      const uint32_t pixel = static_cast<uint32_t>(row * sink->width + x);
      sink->out[pixel >> 2] |= static_cast<uint8_t>(value << (6 - 2 * (pixel & 3)));
    }
  }
}

}  // namespace

// Reads a glyph the way FreeType's TrueType loader does when it does not hint: each simple glyph's points scaled with
// FT_MulFix as they are read, each component's transformed and then offset in 26.6. They go to the sink one by one.
struct Rasterizer::Loader {
  FontBytes& bytes;
  const Face& face;
  int32_t scale;
  PointSink& sink;
  int32_t originX;  // added to every x last
  uint16_t numPoints = 0;
  uint16_t componentLoads = 0;
  bool stopped = false;  // the sink ended the pass

  // Loads `glyph` and reports its phantom point pp1.x: the shift FreeType applies when it is the top glyph,
  // or a component flagged USE_MY_METRICS.
  Status load(const uint16_t glyph, const int depth, const Placement* placement, int32_t* pp1x) {
    if (glyph >= face.numGlyphs) return Status::Malformed;
    uint32_t start = 0;
    uint32_t end = 0;
    const uint32_t entry = static_cast<uint32_t>(glyph) * (face.longLoca ? 4 : 2);
    if (entry + (face.longLoca ? 8 : 4) > face.locaLength) return Status::Malformed;
    if (face.longLoca) {
      start = bytes.u32(face.loca + entry);
      end = bytes.u32(face.loca + entry + 4);
    } else {
      start = 2u * bytes.u16(face.loca + entry);
      end = 2u * bytes.u16(face.loca + entry + 2);
    }
    if (start > end || end > face.glyfLength) return Status::Malformed;

    uint16_t advance = 0;
    int16_t lsb = 0;
    horizontalMetrics(bytes, face, glyph, &advance, &lsb);
    if (start == end) {  // no outline, as a space; FreeType takes its box as 0
      *pp1x = mulFix(-lsb, scale);
      return Status::Ok;
    }
    Cursor cursor{bytes, face.glyf + start, face.glyf + end};
    const int16_t contourCount = cursor.i16();
    const int16_t xMin = cursor.i16();
    cursor.take(6);  // yMin, xMax, yMax
    if (cursor.overrun) return Status::Malformed;
    *pp1x = mulFix(xMin - lsb, scale);
    if (contourCount >= 0) return loadSimple(cursor, contourCount, placement);
    if (depth >= kMaxDepth) return Status::Unsupported;
    return loadCompound(cursor, depth, placement, pp1x);
  }

  // A simple glyph, a point at a time: its flags, x and y deltas are three runs of bytes, each read at its own place.
  Status loadSimple(Cursor& cursor, const int16_t count, const Placement* placement) {
    if (count == 0) return Status::Ok;
    Cursor ends = cursor;
    cursor.take(2u * static_cast<uint32_t>(count) - 2);
    const uint32_t count32 = static_cast<uint32_t>(cursor.u16()) + 1;
    cursor.take(cursor.u16());  // the instructions
    if (cursor.overrun) return Status::Malformed;
    // The outline's own count is 16 bits (FT_Outline): a compound cannot run away.
    if (count32 > uint32_t{UINT16_MAX} - numPoints) return Status::Unsupported;
    numPoints = static_cast<uint16_t>(numPoints + count32);

    Cursor flags = cursor;
    uint32_t xBytes = 0;
    for (uint32_t i = 0; i < count32;) {
      const uint8_t flag = cursor.u8();
      const uint32_t run = (flag & kRepeat) ? 1u + cursor.u8() : 1u;
      if (cursor.overrun || run > count32 - i) return Status::Malformed;  // FreeType: a run past the last point
      xBytes += run * ((flag & kXShort) ? 1 : (flag & kXSameOrPositive) ? 0 : 2);
      i += run;
    }
    Cursor xs = cursor;
    if (!cursor.take(xBytes)) return Status::Malformed;
    Cursor& ys = cursor;

    int32_t contourEnd = ends.u16();
    int16_t contour = 0;
    uint8_t flag = 0;
    uint8_t repeat = 0;
    int32_t x = 0;
    int32_t y = 0;
    const NearPoints near = nearPoints(scale, placement, originX);
    for (uint32_t i = 0; i < count32; ++i) {
      if (repeat > 0) {
        --repeat;
      } else {
        flag = flags.u8();
        if (flag & kRepeat) repeat = flags.u8();
      }
      if (flag & kXShort) {
        const int32_t delta = xs.u8();
        x += (flag & kXSameOrPositive) ? delta : -delta;
      } else if (!(flag & kXSameOrPositive)) {
        x += xs.i16();
      }
      if (flag & kYShort) {
        const int32_t delta = ys.u8();
        y += (flag & kYSameOrPositive) ? delta : -delta;
      } else if (!(flag & kYSameOrPositive)) {
        y += ys.i16();
      }
      if (ys.overrun) return Status::Malformed;
      int32_t px = 0;
      int32_t py = 0;
      if (!near.place(x, y, &px, &py) && !place(x, y, placement, &px, &py)) return Status::Unsupported;
      if (!sink.point(px, py, (flag & kOnCurve) ? FT_CURVE_TAG_ON : FT_CURVE_TAG_CONIC)) return stop();
      if (i != static_cast<uint32_t>(contourEnd)) continue;
      if (!sink.endContour()) return stop();
      if (++contour < count) {
        const int32_t next = ends.u16();
        if (next <= contourEnd) return Status::Malformed;  // FreeType: ends must increase
        contourEnd = next;
      }
    }
    return contour == count ? Status::Ok : Status::Malformed;
  }

  Status stop() {
    stopped = true;
    return Status::Ok;
  }

  // A point in font units to its place in the whole outline. False past the range.
  [[gnu::noinline]] bool place(const int32_t x, const int32_t y, const Placement* placement, int32_t* px,
                               int32_t* py) const {
    int64_t wideX = mulFixWide(x, scale);
    int64_t wideY = mulFixWide(y, scale);
    if (!inRange(wideX) || !inRange(wideY)) return false;
    for (; placement; placement = placement->outer) {
      const auto fromX = static_cast<int32_t>(wideX);
      const auto fromY = static_cast<int32_t>(wideY);
      if (placement->transformed) {
        wideX = mulFixWide(fromX, placement->xx) + mulFixWide(fromY, placement->xy);
        wideY = mulFixWide(fromX, placement->yx) + mulFixWide(fromY, placement->yy);
        if (!inRange(wideX) || !inRange(wideY)) return false;
      }
      wideX += placement->dx;
      wideY += placement->dy;
      if (!inRange(wideX) || !inRange(wideY)) return false;
    }
    wideX += originX;
    if (!inRange(wideX)) return false;
    *px = static_cast<int32_t>(wideX);
    *py = static_cast<int32_t>(wideY);
    return true;
  }

  Status loadCompound(Cursor& cursor, const int depth, const Placement* placement, int32_t* pp1x) {
    uint16_t flags = 0;
    do {
      if (++componentLoads > kMaxComponentLoads) return Status::Unsupported;
      flags = cursor.u16();
      const uint16_t child = cursor.u16();
      int32_t arg1 = 0;
      int32_t arg2 = 0;
      if (flags & kArgsAreWords) {
        arg1 = cursor.i16();
        arg2 = cursor.i16();
      } else {
        arg1 = static_cast<int8_t>(cursor.u8());
        arg2 = static_cast<int8_t>(cursor.u8());
      }
      Placement here;
      if (flags & kHaveScale) {
        here.xx = here.yy = cursor.i16() * 4;
      } else if (flags & kHaveXyScale) {
        here.xx = cursor.i16() * 4;
        here.yy = cursor.i16() * 4;
      } else if (flags & kHaveTwoByTwo) {
        here.xx = cursor.i16() * 4;
        here.yx = cursor.i16() * 4;
        here.xy = cursor.i16() * 4;
        here.yy = cursor.i16() * 4;
      }
      if (cursor.overrun) return Status::Malformed;
      here.transformed = (flags & (kHaveScale | kHaveXyScale | kHaveTwoByTwo)) != 0;
      if (!(flags & kArgsAreXy)) return Status::Unsupported;                        // point matching (spec 5.6)
      if (here.transformed && (flags & kScaledOffset)) return Status::Unsupported;  // Apple's scaled offsets
      here.dx = mulFix(arg1, scale);
      here.dy = mulFix(arg2, scale);
      here.outer = placement;

      int32_t childPp1x = 0;
      const Status status = load(child, depth + 1, &here, &childPp1x);
      if (status != Status::Ok || stopped) return status;
      if (flags & kUseMyMetrics) *pp1x = childPp1x;
    } while (flags & kMoreComponents);
    return Status::Ok;
  }
};

const char* statusName(const Status status) {
  switch (status) {
    case Status::Ok:
      return "ok";
    case Status::Unsupported:
      return "unsupported";
    case Status::Malformed:
      return "malformed";
    case Status::Transient:
      return "transient";
  }
  return "?";
}

ScratchPlan planScratch(const Face& face, const uint32_t maxPpem26_6, const bool emboldened, const bool slanted,
                        const bool fitted, const uint8_t weight) {
  ScratchPlan plan;
  plan.maxPpem26_6 = maxPpem26_6 < kMaxPpem26_6 ? maxPpem26_6 : kMaxPpem26_6;
  const int32_t scale = unitsToPixels(face, plan.maxPpem26_6);
  // head's box at that size, one pixel wider each way for the rounding of compound transforms. FreeType does
  // not trust head's box, so neither side is ever smaller than the em square.
  const int32_t em = ((mulFix(face.unitsPerEm, scale) + 63) >> 6) + 2;
  int32_t width = ((mulFix(face.xMax, scale) + 63) >> 6) - (mulFix(face.xMin, scale) >> 6) + 2;
  int32_t height = ((mulFix(face.yMax, scale) + 63) >> 6) - (mulFix(face.yMin, scale) >> 6) + 2;
  if (emboldened || weight > 0) {
    // Room below the output cap for the growth of synthetic bold and the Font Weight: twice the strength each way,
    // since a sharp corner reaches past it. At the cap itself there is none; such a glyph is drawn without
    // (TtfFont::load).
    const Strength grow = drawnStrength(plan.maxPpem26_6, emboldened, weight);
    width += 2 * ((grow.x + 63) >> 6);
    height += 2 * ((grow.y + 63) >> 6);
  }
  width = width < em ? em : width > 255 ? 255 : width;
  height = height < em ? em : height > 255 ? 255 : height;
  if (fitted) {
    // Room for the stem fitter's moves: an end of the box moves by up to a pixel, which can cross two pixel boundaries.
    // At the cap itself there is none; such a glyph is drawn unfitted (TtfFont::load).
    width = std::min<int32_t>(255, width + 4);
    height = std::min<int32_t>(255, height + 4);
  }
  // Room below the output cap for synthetic italic's shear: the planned height times kSlant, rounded up, across.
  // After the clamps: the shear grows with whatever height a glyph has. At the cap itself there is none; such a glyph
  // is drawn upright (TtfFont::load).
  if (slanted) width = std::min<int32_t>(255, width + ((height * kSlant + 0xFFFF) >> 16));
  const uint32_t bytes = glyphDataBytes(width, height, true);
  plan.outputBytes = bytes < kMaxOutputBytes ? bytes : kMaxOutputBytes;
  return plan;
}

Strength emboldenStrength(const uint32_t ppem26_6) {
  // FreeType's strength across (FT_GlyphSlot_Embolden): x_ppem, rounded as FT_Request_Metrics rounds it, times
  // 0x0AAA / 1024, about em/24; none down. With FreeType's vertical strength too, a regular blank pixel of 鬱 書 慶
  // 議 驚 stays blank in 35-57% of cases at 10-14 pt and 66 enclosed counters fill; across only, in 69-91% and none
  // fills. The stems carry the weight, in Latin text too.
  return {static_cast<int32_t>((ppem26_6 + 32) >> 6) * 0x0AAA / 1024, 0};
}

Strength drawnStrength(const uint32_t ppem26_6, const bool bold, const uint8_t weight, const bool keepsAdvance) {
  Strength strength = bold ? emboldenStrength(ppem26_6) : Strength{};
  // KOReader's embolden_bitmap strength: the pixels per em over 64, times its weight delta, here in halves.
  const auto grow = static_cast<int32_t>((ppem26_6 * weight + 64) >> 7);
  strength.x += grow;
  strength.y += grow;
  if (keepsAdvance) strength.kept = grow;
  return strength;
}

ScratchPlan mergePlans(const ScratchPlan& a, const ScratchPlan& b) {
  ScratchPlan plan;
  plan.outputBytes = a.outputBytes > b.outputBytes ? a.outputBytes : b.outputBytes;
  plan.maxPpem26_6 = a.maxPpem26_6 > b.maxPpem26_6 ? a.maxPpem26_6 : b.maxPpem26_6;
  plan.workBytes = a.workBytes > b.workBytes ? a.workBytes : b.workBytes;
  return plan;
}

bool Rasterizer::setPlan(const ScratchPlan& plan) {
  // What a streamed outline takes at the block's end, and the fewest cells beside it.
  constexpr uint32_t kStreamBytes = kStreamStateBytes + kCffDecoderBytes;
  static_assert(kMinCellPoolBytes + kStreamBytes <= kWorkBytes, "the work region holds a streamed outline's state");
  // While an outline is loaded, and while it is fitted, the region's start is the interpreter's, and the fitter's.
  static_assert(kCffDecoderBytes <= kMinCellPoolBytes, "the CFF interpreter's state fits what no record takes");
  static_assert(kStemFitScratchBytes <= kMinCellPoolBytes, "the stem fitter's tables fit there too");
  if (plan.outputBytes > kMaxOutputBytes || plan.workBytes < kMinCellPoolBytes + kStreamBytes ||
      plan.workBytes % 8 != 0 || plan.maxPpem26_6 == 0 || plan.maxPpem26_6 > kMaxPpem26_6) {
    LOG_ERR("TTF", "scratch plan out of range: %lu output, %lu work, %lu ppem",
            static_cast<unsigned long>(plan.outputBytes), static_cast<unsigned long>(plan.workBytes),
            static_cast<unsigned long>(plan.maxPpem26_6));
    return false;
  }
  release();
  // The output comes first, filled from the block's start, and the outline lies at the block's end: what both leave is
  // in one piece, and the cells take it.
  workOffset_ = alignUp(plan.outputBytes, 8);
  blockBytes_ = workOffset_ + plan.workBytes;
  streamOffset_ = blockBytes_ - kStreamBytes;
  plan_ = plan;  // last: `plan` may be plan_ itself, as allocate(plan()) passes it
  return true;
}

bool Rasterizer::allocate() {
  if (block_ || blockBytes_ == 0) return block_ != nullptr;  // made already, or nothing planned
  // One block, not one per glyph: cells and outline on the loop task's stack would take 4 KB and more of its 16 KB, and
  // per-glyph allocations would fragment the heap.
  owned_ = makeUniqueNoThrow<uint8_t[]>(blockBytes_);
  if (!owned_) return false;  // the caller says what went without it
  attach(owned_.get());
  return true;
}

bool Rasterizer::allocate(const ScratchPlan& plan) { return setPlan(plan) && allocate(); }

void Rasterizer::attach(uint8_t* block) {
  block_ = block;
  loaded_ = Status::Transient;
}

void Rasterizer::release() {
  block_ = nullptr;
  owned_.reset();
  loaded_ = Status::Transient;
}

Status Rasterizer::load(FontBytes& bytes, const Face& face, const uint16_t glyph, const uint32_t ppem26_6,
                        EpdGlyph* metrics) {
  *metrics = EpdGlyph{};
  streamed_ = false;
  empty_ = true;
  width_ = height_ = 0;
  if (!block_) return loaded_ = Status::Transient;
  if (ppem26_6 == 0 || ppem26_6 > kMaxPpem26_6) return loaded_ = Status::Unsupported;

  const Status status = loadOutline(bytes, face, glyph, unitsToPixels(face, ppem26_6));
  if (status != Status::Ok) return loaded_ = status;
  const uint32_t advance = advance12_4(bytes, face, glyph, ppem26_6);
  if (bytes.ioError()) return loaded_ = Status::Transient;
  if (advance > 0xFFFF) return loaded_ = Status::Unsupported;  // past the 4,095.9 px EpdGlyph::advanceX holds

  metrics->advanceX = static_cast<uint16_t>(advance);
  ppem_ = ppem26_6;
  return loaded_ = placeBox(metrics);
}

Status Rasterizer::walkTrueType(const OutlineSource& source, const int32_t originX, PointSink& sink,
                                int32_t* pp1x) const {
  Loader loader{*source.bytes, *source.face, source.scale, sink, originX};
  return loader.load(source.glyph, 0, nullptr, pp1x);
}

Status Rasterizer::placeBox(EpdGlyph* metrics) {
  int32_t left = 0;
  int32_t top = 0;
  int32_t width = 0;
  int32_t height = 0;
  if (!empty_) {
    // FreeType's bitmap box for gray rendering: the control box, floored and ceiled to whole pixels.
    left = xMin_ >> 6;
    top = (yMax_ + 63) >> 6;
    width = ((xMax_ + 63) >> 6) - left;
    height = top - (yMin_ >> 6);
    if (width > 255 || height > 255 || left < INT16_MIN || left > INT16_MAX || top < INT16_MIN || top > INT16_MAX) {
      return Status::Unsupported;
    }
    if (glyphDataBytes(width, height, true) > plan_.outputBytes) {
      // Past the output region: the glyph's own limit at a size the plan was made for; above those sizes the
      // caller must plan again, and nothing is wrong with the glyph.
      return ppem_ > plan_.maxPpem26_6 ? Status::Transient : Status::Unsupported;
    }
  }
  metrics->width = width_ = static_cast<uint8_t>(width);
  metrics->height = height_ = static_cast<uint8_t>(height);
  metrics->left = static_cast<int16_t>(left);
  metrics->top = static_cast<int16_t>(top);
  metrics->dataLength = glyphDataBytes(width, height, true);
  return Status::Ok;
}

bool Rasterizer::outlinePoint(const uint16_t i, int32_t* x, int32_t* y) const {
  if (loaded_ != Status::Ok || streamed_ || i >= held_.count) return false;
  const uint32_t record = held_.top[-1 - static_cast<int32_t>(i)];
  *x = held_.x(left26()).of(record) + left26();
  *y = held_.y(bottom26()).of(record) + bottom26();
  return true;
}

Status Rasterizer::slant(EpdGlyph* metrics) {
  if (loaded_ != Status::Ok || empty_) return loaded_;
  const Status status = slantOutline();  // the advance stays
  return loaded_ = status == Status::Ok ? placeBox(metrics) : status;
}

Status Rasterizer::embolden(const Strength& strength, EpdGlyph* metrics) {
  if (loaded_ != Status::Ok) return loaded_;
  // FT_GlyphSlot_AdjustWeight: a non-zero advance grows by the horizontal strength (ours less what is kept), whatever
  // became of the outline;
  // an advance that rounds to zero (12.4) stays zero (a joiner, a zero-width space). FreeType tests the 26.6 advance;
  // the two differ only below 1/32 px.
  if (metrics->advanceX != 0) {
    const uint32_t advance = metrics->advanceX + (static_cast<uint32_t>(strength.x - strength.kept) + 2) / 4;
    if (advance > 0xFFFF) return loaded_ = Status::Unsupported;
    metrics->advanceX = static_cast<uint16_t>(advance);
  }
  if (empty_) return Status::Ok;
  const Status status = emboldenOutline(strength);
  return loaded_ = status == Status::Ok ? placeBox(metrics) : status;
}

Status Rasterizer::rasterize(uint8_t* dst) {
  if (loaded_ != Status::Ok) return loaded_;
  const uint32_t bytes = glyphDataBytes(width_, height_, true);
  if (bytes == 0) return Status::Ok;
  std::memset(dst, 0, bytes);
  return drawOutline(dst);
}

Status Rasterizer::runGrays(uint8_t* dst, uint8_t* pool, const uint32_t poolBytes, TTF_Grays_Walk& walk) const {
  SpanSink sink{dst, width_, height_};
  const FT_Outline none{};  // walked instead; nonzero winding, as TrueType and CFF
  FT_Raster_Params params{};
  params.source = &none;
  params.flags = FT_RASTER_FLAG_AA | FT_RASTER_FLAG_DIRECT | FT_RASTER_FLAG_CLIP;
  params.gray_spans = packSpans;
  params.user = &sink;
  params.clip_box.xMax = width_;
  params.clip_box.yMax = height_;

  FT_Raster raster = nullptr;
  ttf_grays_raster.raster_new(nullptr, &raster);
  ttf_grays_raster.raster_reset(raster, pool, poolBytes);
  ttf_grays_raster.raster_set_mode(raster, TTF_GRAYS_WALK, &walk);
  return ttf_grays_raster.raster_render(raster, &params) == 0 ? Status::Ok : Status::Malformed;
}

Status Rasterizer::render(FontBytes& bytes, const Face& face, const uint16_t glyph, const uint32_t ppem26_6,
                          EpdGlyph* metrics) {
  const Status status = load(bytes, face, glyph, ppem26_6, metrics);
  return status == Status::Ok ? rasterize(output()) : status;
}

}  // namespace ttf
