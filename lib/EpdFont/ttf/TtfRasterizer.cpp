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

// FT_Outline_Get_Orientation: the sign of the control polygon's area, by the nonzero winding rule.
Orientation orientation(const FT_Vector* points, const unsigned short* contours, const uint16_t numContours,
                        const uint16_t numPoints) {
  if (numPoints == 0) return Orientation::TrueType;
  FT_Pos xMin = points[0].x;
  FT_Pos yMin = points[0].y;
  FT_Pos xMax = xMin;
  FT_Pos yMax = yMin;
  for (uint16_t i = 1; i < numPoints; ++i) {
    xMin = points[i].x < xMin ? points[i].x : xMin;
    yMin = points[i].y < yMin ? points[i].y : yMin;
    xMax = points[i].x > xMax ? points[i].x : xMax;
    yMax = points[i].y > yMax ? points[i].y : yMax;
  }
  if (xMin == xMax || yMin == yMax) return Orientation::None;
  if (xMin < -0x1000000 || yMin < -0x1000000 || xMax > 0x1000000 || yMax > 0x1000000) return Orientation::None;
  const auto absPos = [](const FT_Pos p) { return static_cast<uint32_t>(p < 0 ? -p : p); };
  int xshift = msb(absPos(xMax) | absPos(xMin)) - 14;
  xshift = xshift > 0 ? xshift : 0;
  int yshift = msb(static_cast<uint32_t>(yMax - yMin)) - 14;
  yshift = yshift > 0 ? yshift : 0;
  // After the shifts an x is within [-2^15, 2^15), a y within 2^24 and a difference of two y within 2^15 either way:
  // the factors fit 32 bits and only their product needs 64, one widening multiplication on the C3 rather than three.
  int64_t area = 0;
  int last = -1;
  for (uint16_t c = 0; c < numContours; ++c) {
    const int first = last + 1;
    last = contours[c];
    int32_t prevX = static_cast<int32_t>(points[last].x >> xshift);
    int32_t prevY = static_cast<int32_t>(points[last].y >> yshift);
    for (int n = first; n <= last; ++n) {
      const int32_t curX = static_cast<int32_t>(points[n].x >> xshift);
      const int32_t curY = static_cast<int32_t>(points[n].y >> yshift);
      area += static_cast<int64_t>(curY - prevY) * (curX + prevX);
      prevX = curX;
      prevY = curY;
    }
  }
  return area > 0 ? Orientation::PostScript : area < 0 ? Orientation::TrueType : Orientation::None;
}

// FT_Outline_EmboldenXY: every point moves outwards along the bisector of its two edges, by half the strength on each
// axis, less where the edges are short or the turn is sharp, and the whole outline by half the strength up and to the
// right, so the left edge and the baseline stay. False, the outline unchanged, where FreeType returns an error.
bool emboldenXY(FT_Vector* points, const unsigned short* contours, const uint16_t numContours, const uint16_t numPoints,
                int32_t xstrength, int32_t ystrength) {
  xstrength /= 2;
  ystrength /= 2;
  if (xstrength == 0 && ystrength == 0) return true;
  const Orientation orient = orientation(points, contours, numContours, numPoints);
  if (orient == Orientation::None) return numContours == 0;
  int last = -1;
  for (uint16_t c = 0; c < numContours; ++c) {
    const int first = last + 1;
    last = contours[c];
    FT_Vector in{0, 0};
    FT_Vector out{0, 0};
    FT_Vector anchor{0, 0};
    FT_Vector shift{0, 0};
    int32_t lIn = 0;
    int32_t lOut = 0;
    int32_t lAnchor = 0;
    // j cycles through the points; i advances only when points are moved; the anchor k marks the first moved point.
    for (int i = last, j = first, k = -1; j != i && i != k; j = j < last ? j + 1 : first) {
      if (j != k) {
        out.x = points[j].x - points[i].x;
        out.y = points[j].y - points[i].y;
        lOut = static_cast<int32_t>(normLen(&out));
        if (lOut == 0) continue;
      } else {
        out = anchor;
        lOut = lAnchor;
      }
      if (lIn != 0) {
        if (k < 0) {
          k = i;
          anchor = in;
          lAnchor = lIn;
        }
        shift = emboldenShift(in, lIn, out, lOut, orient, xstrength, ystrength);
        for (; i != j; i = i < last ? i + 1 : first) {
          points[i].x += xstrength + shift.x;
          points[i].y += ystrength + shift.y;
        }
      } else {
        i = j;
      }
      in = out;
      lIn = lOut;
    }
  }
  return true;
}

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

// Reads a glyph into the scratch arrays the way FreeType's TrueType loader does when it does not hint: each
// simple glyph's points scaled with FT_MulFix as they are read, each component transformed and then offset
// in 26.6, and the whole outline moved so the left side bearing's phantom point is the origin.
//
// With a `sink` the points go there as they are read, placed already, and the arrays are left alone.
struct Rasterizer::Loader {
  FontBytes& bytes;
  const Face& face;
  int32_t scale;
  FT_Vector* points;
  unsigned short* contours;
  unsigned char* tags;
  uint16_t pointCap;
  uint16_t contourCap;
  PointSink* sink = nullptr;
  int32_t originX = 0;  // the sink's: added to every x last
  uint16_t numPoints = 0;
  uint16_t numContours = 0;
  uint16_t componentLoads = 0;
  bool full = false;     // Unsupported only because the arrays are too small
  bool stopped = false;  // the sink ended the pass

  // Appends `glyph` and reports its phantom point pp1.x: the shift FreeType applies when it is the top glyph,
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
    if (contourCount >= 0) {
      return sink ? streamSimple(cursor, contourCount, placement) : loadSimple(cursor, contourCount);
    }
    if (depth >= kMaxDepth) return Status::Unsupported;
    return loadCompound(cursor, depth, placement, pp1x);
  }

  Status loadSimple(Cursor& cursor, const int16_t count) {
    if (count == 0) return Status::Ok;
    if (count > contourCap - numContours) return tooMany();
    const uint16_t base = numPoints;
    int32_t last = -1;
    for (int16_t i = 0; i < count; ++i) {
      const uint16_t endPoint = cursor.u16();
      if (cursor.overrun || endPoint <= last) return Status::Malformed;  // FreeType: ends must increase
      if (endPoint >= pointCap - base) return tooMany();
      contours[numContours + i] = static_cast<unsigned short>(base + endPoint);
      last = endPoint;
    }
    const uint32_t count32 = static_cast<uint32_t>(last) + 1;
    cursor.take(cursor.u16());  // the instructions
    if (cursor.overrun) return Status::Malformed;

    unsigned char* flags = tags + base;
    for (uint32_t i = 0; i < count32;) {
      const uint8_t flag = cursor.u8();
      flags[i++] = flag;
      if (flag & kRepeat) {
        const uint8_t repeat = cursor.u8();
        if (repeat > count32 - i) return Status::Malformed;  // FreeType: a run past the last point
        for (uint8_t k = 0; k < repeat; ++k) flags[i++] = flag;
      }
      if (cursor.overrun) return Status::Malformed;
    }
    FT_Vector* out = points + base;
    int32_t value = 0;
    for (uint32_t i = 0; i < count32; ++i) {
      if (flags[i] & kXShort) {
        const int32_t delta = cursor.u8();
        value += (flags[i] & kXSameOrPositive) ? delta : -delta;
      } else if (!(flags[i] & kXSameOrPositive)) {
        value += cursor.i16();
      }
      out[i].x = value;
    }
    value = 0;
    for (uint32_t i = 0; i < count32; ++i) {
      if (flags[i] & kYShort) {
        const int32_t delta = cursor.u8();
        value += (flags[i] & kYSameOrPositive) ? delta : -delta;
      } else if (!(flags[i] & kYSameOrPositive)) {
        value += cursor.i16();
      }
      out[i].y = value;
    }
    if (cursor.overrun) return Status::Malformed;
    for (uint32_t i = 0; i < count32; ++i) {
      const int64_t x = mulFixWide(static_cast<int32_t>(out[i].x), scale);
      const int64_t y = mulFixWide(static_cast<int32_t>(out[i].y), scale);
      if (!inRange(x) || !inRange(y)) return Status::Unsupported;
      out[i].x = static_cast<FT_Pos>(x);
      out[i].y = static_cast<FT_Pos>(y);
      flags[i] = (flags[i] & kOnCurve) ? FT_CURVE_TAG_ON : FT_CURVE_TAG_CONIC;
    }
    numContours = static_cast<uint16_t>(numContours + count);
    numPoints = static_cast<uint16_t>(numPoints + count32);
    return Status::Ok;
  }

  Status tooMany() {
    full = true;
    return Status::Unsupported;
  }

  // A simple glyph, a point at a time: its flags, x and y deltas are three runs of bytes, each read at its own place.
  Status streamSimple(Cursor& cursor, const int16_t count, const Placement* placement) {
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
      if (!place(x, y, placement, &px, &py)) return Status::Unsupported;
      if (!sink->point(px, py, (flag & kOnCurve) ? FT_CURVE_TAG_ON : FT_CURVE_TAG_CONIC)) return stop();
      if (i != static_cast<uint32_t>(contourEnd)) continue;
      if (!sink->endContour()) return stop();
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

  // A point in font units to where the arrays would hold it once every component is placed. False past the range.
  bool place(const int32_t x, const int32_t y, const Placement* placement, int32_t* px, int32_t* py) const {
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

      const uint16_t first = numPoints;
      int32_t childPp1x = 0;
      const Status status = load(child, depth + 1, &here, &childPp1x);
      if (status != Status::Ok || stopped) return status;
      if (!sink && (!transform(first, here) || !translate(first, here.dx, here.dy))) return Status::Unsupported;
      if (flags & kUseMyMetrics) *pp1x = childPp1x;
    } while (flags & kMoreComponents);
    return Status::Ok;
  }

  // The array's points from `first` on through the transform; false when one would leave the coordinate range.
  bool transform(const uint16_t first, const Placement& by) {
    if (!by.transformed) return true;
    for (uint16_t i = first; i < numPoints; ++i) {
      const int32_t x = static_cast<int32_t>(points[i].x);
      const int32_t y = static_cast<int32_t>(points[i].y);
      const int64_t tx = mulFixWide(x, by.xx) + mulFixWide(y, by.xy);
      const int64_t ty = mulFixWide(x, by.yx) + mulFixWide(y, by.yy);
      if (!inRange(tx) || !inRange(ty)) return false;
      points[i].x = static_cast<FT_Pos>(tx);
      points[i].y = static_cast<FT_Pos>(ty);
    }
    return true;
  }

  // Moves the points from `first` on; false when one would leave the coordinate range.
  bool translate(const uint16_t first, const int32_t dx, const int32_t dy) {
    if (dx == 0 && dy == 0) return true;
    for (uint16_t i = first; i < numPoints; ++i) {
      const int64_t x = static_cast<int64_t>(points[i].x) + dx;
      const int64_t y = static_cast<int64_t>(points[i].y) + dy;
      if (!inRange(x) || !inRange(y)) return false;
      points[i].x = static_cast<FT_Pos>(x);
      points[i].y = static_cast<FT_Pos>(y);
    }
    return true;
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

ScratchPlan planScratch(const Face& face, const uint32_t maxPpem26_6, const uint32_t poolBytes, const bool emboldened,
                        const bool slanted, const bool fitted) {
  ScratchPlan plan;
  if (face.outlines == Face::Outlines::Cff) {
    // A CFF font's maxp (version 0.5) does not count points or contours: the caps, and the interpreter's state.
    plan.points = kMaxScratchPoints;
    plan.contours = kMaxScratchContours;
    plan.decoderBytes = kCffDecoderBytes;
  } else {
    plan.points = face.maxPoints < kMaxScratchPoints ? face.maxPoints : kMaxScratchPoints;
    plan.contours = face.maxContours < kMaxScratchContours ? face.maxContours : kMaxScratchContours;
  }
  plan.maxPpem26_6 = maxPpem26_6 < kMaxPpem26_6 ? maxPpem26_6 : kMaxPpem26_6;
  const int32_t scale = unitsToPixels(face, plan.maxPpem26_6);
  // head's box at that size, one pixel wider each way for the rounding of compound transforms. FreeType does
  // not trust head's box, so neither side is ever smaller than the em square.
  const int32_t em = ((mulFix(face.unitsPerEm, scale) + 63) >> 6) + 2;
  int32_t width = ((mulFix(face.xMax, scale) + 63) >> 6) - (mulFix(face.xMin, scale) >> 6) + 2;
  int32_t height = ((mulFix(face.yMax, scale) + 63) >> 6) - (mulFix(face.yMin, scale) >> 6) + 2;
  if (emboldened) {
    // Room below the output cap for synthetic bold's growth: twice the strength each way, since a sharp corner
    // reaches past it. At the cap itself there is none; such a glyph is drawn unemboldened (TtfFont::load).
    const Strength grow = emboldenStrength(plan.maxPpem26_6);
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
  plan.poolBytes = poolBytes;
  return plan;
}

Strength emboldenStrength(const uint32_t ppem26_6) {
  // FreeType's strength across (FT_GlyphSlot_Embolden): x_ppem, rounded as FT_Request_Metrics rounds it, times
  // 0x0AAA / 1024, about em/24; none down. With FreeType's vertical strength too, a regular blank pixel of 鬱 書 慶
  // 議 驚 stays blank in 35-57% of cases at 10-14 pt and 66 enclosed counters fill; across only, in 69-91% and none
  // fills. The stems carry the weight, in Latin text too.
  return {static_cast<int32_t>((ppem26_6 + 32) >> 6) * 0x0AAA / 1024, 0};
}

ScratchPlan mergePlans(const ScratchPlan& a, const ScratchPlan& b) {
  ScratchPlan plan;
  plan.points = a.points > b.points ? a.points : b.points;
  plan.contours = a.contours > b.contours ? a.contours : b.contours;
  plan.outputBytes = a.outputBytes > b.outputBytes ? a.outputBytes : b.outputBytes;
  plan.poolBytes = a.poolBytes > b.poolBytes ? a.poolBytes : b.poolBytes;
  plan.maxPpem26_6 = a.maxPpem26_6 > b.maxPpem26_6 ? a.maxPpem26_6 : b.maxPpem26_6;
  plan.decoderBytes = a.decoderBytes > b.decoderBytes ? a.decoderBytes : b.decoderBytes;
  return plan;
}

bool Rasterizer::setPlan(const ScratchPlan& plan) {
  if (plan.points > kMaxScratchPoints || plan.contours > kMaxScratchContours || plan.outputBytes > kMaxOutputBytes ||
      plan.poolBytes < 2048 || plan.poolBytes > kPoolBytesSd || plan.maxPpem26_6 == 0 ||
      plan.maxPpem26_6 > kMaxPpem26_6 || (plan.decoderBytes != 0 && plan.decoderBytes != kCffDecoderBytes)) {
    LOG_ERR("TTF", "scratch plan out of range: %u points, %u contours, %lu output, %lu pool, %lu ppem, %lu decoder",
            plan.points, plan.contours, static_cast<unsigned long>(plan.outputBytes),
            static_cast<unsigned long>(plan.poolBytes), static_cast<unsigned long>(plan.maxPpem26_6),
            static_cast<unsigned long>(plan.decoderBytes));
    return false;
  }
  release();
  // The pool comes first: the block's start is aligned for ftgrays' cells and for the points that follow.
  pointsOffset_ = alignUp(plan.poolBytes, 8);
  contoursOffset_ = pointsOffset_ + plan.points * static_cast<uint32_t>(sizeof(FT_Vector));
  tagsOffset_ = contoursOffset_ + plan.contours * static_cast<uint32_t>(sizeof(unsigned short));
  // The CFF interpreter's state lives in the cell pool, at the block's start (aligned to 8). It is dead once load() has
  // the outline, and the pool is ftgrays' only during rasterize(), which sets it up again each time: the two never need
  // it at once. setPlan() refuses a pool under 2,048 bytes, more than the state takes.
  static_assert(kCffDecoderBytes <= 2048, "the CFF interpreter's state fits the smallest pool");
  // The stem fitter's tables live there too, between load() and rasterize(), after the interpreter is done.
  static_assert(kStemFitScratchBytes <= 2048, "the stem fitter's tables fit the smallest pool");
  decoderOffset_ = 0;
  outputOffset_ = tagsOffset_ + plan.points;
  // An outline the arrays cannot hold is streamed: what it keeps lies before the output, where the arrays and the end
  // of the pool are, and the cells take the rest. Only a pool of 4 KB beside arrays of under about 100 points grows by
  // it.
  const uint32_t state = kStreamStateBytes + plan.decoderBytes;
  if (outputOffset_ < kMinCellPoolBytes + state + 7) outputOffset_ = kMinCellPoolBytes + state + 7;
  streamOffset_ = (outputOffset_ - state) & ~uint32_t{7};
  blockBytes_ = outputOffset_ + plan.outputBytes;
  plan_ = plan;  // last: `plan` may be plan_ itself, as allocate(plan()) passes it
  return true;
}

bool Rasterizer::allocate() {
  if (block_ || blockBytes_ == 0) return block_ != nullptr;  // made already, or nothing planned
  // One block, not one per glyph: a cell pool and outline arrays on the loop task's stack would take 4-10 KB of its
  // 16 KB, and per-glyph allocations would fragment the heap.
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
  numPoints_ = numContours_ = width_ = height_ = 0;
  streamed_ = false;
  if (!block_) return loaded_ = Status::Transient;
  if (ppem26_6 == 0 || ppem26_6 > kMaxPpem26_6) return loaded_ = Status::Unsupported;

  bytes.clearErrors();
  auto* points = reinterpret_cast<FT_Vector*>(block_ + pointsOffset_);
  Loader loader{bytes,
                face,
                unitsToPixels(face, ppem26_6),
                points,
                reinterpret_cast<unsigned short*>(block_ + contoursOffset_),
                block_ + tagsOffset_,
                plan_.points,
                plan_.contours};
  // A CFF glyph fills the same arrays, and the loader holds its size. It is drawn from the glyph's origin, so pp1x,
  // the TrueType outline's shift, stays 0.
  int32_t pp1x = 0;
  Status status = face.outlines == Face::Outlines::Cff
                      ? loadCff(bytes, face, glyph, loader.scale, &loader.numPoints, &loader.numContours, &loader.full)
                      : loader.load(glyph, 0, nullptr, &pp1x);
  if (bytes.ioError()) status = Status::Transient;
  if (status == Status::Ok && bytes.outOfRange()) status = Status::Malformed;
  if (status == Status::Ok && !loader.translate(0, -pp1x, 0)) status = Status::Unsupported;
  if (status == Status::Unsupported && loader.full) status = beginStream(bytes, face, glyph, loader.scale);
  if (status != Status::Ok) return loaded_ = status;
  const uint32_t advance = advance12_4(bytes, face, glyph, ppem26_6);
  if (bytes.ioError()) return loaded_ = Status::Transient;
  if (advance > 0xFFFF) return loaded_ = Status::Unsupported;  // past the 4,095.9 px EpdGlyph::advanceX holds

  metrics->advanceX = static_cast<uint16_t>(advance);
  if (!streamed_) {
    numPoints_ = loader.numPoints;
    numContours_ = loader.numContours;
  }
  left_ = bottom_ = 0;
  ppem_ = ppem26_6;
  return loaded_ = placeBox(metrics);
}

// The streamed outline's points, by the same loader: into `sink`, `pp1x` as load() has it.
Status Rasterizer::walkTrueType(PointSink& sink, int32_t* pp1x) const {
  const StreamState& state = stream();
  Loader loader{*state.bytes, *state.face, state.scale, nullptr, nullptr, nullptr, 0, 0, &sink, state.originX};
  return loader.load(state.glyph, 0, nullptr, pp1x);
}

Status Rasterizer::placeBox(EpdGlyph* metrics) {
  if (numPoints_ == 0) return placeBox(metrics, nullptr);
  if (streamed_) {
    const StreamState& state = stream();
    const FT_BBox box{state.xMin, state.yMin, state.xMax, state.yMax};
    return placeBox(metrics, &box);
  }
  // FreeType's control box.
  const auto* points = reinterpret_cast<const FT_Vector*>(block_ + pointsOffset_);
  FT_BBox box{points[0].x, points[0].y, points[0].x, points[0].y};
  for (uint16_t i = 1; i < numPoints_; ++i) {
    box.xMin = points[i].x < box.xMin ? points[i].x : box.xMin;
    box.yMin = points[i].y < box.yMin ? points[i].y : box.yMin;
    box.xMax = points[i].x > box.xMax ? points[i].x : box.xMax;
    box.yMax = points[i].y > box.yMax ? points[i].y : box.yMax;
  }
  return placeBox(metrics, &box);
}

Status Rasterizer::placeBox(EpdGlyph* metrics, const FT_BBox_* control) {
  auto* points = reinterpret_cast<FT_Vector*>(block_ + pointsOffset_);
  int32_t left = 0;
  int32_t top = 0;
  int32_t width = 0;
  int32_t height = 0;
  if (control) {
    // FreeType's bitmap box for gray rendering: the control box, floored and ceiled to whole pixels.
    left = static_cast<int32_t>(control->xMin >> 6);
    const int32_t bottom = static_cast<int32_t>(control->yMin >> 6);
    top = static_cast<int32_t>((control->yMax + 63) >> 6);
    width = static_cast<int32_t>((control->xMax + 63) >> 6) - left;
    height = top - bottom;
    if (width > 255 || height > 255 || left < INT16_MIN || left > INT16_MAX || top < INT16_MIN || top > INT16_MAX) {
      return Status::Unsupported;
    }
    if (glyphDataBytes(width, height, true) > plan_.outputBytes) {
      // Past the output region: the glyph's own limit at a size the plan was made for; above those sizes the
      // caller must plan again, and nothing is wrong with the glyph.
      return ppem_ > plan_.maxPpem26_6 ? Status::Transient : Status::Unsupported;
    }
    const uint16_t held = streamed_ ? 0 : numPoints_;
    for (uint16_t i = 0; i < held; ++i) {  // the box now starts at (0, 0), as ftgrays' clip box
      points[i].x -= left * 64;
      points[i].y -= bottom * 64;
    }
    left_ = left;
    bottom_ = bottom;
  }
  metrics->width = static_cast<uint8_t>(width);
  metrics->height = static_cast<uint8_t>(height);
  metrics->left = static_cast<int16_t>(left);
  metrics->top = static_cast<int16_t>(top);
  metrics->dataLength = glyphDataBytes(width, height, true);
  width_ = static_cast<uint16_t>(width);
  height_ = static_cast<uint16_t>(height);
  return Status::Ok;
}

void Rasterizer::unbox() {
  auto* points = reinterpret_cast<FT_Vector*>(block_ + pointsOffset_);
  for (uint16_t i = 0; i < numPoints_; ++i) {
    points[i].x += left_ * 64;
    points[i].y += bottom_ * 64;
  }
}

int8_t Rasterizer::orientationNow() const {
  const Orientation orient = streamed_ ? stream().orientation
                                       : orientation(reinterpret_cast<const FT_Vector*>(block_ + pointsOffset_),
                                                     reinterpret_cast<const unsigned short*>(block_ + contoursOffset_),
                                                     numContours_, numPoints_);
  return orient == Orientation::TrueType ? 1 : orient == Orientation::PostScript ? -1 : 0;
}

bool Rasterizer::outlinePoint(const uint16_t i, int32_t* x, int32_t* y) const {
  if (loaded_ != Status::Ok || streamed_ || i >= numPoints_) return false;
  const FT_Vector& point = reinterpret_cast<const FT_Vector*>(block_ + pointsOffset_)[i];
  *x = static_cast<int32_t>(point.x) + left_ * 64;
  *y = static_cast<int32_t>(point.y) + bottom_ * 64;
  return true;
}

Status Rasterizer::slant(EpdGlyph* metrics) {
  if (loaded_ != Status::Ok) return loaded_;
  if (numPoints_ == 0) return Status::Ok;
  // FT_GlyphSlot_Oblique: x += FT_MulFix(y, xy) for every point, from the glyph's origin; the advance stays.
  if (streamed_) {
    const Status status = slantStream();
    return loaded_ = status == Status::Ok ? placeBox(metrics) : status;
  }
  unbox();
  auto* points = reinterpret_cast<FT_Vector*>(block_ + pointsOffset_);
  for (uint16_t i = 0; i < numPoints_; ++i) points[i].x += mulFix(static_cast<int32_t>(points[i].y), kSlant);
  return loaded_ = placeBox(metrics);
}

Status Rasterizer::embolden(const Strength& strength, EpdGlyph* metrics) {
  if (loaded_ != Status::Ok) return loaded_;
  // FT_GlyphSlot_AdjustWeight: a non-zero advance grows by the horizontal strength, whatever became of the outline;
  // an advance that rounds to zero (12.4) stays zero (a joiner, a zero-width space). FreeType tests the 26.6 advance;
  // the two differ only below 1/32 px.
  if (metrics->advanceX != 0) {
    const uint32_t advance = metrics->advanceX + (static_cast<uint32_t>(strength.x) + 2) / 4;
    if (advance > 0xFFFF) return loaded_ = Status::Unsupported;
    metrics->advanceX = static_cast<uint16_t>(advance);
  }
  if (numPoints_ == 0) return Status::Ok;
  if (streamed_) {
    const Status status = emboldenStream(strength);
    return loaded_ = status == Status::Ok ? placeBox(metrics) : status;
  }
  // Back where FreeType has the outline (its orientation reads absolute coordinates), emboldened, boxed again.
  unbox();
  auto* points = reinterpret_cast<FT_Vector*>(block_ + pointsOffset_);
  emboldenXY(points, reinterpret_cast<const unsigned short*>(block_ + contoursOffset_), numContours_, numPoints_,
             strength.x, strength.y);
  return loaded_ = placeBox(metrics);
}

Status Rasterizer::rasterize(uint8_t* dst) {
  if (loaded_ != Status::Ok) return loaded_;
  const uint32_t bytes = glyphDataBytes(width_, height_, true);
  if (bytes == 0) return Status::Ok;
  std::memset(dst, 0, bytes);
  if (streamed_) return rasterizeStream(dst);

  FT_Outline outline{};
  outline.n_contours = numContours_;
  outline.n_points = numPoints_;
  outline.points = reinterpret_cast<FT_Vector*>(block_ + pointsOffset_);
  outline.tags = block_ + tagsOffset_;
  outline.contours = reinterpret_cast<unsigned short*>(block_ + contoursOffset_);
  outline.flags = FT_OUTLINE_NONE;  // nonzero winding, as TrueType and CFF (ftgrays ignores REVERSE_FILL)
  return runGrays(dst, outline, plan_.poolBytes, nullptr);
}

Status Rasterizer::runGrays(uint8_t* dst, const FT_Outline& outline, const uint32_t poolBytes,
                            TTF_Grays_Walk* walk) const {
  SpanSink sink{dst, width_, height_};
  FT_Raster_Params params{};
  params.source = &outline;
  params.flags = FT_RASTER_FLAG_AA | FT_RASTER_FLAG_DIRECT | FT_RASTER_FLAG_CLIP;
  params.gray_spans = packSpans;
  params.user = &sink;
  params.clip_box.xMax = width_;
  params.clip_box.yMax = height_;

  FT_Raster raster = nullptr;
  ttf_grays_raster.raster_new(nullptr, &raster);
  ttf_grays_raster.raster_reset(raster, block_, poolBytes);
  if (walk) ttf_grays_raster.raster_set_mode(raster, TTF_GRAYS_WALK, walk);
  return ttf_grays_raster.raster_render(raster, &params) == 0 ? Status::Ok : Status::Malformed;
}

Status Rasterizer::render(FontBytes& bytes, const Face& face, const uint16_t glyph, const uint32_t ppem26_6,
                          EpdGlyph* metrics) {
  const Status status = load(bytes, face, glyph, ppem26_6, metrics);
  return status == Status::Ok ? rasterize(output()) : status;
}

}  // namespace ttf
