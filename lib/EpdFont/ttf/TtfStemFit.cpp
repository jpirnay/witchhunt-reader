#include "TtfStemFit.h"

#include <cstdint>
#include <cstring>

#include "TtfFixed.h"
#include "TtfGrays.h"
#include "TtfRasterizer.h"

// The stem fitter's steps, design sections 2.3-2.11 (docs/design/stem-fitter.md), as tools/stem-fitter/stemfit.py runs
// them. The axis being fitted is A: `u` is a point's coordinate on it, `v` the other. Every value is 26.6.
namespace ttf {

namespace {

constexpr int32_t kSlope = 14;        // a vector runs along the axis when |dv| >= 14 * (|du| - 1) and |dv| > |du|
constexpr int32_t kMinLen = 64;       // shortest segment, along
constexpr int32_t kMaxDrift = 64;     // widest a segment may wander, across
constexpr int32_t kMinOverlap = 48;   // two segments make a stem when they face each other along at least this
constexpr int32_t kDup = 8;           // two stems whose edges both agree this closely are one stroke
constexpr int32_t kBlueReach = 64;    // a line moves an edge at most this far
constexpr int32_t kXHeightBias = 40;  // a top line's row is (line + 40) & ~63, FreeType's x-height threshold
constexpr int32_t kEdge = 8;          // a flat edge this near the glyph's own top or bottom may become a single
constexpr int32_t kNear = 16;         // a single this near an item's edge is not added
constexpr int32_t kThinMin = 48;      // a stroke under a pixel keeps its width, at least this: one gray row in AA
constexpr int32_t kSoftLow = 22;      // a width's fraction below this is dropped ...
constexpr int32_t kSoftHigh = 42;     // ... from this it is a whole pixel, and between it stays
constexpr int32_t kStdDiv = 6;        // a stem within min(std / 6, 32) of the standard width takes it
constexpr int32_t kStdMax = 32;
constexpr int32_t kTie = 3;           // stems of one glyph whose widths differ by at most this get one fitted width
constexpr int32_t kGapKeep = 16;      // facing stems at least this far apart ...
constexpr int32_t kMinGap = 64;       // ... stay at least a pixel apart
constexpr int32_t kCoordMax = 30000;  // a glyph with a coordinate beyond this either way is not fitted
constexpr uint32_t kBaselineStrength = 1u << 30;  // never dropped
constexpr uint8_t kMaxSegments = 96;
constexpr uint8_t kMaxItems = 48;
constexpr uint8_t kMaxKnots = 2 * kMaxItems + 2;
constexpr uint8_t kNoPartner = 0xFF;
constexpr int8_t kNoClass = 2;  // a zero-length edge, which neither starts nor ends a run

// A run of the control polygon along A (2.3): `pos` across it, `vmin`..`vmax` along. `pol` +1 when the ink is on its
// high side across, as a stem's low edge.
struct Segment {
  int16_t pos;
  int16_t vmin;
  int16_t vmax;
  int8_t pol;
  uint8_t used;  // in a stem
};
static_assert(sizeof(Segment) == 8, "the segment table is 96 x 8 bytes");

constexpr uint8_t kSingle = 1;    // an edge on its own (lo == hi): a flat top or bottom, or near a line
constexpr uint8_t kBaseline = 2;  // the baseline item, never dropped
constexpr uint8_t kHighSide = 4;  // placed by its high edge (a top line's row)

// A stem or a single (2.4-2.9): its edges, its extent along, its widths and where it goes.
struct Item {
  int16_t lo;
  int16_t hi;
  int16_t vmin;
  int16_t vmax;
  int16_t width;   // hi - lo, or the standard width it snapped to
  int16_t fitted;  // the width it is drawn
  int16_t ideal;   // its foot's low edge
  uint8_t flags;
  uint8_t pad;
  uint32_t strength;
};
static_assert(sizeof(Item) == 20, "the item table is 48 x 20 bytes");

// Field by field: at -Os the C3's compiler makes any struct copy over 8 bytes a call to memcpy, some 60 instructions
// for an item against 20 inline. Lists every field of Item.
[[gnu::always_inline]] inline void copyItem(Item& to, const Item& from) {
  to.lo = from.lo;
  to.hi = from.hi;
  to.vmin = from.vmin;
  to.vmax = from.vmax;
  to.width = from.width;
  to.fitted = from.fitted;
  to.ideal = from.ideal;
  to.flags = from.flags;
  to.pad = from.pad;
  to.strength = from.strength;
}

struct Knot {
  int32_t from;  // origin
  int32_t to;    // fitted
};

// The tables in the cell pool: segments, partners and items side by side; the crowding bounds and then the knots where
// the segments were, dead by then.
constexpr uint32_t kSegmentsOffset = 0;
constexpr uint32_t kRegionBytes = kMaxKnots * sizeof(Knot);
static_assert(kRegionBytes >= kMaxSegments * sizeof(Segment) && kRegionBytes >= 2 * kMaxItems * sizeof(int32_t),
              "the knots' region holds the segments and the crowding bounds");
constexpr uint32_t kPartnersOffset = kSegmentsOffset + kRegionBytes;
constexpr uint32_t kItemsOffset = kPartnersOffset + kMaxSegments;
static_assert(kItemsOffset % alignof(Item) == 0, "items aligned");
static_assert(kItemsOffset + kMaxItems * sizeof(Item) == kStemFitScratchBytes, "kStemFitScratchBytes is the layout");

struct Tables {
  explicit Tables(uint8_t* pool)
      : segments(reinterpret_cast<Segment*>(pool + kSegmentsOffset)),
        partners(pool + kPartnersOffset),
        items(reinterpret_cast<Item*>(pool + kItemsOffset)),
        low(reinterpret_cast<int32_t*>(pool + kSegmentsOffset)),
        high(low + kMaxItems),
        knots(reinterpret_cast<Knot*>(pool + kSegmentsOffset)) {}
  Segment* segments;
  uint8_t* partners;
  Item* items;
  int32_t* low;   // 2.9's forward bounds
  int32_t* high;  // ... and backward bounds
  Knot* knots;
};

int32_t absOf(const int32_t v) { return v < 0 ? -v : v; }
int32_t minOf(const int32_t a, const int32_t b) { return a < b ? a : b; }
int32_t maxOf(const int32_t a, const int32_t b) { return a > b ? a : b; }
int32_t roundPixel(const int32_t v) { return (v + 32) & ~63; }
// How near a line or the baseline an edge counts as on it (stemfit.py's tol()).
int32_t toleranceOf(const uint32_t ppem26_6) { return minOf(static_cast<int32_t>(ppem26_6 / 40), 32); }

// 2.13: per shaped script, FreeType's autofit data (afblue.dat, afscript.h) as stemfit.py's SCRIPTS holds it: the
// characters whose tops make the top line (only their flat tops, or any point), and per axis the characters a
// standard width is measured on.
struct ScriptRules {
  const uint16_t* line;
  uint8_t lineCount;
  bool flat;
  const uint16_t* standard[2];
  uint8_t standardCount[2];
};
constexpr uint16_t kDevanagariLine[] = {0x915, 0x928, 0x92E, 0x909, 0x91B, 0x91F, 0x920, 0x921};
constexpr uint16_t kDevanagariStandard[] = {0x920, 0x935, 0x91F};
constexpr uint16_t kBengaliLine[] = {0x985, 0x9A1, 0x9A4, 0x9A8, 0x9AC, 0x9AD, 0x9B2, 0x995};
constexpr uint16_t kBengaliStandard[] = {0x9E6, 0x9EA};
constexpr uint16_t kArabicStandardX[] = {0x644, 0x62D};
constexpr uint16_t kArabicStandardY[] = {0x640};  // tatweel, the join stroke: lam's horizontal is thicker
constexpr uint16_t kMyanmarLine[] = {0x1001, 0x1002, 0x1004, 0x1012, 0x101D, 0x1065, 0x104A, 0x104B};
constexpr uint16_t kMyanmarStandard[] = {0x101D, 0x1004, 0x1002};
constexpr uint8_t kLineChars = 8;  // the most any script has

constexpr ScriptRules kDevanagariRules = {kDevanagariLine, 8, true, {kDevanagariStandard, kDevanagariStandard}, {3, 3}};
constexpr ScriptRules kBengaliRules = {kBengaliLine, 8, true, {kBengaliStandard, kBengaliStandard}, {2, 2}};
constexpr ScriptRules kArabicRules = {nullptr, 0, false, {kArabicStandardX, kArabicStandardY}, {2, 1}};
constexpr ScriptRules kMyanmarRules = {kMyanmarLine, 8, false, {kMyanmarStandard, kMyanmarStandard}, {3, 3}};

const ScriptRules* rulesOf(const FitScript script) {
  switch (script) {
    case FitScript::Devanagari:
      return &kDevanagariRules;
    case FitScript::Bengali:
      return &kBengaliRules;
    case FitScript::Arabic:
      return &kArabicRules;
    case FitScript::Myanmar:
      return &kMyanmarRules;
    case FitScript::Default:
    case FitScript::Shaped:
    case FitScript::Unfitted:
      return nullptr;
  }
  return nullptr;
}

// A point's coordinate on A (`u`) or across it (`v`), chosen once per axis rather than per point.
using Coord = FT_Pos FT_Vector::*;
Coord alongOf(const int axis) { return axis == 0 ? &FT_Vector::x : &FT_Vector::y; }
Coord acrossOf(const int axis) { return axis == 0 ? &FT_Vector::y : &FT_Vector::x; }
[[gnu::always_inline]] inline int32_t at(const FT_Vector& p, const Coord c) { return static_cast<int32_t>(p.*c); }

// +1 or -1 when an edge of this extent (to minus from) runs along A (by its direction), 0 when not, kNoClass when it
// has no length.
[[gnu::always_inline]] inline int8_t edgeClass(const int32_t du, const int32_t dv) {
  if (du == 0 && dv == 0) return kNoClass;
  const int32_t adu = absOf(du);
  const int32_t adv = absOf(dv);
  if (dv != 0 && adv >= kSlope * (adu - 1) && adv > adu) return dv > 0 ? 1 : -1;
  return 0;
}

// A run of edges along A in findSegments(): its class (+1 or -1 along A, 0 across) and the extent of its points.
struct Run {
  int8_t cls;
  int32_t umin;
  int32_t umax;
  int32_t vmin;
  int32_t vmax;
};

// Ends `run`: a segment when it runs along A, long enough and straight enough. False when the table is full. `sign`
// turns its class into the segment's polarity. Inline, so a run lives in registers rather than in a closure.
[[gnu::always_inline]] inline bool closeRun(const Run& run, const int8_t sign, Segment* segments, uint8_t* n) {
  if (run.cls == 0 || run.vmax - run.vmin < kMinLen || run.umax - run.umin > kMaxDrift) return true;
  if (*n == kMaxSegments) return false;
  Segment& segment = segments[(*n)++];
  segment.pos = static_cast<int16_t>((run.umin + run.umax) >> 1);
  segment.vmin = static_cast<int16_t>(run.vmin);
  segment.vmax = static_cast<int16_t>(run.vmax);
  segment.pol = static_cast<int8_t>(run.cls * sign);
  segment.used = 0;
  return true;
}

// 2.3: the segments of every contour. False when there are more than the table holds.
//
// A contour's runs are cut where the class changes, so a run may wrap round its first point. The walk starts at that
// point anyway: the edges up to the first change (the head) belong to the run the contour ends with, which takes in
// their extent when it closes, last, as it would starting at the first change.
bool findSegments(const FT_Vector* points, const unsigned short* ends, const uint16_t numContours, const int axis,
                  const bool trueType, Segment* segments, uint8_t* count) {
  const Coord u = alongOf(axis);
  const Coord v = acrossOf(axis);
  // A low edge (ink on its high side) is a run up the axis for TrueType's x and PostScript's y, down it otherwise.
  const int8_t sign = (axis == 0) == trueType ? 1 : -1;
  uint8_t n = 0;
  uint32_t first = 0;
  for (uint16_t c = 0; c < numContours; ++c) {
    const uint32_t size = static_cast<uint32_t>(ends[c]) + 1 - first;  // load() checked the ends ascend
    const FT_Vector* const contour = points + first;
    first = static_cast<uint32_t>(ends[c]) + 1;
    if (size < 2) continue;
    // The class of the last edge that has a length: the run the first point is in.
    int8_t last = kNoClass;
    for (uint32_t k = size; k-- > 0 && last == kNoClass;) {
      const FT_Vector& to = contour[k + 1 == size ? 0 : k + 1];
      last = edgeClass(at(to, u) - at(contour[k], u), at(to, v) - at(contour[k], v));
    }
    if (last == kNoClass) continue;

    int32_t fromU = at(contour[0], u);
    int32_t fromV = at(contour[0], v);
    Run run = {last, fromU, fromU, fromV, fromV};
    Run head = run;
    bool changed = false;
    for (uint32_t k = 1; k <= size; ++k) {
      const FT_Vector& to = contour[k == size ? 0 : k];
      const int32_t toU = at(to, u);
      const int32_t toV = at(to, v);
      const int8_t cls = edgeClass(toU - fromU, toV - fromV);
      if (cls != kNoClass) {
        if (cls != run.cls) {
          if (!changed) {
            head = run;
            changed = true;
          } else if (!closeRun(run, sign, segments, &n)) {
            return false;
          }
          run = {cls, fromU, fromU, fromV, fromV};  // read only while a run along A is open
        }
        if (run.cls != 0) {
          run.umin = minOf(run.umin, toU);
          run.umax = maxOf(run.umax, toU);
          run.vmin = minOf(run.vmin, toV);
          run.vmax = maxOf(run.vmax, toV);
        }
      }
      fromU = toU;
      fromV = toV;
    }
    if (!changed) continue;  // one class all round: nothing starts or ends
    // The run the walk ends in is the head's: the class of the last edge with a length.
    run.umin = minOf(run.umin, head.umin);
    run.umax = maxOf(run.umax, head.umax);
    run.vmin = minOf(run.vmin, head.vmin);
    run.vmax = maxOf(run.vmax, head.vmax);
    if (!closeRun(run, sign, segments, &n)) return false;
  }
  *count = n;
  return true;
}

int32_t overlap(const Segment& a, const Segment& b) { return minOf(a.vmax, b.vmax) - maxOf(a.vmin, b.vmin); }

// pairStems()'s best partner so far of a segment: how far, and how long they face.
struct Best {
  int32_t distance;
  int32_t facing;
};

// Offers `from` to `to` as its partner: nearest first, then the longest facing, then the first.
[[gnu::always_inline]] inline void offerPartner(uint8_t* partners, Best* best, const uint8_t to, const uint8_t from,
                                                const int32_t distance, const int32_t facing) {
  const uint8_t held = partners[to];
  const Best& b = best[to];
  if (held == kNoPartner || distance < b.distance ||
      (distance == b.distance && (facing > b.facing || (facing == b.facing && from < held)))) {
    partners[to] = from;
    best[to] = {distance, facing};
  }
}

// 2.4: each segment's nearest facing partner of the other polarity; mutual pairs are stems, into `items` in segment
// order. Marks their segments used. At most kMaxSegments / 2 stems, since a segment is in one at most.
uint8_t pairStems(Segment* segments, const uint8_t count, const uint32_t ppem26_6, uint8_t* partners, Item* items) {
  const int32_t thinnest = maxOf(static_cast<int32_t>(ppem26_6 / 64), 16);
  const int32_t widest = maxOf(static_cast<int32_t>(ppem26_6 / 4), 192);
  // A pair is a low edge (+1) below a high edge (-1); its distance and its facing are the same seen from either, so
  // each pair is looked at once, for both. Each segment's best so far lives in the item table, free until the stems
  // are written: its distance and facing, and the low and high edges' indices.
  static_assert(kMaxSegments * (sizeof(Best) + 2) <= kMaxItems * sizeof(Item), "the pairing's tables fit the items'");
  auto* const best = reinterpret_cast<Best*>(items);
  auto* const lows = reinterpret_cast<uint8_t*>(best + kMaxSegments);
  uint8_t* const highs = lows + kMaxSegments;
  uint8_t lowCount = 0;
  uint8_t highCount = 0;
  for (uint8_t i = 0; i < count; ++i) {
    partners[i] = kNoPartner;
    if (segments[i].pol == 1) {
      lows[lowCount++] = i;
    } else {
      highs[highCount++] = i;
    }
  }
  const uint32_t span = static_cast<uint32_t>(widest - thinnest);
  for (uint8_t a = 0; a < lowCount; ++a) {
    const Segment& low = segments[lows[a]];
    const int32_t nearest = low.pos + thinnest;
    for (uint8_t b = 0; b < highCount; ++b) {
      const Segment& high = segments[highs[b]];
      if (static_cast<uint32_t>(high.pos - nearest) > span) continue;  // thinnest <= distance <= widest
      const int32_t facing = overlap(low, high);
      if (facing < kMinOverlap) continue;
      const int32_t distance = high.pos - low.pos;
      offerPartner(partners, best, lows[a], highs[b], distance, facing);
      offerPartner(partners, best, highs[b], lows[a], distance, facing);
    }
  }
  uint8_t n = 0;
  for (uint8_t i = 0; i < count; ++i) {
    const uint8_t j = partners[i];
    if (segments[i].pol != 1 || j == kNoPartner || partners[j] != i) continue;
    Item& stem = items[n++];
    stem = Item{};
    stem.lo = segments[i].pos;
    stem.hi = segments[j].pos;
    stem.vmin = static_cast<int16_t>(minOf(segments[i].vmin, segments[j].vmin));
    stem.vmax = static_cast<int16_t>(maxOf(segments[i].vmax, segments[j].vmax));
    stem.strength = static_cast<uint32_t>(overlap(segments[i], segments[j]));
    segments[i].used = segments[j].used = 1;
  }
  return n;
}

// Stable insertion sort: the tables hold 48 items at most, and the order of equals is part of the result. An item
// already in place is not copied.
template <typename Before>
void sortItems(Item* items, const uint8_t count, Before before) {
  for (uint8_t i = 1; i < count; ++i) {
    if (!before(items[i], items[i - 1])) continue;
    Item item;
    copyItem(item, items[i]);
    uint8_t k = i;
    do {
      copyItem(items[k], items[k - 1]);
      --k;
    } while (k > 0 && before(item, items[k - 1]));
    copyItem(items[k], item);
  }
}

// 2.5: strongest first, a stem that overlaps a kept one merges into it when both its edges agree, else goes. The kept
// ones end up at the front, by their low edge.
uint8_t selectStems(Item* items, const uint8_t count) {
  sortItems(items, count, [](const Item& a, const Item& b) {
    if (a.strength != b.strength) return a.strength > b.strength;
    return a.lo != b.lo ? a.lo < b.lo : a.hi < b.hi;
  });
  uint8_t kept = 0;
  for (uint8_t k = 0; k < count; ++k) {
    const Item& stem = items[k];  // kept <= k: what is written below is before it, or it
    Item* over = nullptr;
    for (uint8_t m = 0; m < kept && !over; ++m) {
      if (stem.lo < items[m].hi && items[m].lo < stem.hi) over = &items[m];
    }
    if (!over) {
      if (kept != k) copyItem(items[kept], stem);
      ++kept;
    } else if (absOf(stem.lo - over->lo) <= kDup && absOf(stem.hi - over->hi) <= kDup) {
      over->vmin = static_cast<int16_t>(minOf(over->vmin, stem.vmin));
      over->vmax = static_cast<int16_t>(maxOf(over->vmax, stem.vmax));
      over->strength += stem.strength;
    }
  }
  sortItems(items, kept, [](const Item& a, const Item& b) { return a.lo < b.lo; });
  return kept;
}

// 2.7: a stroke under a pixel keeps its width, but at least kThinMin; above, the fraction is dropped below kSoftLow,
// made a whole pixel from kSoftHigh, and kept between.
int32_t fittedWidth(const int32_t width) {
  if (width < 64) return maxOf(width, kThinMin);
  const int32_t fraction = width & 63;
  if (fraction < kSoftLow) return width - fraction;
  if (fraction >= kSoftHigh) return width - fraction + 64;
  return width;
}

int32_t footOf(const Item& item) { return (item.fitted + 63) & ~63; }

struct TopLine {
  int32_t pos;
  int32_t row;
};

// Fits axis A of the outline in place, whose extent on A is umin..umax. Leaves it alone where stemfit.py's fit_axis()
// returns a reason.
void fitAxis(FT_Vector* points, const unsigned short* ends, const uint16_t numContours, const uint16_t numPoints,
             const int axis, const int32_t umin, const int32_t umax, const bool trueType, const uint32_t ppem26_6,
             const int32_t standard, const TopLine* tops, const uint8_t topCount, const Tables& t) {
  uint8_t segmentCount = 0;
  if (!findSegments(points, ends, numContours, axis, trueType, t.segments, &segmentCount) || segmentCount == 0) {
    return;
  }
  uint8_t count = selectStems(t.items, pairStems(t.segments, segmentCount, ppem26_6, t.partners, t.items));
  const Coord u = alongOf(axis);
  const int32_t tolerance = toleranceOf(ppem26_6);
  const auto nearItem = [&](const int32_t pos) {
    for (uint8_t k = 0; k < count; ++k) {
      if (t.items[k].lo - kNear <= pos && pos <= t.items[k].hi + kNear) return true;
    }
    return false;
  };

  if (axis == 1) {  // 2.6: singles, then the baseline
    for (uint8_t s = 0; s < segmentCount; ++s) {
      const Segment& seg = t.segments[s];
      if (seg.used) continue;
      bool want = (seg.pol == 1 && seg.pos - umin <= kEdge) || (seg.pol == -1 && umax - seg.pos <= kEdge) ||
                  (seg.pol == 1 && absOf(seg.pos) <= tolerance);
      for (uint8_t l = 0; l < topCount && !want; ++l) want = seg.pol == -1 && absOf(seg.pos - tops[l].pos) <= tolerance;
      if (!want || nearItem(seg.pos)) continue;
      if (count == kMaxItems) return;
      Item& single = t.items[count++];
      single = Item{};
      single.lo = single.hi = seg.pos;
      single.vmin = seg.vmin;
      single.vmax = seg.vmax;
      single.strength = static_cast<uint32_t>(seg.vmax - seg.vmin);
      single.flags = kSingle;
    }
    if (!nearItem(0)) {
      if (count == kMaxItems) return;
      Item& base = t.items[count++];
      base = Item{};
      base.strength = kBaselineStrength;
      base.flags = kSingle | kBaseline;
    }
    sortItems(t.items, count, [](const Item& a, const Item& b) { return a.lo != b.lo ? a.lo < b.lo : a.hi < b.hi; });
    // One single per place: a single at the previous item's high edge goes.
    uint8_t kept = 0;
    int32_t previousHigh = 0;
    for (uint8_t k = 0; k < count; ++k) {
      const Item& item = t.items[k];  // kept <= k, as in selectStems()
      const int32_t high = item.hi;
      if (k == 0 || item.lo != item.hi || item.lo != previousHigh) {
        if (kept != k) copyItem(t.items[kept], item);
        ++kept;
      }
      previousHigh = high;
    }
    count = kept;
  }
  if (count == 0) return;

  // 2.7: widths. A stem near the standard width takes it; stems whose widths tie take the first one's fitted width.
  for (uint8_t k = 0; k < count; ++k) {
    Item& item = t.items[k];
    int32_t width = item.hi - item.lo;
    if (width > 0 && standard > 0 && absOf(width - standard) <= minOf(standard / kStdDiv, kStdMax)) width = standard;
    item.width = static_cast<int16_t>(width);
    int32_t fitted = 0;
    if (width != 0) {
      fitted = fittedWidth(width);
      for (uint8_t m = 0; m < k; ++m) {
        if (t.items[m].width > 0 && absOf(t.items[m].width - width) <= kTie) {
          fitted = t.items[m].fitted;
          break;
        }
      }
    }
    item.fitted = static_cast<int16_t>(fitted);
  }

  // 2.8: places. The low edge on the grid (a fraction of the width, a gray column above or right of it), a bottom on
  // the baseline, or the top edge on a top line's row.
  for (uint8_t k = 0; k < count; ++k) {
    Item& item = t.items[k];
    item.ideal = static_cast<int16_t>(roundPixel(item.lo));
    if (axis != 1) continue;
    if (absOf(item.lo) <= tolerance) {  // on the baseline (a low edge at +32 would round a row up)
      item.ideal = 0;
      continue;
    }
    for (uint8_t l = 0; l < topCount; ++l) {
      if (absOf(item.hi - tops[l].pos) <= tolerance && absOf(tops[l].row - item.hi) <= kBlueReach) {
        item.ideal = static_cast<int16_t>(tops[l].row - footOf(item));
        item.flags |= kHighSide;
        break;
      }
    }
  }

  // 2.9: crowding. Where the stems cannot all keep a pixel between facing ones, the weakest goes, until they can.
  for (;;) {
    const auto gapAfter = [&](const uint8_t k) {
      const Item& a = t.items[k];
      const Item& b = t.items[k + 1];
      const bool facing = a.lo != a.hi && b.lo != b.hi && minOf(a.vmax, b.vmax) - maxOf(a.vmin, b.vmin) > 0;
      return facing && b.lo - a.hi >= kGapKeep ? kMinGap : 0;
    };
    t.high[count - 1] = t.items[count - 1].ideal;
    for (uint8_t k = count - 1; k-- > 0;) {
      t.high[k] = minOf(t.items[k].ideal, t.high[k + 1] - footOf(t.items[k]) - gapAfter(k));
    }
    t.low[0] = t.items[0].ideal;
    for (uint8_t k = 1; k < count; ++k) {
      t.low[k] = maxOf(t.items[k].ideal, t.low[k - 1] + footOf(t.items[k - 1]) + gapAfter(k - 1));
    }
    uint8_t victim = kMaxItems;
    bool conflict = false;
    for (uint8_t k = 0; k < count; ++k) {
      if (t.low[k] <= t.high[k]) continue;
      conflict = true;
      if (t.items[k].flags & kBaseline) continue;
      if (victim == kMaxItems || t.items[k].strength < t.items[victim].strength) victim = k;
    }
    if (!conflict) break;
    if (victim == kMaxItems) return;  // only the baseline conflicts
    std::memmove(&t.items[victim], &t.items[victim + 1], (count - victim - 1) * sizeof(Item));
    --count;
  }

  // 2.10: knots, each edge's origin and its fitted place, and pins at the outline's ends.
  uint8_t knots = 0;
  for (uint8_t k = 0; k < count; ++k) {
    const Item& item = t.items[k];
    const int32_t low = item.ideal + ((item.flags & kHighSide) ? footOf(item) - item.fitted : 0);
    t.knots[knots++] = {item.lo, low};
    if (item.hi != item.lo) t.knots[knots++] = {item.hi, low + item.fitted};
  }
  if (umin < t.knots[0].from) {
    const Knot first = t.knots[0];
    int32_t to = minOf(umin, first.to - ((first.from - umin) >> 1));
    if (axis == 1 && absOf(umin) <= tolerance) to = minOf(0, first.to);  // the baseline
    std::memmove(&t.knots[1], &t.knots[0], knots * sizeof(Knot));
    t.knots[0] = {umin, to};
    ++knots;
  }
  if (umax > t.knots[knots - 1].from) {
    const Knot last = t.knots[knots - 1];
    int32_t to = maxOf(umax, last.to + ((umax - last.from) >> 1));
    if (axis == 1) {
      bool pinned = false;
      int32_t row = 0;
      for (uint8_t l = 0; l < topCount; ++l) {  // the last line that matches
        if (absOf(umax - tops[l].pos) <= tolerance) {
          pinned = true;
          row = tops[l].row;
        }
      }
      if (pinned) to = maxOf(row, last.to);
    }
    t.knots[knots++] = {umax, to};
  }
  // Origins non-decreasing (two stems that touch share one), and so the places: else the map would fold.
  for (uint8_t k = 1; k < knots; ++k) {
    if (t.knots[k].from < t.knots[k - 1].from || t.knots[k].to < t.knots[k - 1].to) return;
  }
  // Within 2^15 both ways, the interpolation below stays in 32 bits. A glyph that fits 255 px always is.
  if (t.knots[knots - 1].from - t.knots[0].from > 32767 || t.knots[knots - 1].to - t.knots[0].to > 32767) return;

  // 2.11: one monotone piecewise-linear map, every point. Points along a contour mostly stay in one knot interval or
  // move to the next, so the interval is held until a point leaves it and the search steps from there. A point on its
  // upper knot (most, on straight strokes) goes to that knot's place; elsewhere the division is a multiplication by the
  // interval's reciprocal (the item table, dead now), corrected to the exact quotient.
  const Knot* knot = t.knots;
  auto* const reciprocal = reinterpret_cast<uint32_t*>(t.items);
  static_assert(kMaxKnots * sizeof(uint32_t) <= kMaxItems * sizeof(Item), "the reciprocals fit the items' table");
  for (uint8_t k = 1; k < knots; ++k) {
    // 2 * den >= 2 when the interval has points: ceil(2^32 / d), or 2^32 / d for a power of two; else unused.
    const uint32_t d = 2 * static_cast<uint32_t>(knot[k].from - knot[k - 1].from);
    reciprocal[k] = d != 0 ? UINT32_MAX / d + 1 : 0;
  }
  const int32_t firstFrom = knot[0].from;
  const int32_t firstShift = knot[0].to - knot[0].from;
  const int32_t lastFrom = knot[knots - 1].from;
  const int32_t lastShift = knot[knots - 1].to - knot[knots - 1].from;
  uint8_t last = 1;  // the interval (last - 1, last]; empty until the first point inside
  int32_t aFrom = firstFrom;
  int32_t aTo = 0;
  int32_t bFrom = firstFrom;
  int32_t bTo = 0;
  uint32_t m = 0;
  for (uint16_t i = 0; i < numPoints; ++i) {
    const int32_t from = at(points[i], u);
    int32_t to = 0;
    if (from <= firstFrom) {
      to = from + firstShift;
    } else if (from >= lastFrom) {
      to = from + lastShift;
    } else {
      if (from > bFrom || from <= aFrom) {
        // The first knot k >= 1 with from <= its origin; then the one before lies below. Both loops stop: knot 0 lies
        // below `from` and the last knot above it.
        while (knot[last].from < from) ++last;
        while (knot[last - 1].from >= from) --last;
        aFrom = knot[last - 1].from;
        aTo = knot[last - 1].to;
        bFrom = knot[last].from;
        bTo = knot[last].to;
        m = reciprocal[last];
      }
      if (from == bFrom) {
        to = bTo;  // the quotient below is bTo - aTo exactly
      } else {
        // x / d rounded half up, x = 2 * num + den < 2^31 + 2^15 within the 2^15 spans checked above. The product's
        // high word is the quotient or one above it (m = ceil(2^32 / d) < 2^32 / d + 1, x < 2^32).
        const uint32_t num = static_cast<uint32_t>(from - aFrom) * static_cast<uint32_t>(bTo - aTo);
        const uint32_t den = static_cast<uint32_t>(bFrom - aFrom);
        const uint32_t x = 2 * num + den;
        const uint32_t d = 2 * den;
        uint32_t q = static_cast<uint32_t>((static_cast<uint64_t>(x) * m) >> 32);
        if (q * d > x) --q;
        to = aTo + static_cast<int32_t>(q);
      }
    }
    points[i].*u = to;
  }
}

}  // namespace

FitScript fitScriptOf(const uint32_t codepoint) {
  const auto in = [codepoint](const uint32_t first, const uint32_t last) {
    return codepoint >= first && codepoint <= last;
  };
  if (in(0x0900, 0x097F) || in(0xA8E0, 0xA8FF)) return FitScript::Devanagari;
  if (in(0x0980, 0x09FF)) return FitScript::Bengali;
  // Arabic, its supplement and extensions, and both presentation-form blocks.
  if (in(0x0600, 0x06FF) || in(0x0750, 0x077F) || in(0x0870, 0x08FF) || in(0xFB50, 0xFDFF) || in(0xFE70, 0xFEFF)) {
    return FitScript::Arabic;
  }
  if (in(0x1000, 0x109F) || in(0xA9E0, 0xA9FF) || in(0xAA60, 0xAA7F)) return FitScript::Myanmar;
  if (in(0x0A00, 0x0DFF)) return FitScript::Unfitted;  // the other Indic scripts: headlines and marks not measured
  return FitScript::Default;
}

StemFitReferences stemFitLines(const Face& face, const uint32_t ppem26_6) {
  StemFitReferences references;
  const int32_t scale = unitsToPixels(face, ppem26_6);
  constexpr int32_t kLineMax = INT16_MAX - 63;  // the line and its row in 16 bits
  if (face.xHeight > 0 && mulFix(face.xHeight, scale) <= kLineMax) {
    references.hasXHeight = true;
    references.xHeight = static_cast<int16_t>(mulFix(face.xHeight, scale));
    references.xHeightRow = static_cast<int16_t>((references.xHeight + kXHeightBias) & ~63);
  }
  if (face.capHeight > 0 && mulFix(face.capHeight, scale) <= kLineMax) {
    references.hasCapHeight = true;
    references.capHeight = static_cast<int16_t>(mulFix(face.capHeight, scale));
    references.capRow = static_cast<int16_t>((references.capHeight + kXHeightBias) & ~63);
  }
  return references;
}

bool shapedScriptOf(FontBytes& bytes, const Face& face, FitScript* script) {
  // A face maps a script when it maps any of the characters its rules read. The shaped scripts without rules count
  // too, by their KA (Sinhala's KAYANNA): their glyph keys would otherwise be fitted by another script's lines.
  constexpr FitScript kScripts[] = {FitScript::Devanagari, FitScript::Bengali, FitScript::Arabic, FitScript::Myanmar};
  constexpr uint16_t kUnfitted[] = {0x0A15, 0x0A95, 0x0B15, 0x0B95, 0x0C15, 0x0C95, 0x0D15, 0x0D9A};
  uint8_t found = 0;
  *script = FitScript::Default;
  for (const FitScript candidate : kScripts) {
    const ScriptRules& rules = *rulesOf(candidate);
    bool maps = false;
    const auto look = [&](const uint16_t* chars, const uint8_t count) {
      for (uint8_t k = 0; k < count && !maps; ++k) maps = glyphIndex(bytes, face, chars[k]) != 0;
    };
    look(rules.line, rules.lineCount);
    look(rules.standard[0], rules.standardCount[0]);
    look(rules.standard[1], rules.standardCount[1]);
    if (bytes.ioError()) return false;
    if (maps) {
      ++found;
      *script = candidate;
    }
  }
  for (uint8_t k = 0; k < sizeof kUnfitted / sizeof kUnfitted[0] && found < 2; ++k) {
    if (glyphIndex(bytes, face, kUnfitted[k]) != 0) ++found;
    if (bytes.ioError()) return false;
  }
  if (found != 1) *script = FitScript::Default;
  return true;
}

Status Rasterizer::fit(const StemFitReferences& references, const bool fitX, EpdGlyph* metrics) {
  if (loaded_ != Status::Ok) return loaded_;
  if (numPoints_ == 0 || ppem_ > kStemFitMaxPpem26_6) return Status::Ok;
  // At the glyph's origin, where the lines and the grid are (unbox()), and the outline's extent there, in one pass.
  auto* points = reinterpret_cast<FT_Vector*>(block_ + pointsOffset_);
  const FT_Pos dx = left_ * 64;
  const FT_Pos dy = bottom_ * 64;
  FT_Pos xMin = points[0].x + dx;
  FT_Pos yMin = points[0].y + dy;
  FT_Pos xMax = xMin;
  FT_Pos yMax = yMin;
  for (uint16_t i = 0; i < numPoints_; ++i) {
    const FT_Pos x = points[i].x += dx;
    const FT_Pos y = points[i].y += dy;
    xMin = x < xMin ? x : xMin;
    xMax = x > xMax ? x : xMax;
    yMin = y < yMin ? y : yMin;
    yMax = y > yMax ? y : yMax;
  }
  if (references.marksFollow && references.hasXHeight && yMin >= references.xHeight - toleranceOf(ppem_)) {
    // 2.13: a glyph wholly above the script's top line (a vowel sign or a mark over the headline) moves with the line,
    // as a whole. GPOS placed it against its base's unfitted top, which the line moves by just as much.
    const int32_t shift = references.xHeightRow - references.xHeight;
    for (uint16_t i = 0; i < numPoints_; ++i) points[i].y += shift;
    return loaded_ = placeBox(metrics);
  }
  // Every table entry fits 16 bits.
  const bool inRange = xMin >= -kCoordMax && xMax <= kCoordMax && yMin >= -kCoordMax && yMax <= kCoordMax;
  const int8_t orientation = inRange ? orientationNow() : 0;
  if (orientation != 0) {
    TopLine tops[2];
    uint8_t topCount = 0;
    if (references.hasXHeight) tops[topCount++] = {references.xHeight, references.xHeightRow};
    if (references.hasCapHeight) tops[topCount++] = {references.capHeight, references.capRow};
    const auto* ends = reinterpret_cast<const unsigned short*>(block_ + contoursOffset_);
    const Tables tables(block_);
    const bool trueType = orientation > 0;
    // x first: y then sees the fitted columns.
    // The x fit leaves y and its extent as they are.
    if (fitX) {
      fitAxis(points, ends, numContours_, numPoints_, 0, static_cast<int32_t>(xMin), static_cast<int32_t>(xMax),
              trueType, ppem_, references.stdWidth[0], tops, 0, tables);
    }
    fitAxis(points, ends, numContours_, numPoints_, 1, static_cast<int32_t>(yMin), static_cast<int32_t>(yMax), trueType,
            ppem_, references.stdWidth[1], tops, topCount, tables);
  }
  return loaded_ = placeBox(metrics);
}

int16_t Rasterizer::measuredWidth(const int axis) {
  const int8_t orientation = orientationNow();
  if (orientation == 0) return 0;
  // On the boxed outline: a move by whole pixels changes no width.
  const auto* points = reinterpret_cast<const FT_Vector*>(block_ + pointsOffset_);
  const auto* ends = reinterpret_cast<const unsigned short*>(block_ + contoursOffset_);
  const Tables tables(block_);
  uint8_t segmentCount = 0;
  if (!findSegments(points, ends, numContours_, axis, orientation > 0, tables.segments, &segmentCount)) return 0;
  const uint8_t stems = pairStems(tables.segments, segmentCount, ppem_, tables.partners, tables.items);
  const Item* strongest = nullptr;  // the first of the strongest
  for (uint8_t k = 0; k < stems; ++k) {
    if (!strongest || tables.items[k].strength > strongest->strength) strongest = &tables.items[k];
  }
  return strongest ? static_cast<int16_t>(strongest->hi - strongest->lo) : 0;
}

bool Rasterizer::measuredTop(const bool flat, int32_t* top) {
  const auto* points = reinterpret_cast<const FT_Vector*>(block_ + pointsOffset_);
  int32_t highest = 0;
  bool found = false;
  if (!flat) {
    highest = static_cast<int32_t>(points[0].y);
    for (uint16_t i = 1; i < numPoints_; ++i) highest = maxOf(highest, static_cast<int32_t>(points[i].y));
    found = true;
  } else {
    const int8_t orientation = orientationNow();
    const Tables tables(block_);
    uint8_t segmentCount = 0;
    const auto* ends = reinterpret_cast<const unsigned short*>(block_ + contoursOffset_);
    if (orientation != 0 &&
        findSegments(points, ends, numContours_, 1, orientation > 0, tables.segments, &segmentCount)) {
      for (uint8_t s = 0; s < segmentCount; ++s) {
        if (tables.segments[s].pol != -1) continue;  // a top edge: ink below it
        highest = found ? maxOf(highest, tables.segments[s].pos) : tables.segments[s].pos;
        found = true;
      }
    }
  }
  // The boxed outline's rows are counted from its bottom; the lines from the baseline.
  *top = highest + bottom_ * 64;
  return found;
}

Status Rasterizer::measureScript(FontBytes& bytes, const Face& face, const uint32_t ppem26_6, const bool bold,
                                 FitScript script, StemFitReferences* references) {
  *references = StemFitReferences{};
  if (script == FitScript::Shaped && !shapedScriptOf(bytes, face, &script)) return Status::Transient;
  const ScriptRules* const rules = rulesOf(script);
  if (!rules) {
    references->fits = false;  // a face of no fitted script, or of several: its shaped glyphs stay as drawn
    return Status::Ok;
  }
  // Loads `codepoint` as the style draws it. Ok: loaded; Unsupported: the face lacks it or it does not load.
  const auto loadChar = [&](const uint16_t codepoint) {
    const uint16_t glyph = glyphIndex(bytes, face, codepoint);
    if (bytes.ioError()) return Status::Transient;
    if (glyph == 0) return Status::Unsupported;
    EpdGlyph metrics{};
    Status loaded = load(bytes, face, glyph, ppem26_6, &metrics);
    if (loaded == Status::Ok && bold) loaded = embolden(emboldenStrength(ppem26_6), &metrics);
    if (loaded == Status::Ok && numPoints_ == 0) return Status::Unsupported;
    return loaded == Status::Ok || loaded == Status::Transient ? loaded : Status::Unsupported;
  };
  // Per axis: the strongest stem of the first standard character that loads, else of the first line character. When
  // both axes read the same characters, both widths come from one load.
  const bool shared = rules->standard[0] == rules->standard[1] && rules->standardCount[0] == rules->standardCount[1];
  bool measured = false;  // the outline loaded last is the x axis's character
  for (int axis = 0; axis < 2; ++axis) {
    if (axis == 1 && shared) {
      if (measured) references->stdWidth[1] = measuredWidth(1);
      break;
    }
    measured = false;
    for (int pass = 0; pass < 2 && !measured; ++pass) {
      const uint16_t* chars = pass == 0 ? rules->standard[axis] : rules->line;
      const uint8_t count = pass == 0 ? rules->standardCount[axis] : rules->lineCount;
      for (uint8_t k = 0; k < count && !measured; ++k) {
        const Status loaded = loadChar(chars[k]);
        if (loaded == Status::Transient) return loaded;
        if (loaded != Status::Ok) continue;
        references->stdWidth[axis] = measuredWidth(axis);
        measured = true;
      }
    }
  }
  // The top line: the median of the line characters' tops (FreeType's flats[num_flats / 2] after a sort).
  int32_t tops[kLineChars];
  uint8_t topCount = 0;
  for (uint8_t k = 0; k < rules->lineCount; ++k) {
    const Status loaded = loadChar(rules->line[k]);
    if (loaded == Status::Transient) return loaded;
    if (loaded != Status::Ok) continue;
    int32_t top = 0;
    if (!measuredTop(rules->flat, &top)) continue;
    uint8_t at = topCount++;
    for (; at > 0 && tops[at - 1] > top; --at) tops[at] = tops[at - 1];
    tops[at] = top;
  }
  constexpr int32_t kLineMax = INT16_MAX - 63;  // the line and its row in 16 bits
  if (topCount > 0 && tops[topCount / 2] <= kLineMax && tops[topCount / 2] >= INT16_MIN) {
    references->hasXHeight = true;
    references->xHeight = static_cast<int16_t>(tops[topCount / 2]);
    references->xHeightRow = static_cast<int16_t>((tops[topCount / 2] + kXHeightBias) & ~63);
    references->marksFollow = true;
  }
  return Status::Ok;
}

void Rasterizer::measureStemFit(StemFitReferences* references) {
  if (loaded_ != Status::Ok || numPoints_ == 0) return;
  // On the boxed outline: a move by whole pixels changes no width. The top of 'o' is counted from the baseline.
  const auto* points = reinterpret_cast<const FT_Vector*>(block_ + pointsOffset_);
  int32_t top = static_cast<int32_t>(points[0].y);
  for (uint16_t i = 1; i < numPoints_; ++i) top = maxOf(top, static_cast<int32_t>(points[i].y));
  top += bottom_ * 64;
  for (int axis = 0; axis < 2; ++axis) references->stdWidth[axis] = measuredWidth(axis);
  // FreeType takes the x-height row from the round letters' overshoot (af_latin_metrics_scale_dim): Merriweather at
  // 14 pt has every x-height top on row 17 that way, on row 16 from OS/2's flat x-height.
  if (references->hasXHeight && top > 0 && absOf(top - references->xHeight) <= 64) {
    references->xHeightRow = static_cast<int16_t>((top + kXHeightBias) & ~63);
  }
}

}  // namespace ttf
