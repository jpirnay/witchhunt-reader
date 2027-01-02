// Synthetic bold's outline direction (spec 7.2): book fonts come in either one, and the growth is outwards in both.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "TtfBuilder.h"
#include "TtfRasterizer.h"
#include "TtfTestUtil.h"

using namespace ttf;
using namespace ttf_test;

namespace {

struct Drawn {
  EpdGlyph metrics{};
  uint32_t ink = 0;  // the sum of the 2-bit values
};

class TtfEmbolden : public ::testing::Test {
 protected:
  void SetUp() override {
    Font font;
    Glyph notdef;
    notdef.contours = {rect(0, 0, 64, 64)};
    std::vector<Point> clockwise = rect(100, 0, 500, 700);
    std::reverse(clockwise.begin(), clockwise.end());
    Glyph trueTypeRing;  // the outer contour clockwise, the inner counter-clockwise
    trueTypeRing.contours = {clockwise, rect(200, 100, 400, 600)};
    std::vector<Point> inner = rect(200, 100, 400, 600);
    std::reverse(inner.begin(), inner.end());
    Glyph cffRing;  // the outer contour counter-clockwise, the inner clockwise
    cffRing.contours = {rect(100, 0, 500, 700), inner};
    Glyph flat;  // two points: an area of 0, which FreeType cannot orient
    flat.contours = {{{100, 0, true}, {500, 700, true}}};
    Glyph zeroWidth;  // an advance of 0 with an outline, as a joiner some fonts draw
    zeroWidth.advance = 0;
    zeroWidth.contours = {rect(100, 0, 500, 700)};
    font.glyphs = {notdef, trueTypeRing, cffRing, flat, zeroWidth};
    data = buildFont(font);
    bytes = FontBytes(data.data(), static_cast<uint32_t>(data.size()));
    ASSERT_EQ(FaceStatus::Ok, parseFace(bytes, &face));
    ppem = ppemFromPoints(40);
    strength = emboldenStrength(ppem);
    ASSERT_TRUE(rasterizer.allocate(planScratch(face, ppem)));
  }

  Drawn draw(const uint16_t glyph, const bool bold) {
    Drawn out;
    Status status = rasterizer.load(bytes, face, glyph, ppem, &out.metrics);
    if (status == Status::Ok && bold) status = rasterizer.embolden(strength, &out.metrics);
    if (status == Status::Ok) status = rasterizer.rasterize(rasterizer.output());
    EXPECT_EQ(Status::Ok, status) << "glyph " << glyph;
    const uint32_t pixels = static_cast<uint32_t>(out.metrics.width) * out.metrics.height;
    for (uint32_t p = 0; p < pixels; ++p) out.ink += (rasterizer.output()[p >> 2] >> (6 - 2 * (p & 3))) & 3;
    return out;
  }

  std::vector<uint8_t> data;
  FontBytes bytes;
  Face face;
  Rasterizer rasterizer;
  uint32_t ppem = 0;
  Strength strength;
};

}  // namespace

TEST_F(TtfEmbolden, AnOutlineOfEitherDirectionGrowsOutwards) {
  Drawn bolds[2];
  for (const uint16_t glyph : {1, 2}) {
    SCOPED_TRACE(glyph);
    const Drawn regular = draw(glyph, false);
    EXPECT_EQ(34, regular.metrics.width);
    EXPECT_EQ(59, regular.metrics.height);
    EXPECT_EQ(8, regular.metrics.left);
    EXPECT_EQ(59, regular.metrics.top);
    const Drawn bold = draw(glyph, true);
    EXPECT_EQ(34 + 4, bold.metrics.width);               // grown across by the strength (221/64 px)
    EXPECT_EQ(regular.metrics.left, bold.metrics.left);  // the left side bearing stays
    EXPECT_GT(bold.ink, regular.ink);
    bolds[glyph - 1] = bold;
  }
  // The two rings: the same box once emboldened.
  EXPECT_EQ(bolds[0].metrics.width, bolds[1].metrics.width);
  EXPECT_EQ(bolds[0].metrics.height, bolds[1].metrics.height);
  EXPECT_EQ(bolds[0].metrics.left, bolds[1].metrics.left);
  EXPECT_EQ(bolds[0].metrics.top, bolds[1].metrics.top);
}

TEST_F(TtfEmbolden, AnOutlineWithNoOrientationStaysAsItIsButItsAdvanceGrows) {
  const Drawn flat = draw(3, false);
  const Drawn flatBold = draw(3, true);
  EXPECT_EQ(flat.metrics.width, flatBold.metrics.width);
  EXPECT_EQ(flat.metrics.height, flatBold.metrics.height);
  EXPECT_EQ(flat.metrics.left, flatBold.metrics.left);
  EXPECT_EQ(flat.metrics.top, flatBold.metrics.top);
  EXPECT_EQ(flat.metrics.advanceX + (strength.x + 2) / 4, flatBold.metrics.advanceX);
}

TEST_F(TtfEmbolden, AZeroAdvanceStaysZero) {
  // FT_GlyphSlot_AdjustWeight grows an advance only when it is not zero: a zero-width glyph stays zero-width.
  const Drawn regular = draw(4, false);
  const Drawn bold = draw(4, true);
  EXPECT_EQ(0, regular.metrics.advanceX);
  EXPECT_EQ(0, bold.metrics.advanceX);
  EXPECT_GT(bold.metrics.width, regular.metrics.width);
}

TEST(TtfStrength, AWeightStepIsHalfAPixelAtSixtyFourPixelsPerEmOnBothAxes) {
  for (const uint32_t pixels : {16u, 29u, 64u, 120u}) {
    const uint32_t ppem = pixels << 6;
    const Strength bold = emboldenStrength(ppem);
    for (uint8_t weight = 0; weight <= kMaxWeight; ++weight) {
      SCOPED_TRACE(testing::Message() << pixels << " px, step " << int{weight});
      const auto grown = static_cast<int32_t>((pixels * weight + 1) / 2);  // 64ths: KOReader's ppem / 64 a whole step
      const Strength regular = drawnStrength(ppem, false, weight);
      EXPECT_EQ(grown, regular.x);
      EXPECT_EQ(grown, regular.y);
      EXPECT_EQ(0, regular.kept);
      EXPECT_EQ(weight > 0, regular.any());
      // A synthetic bold keeps its distance from the regular.
      const Strength both = drawnStrength(ppem, true, weight, true);
      EXPECT_EQ(bold.x + grown, both.x);
      EXPECT_EQ(bold.y + grown, both.y);
      EXPECT_EQ(grown, both.kept);
    }
  }
}

TEST_F(TtfEmbolden, AKeptAdvanceStaysAndTheOutlineGrowsToBothSides) {
  const Strength wide = drawnStrength(ppem, false, kMaxWeight);
  const Strength kept = drawnStrength(ppem, false, kMaxWeight, true);
  const auto edges = [&](const uint16_t glyph, const Strength& by, int32_t* left, int32_t* right, EpdGlyph* metrics) {
    ASSERT_EQ(Status::Ok, rasterizer.load(bytes, face, glyph, ppem, metrics));
    if (by.any()) {
      ASSERT_EQ(Status::Ok, rasterizer.embolden(by, metrics));
    }
    *left = INT32_MAX;
    *right = INT32_MIN;
    int32_t x = 0;
    int32_t y = 0;
    for (uint16_t i = 0; rasterizer.outlinePoint(i, &x, &y); ++i) {
      *left = std::min(*left, x);
      *right = std::max(*right, x);
    }
  };
  for (const uint16_t glyph : {1, 2}) {
    SCOPED_TRACE(glyph);
    int32_t left[3] = {};
    int32_t right[3] = {};
    EpdGlyph metrics[3] = {};
    edges(glyph, {}, &left[0], &right[0], &metrics[0]);
    edges(glyph, wide, &left[1], &right[1], &metrics[1]);
    edges(glyph, kept, &left[2], &right[2], &metrics[2]);
    if (HasFatalFailure()) return;
    const int32_t half = wide.x / 2;
    EXPECT_EQ(left[0], left[1]);  // FreeType's: all of it to the right, the advance with it
    EXPECT_EQ(right[0] + 2 * half, right[1]);
    EXPECT_EQ(metrics[0].advanceX + (wide.x + 2) / 4, metrics[1].advanceX);
    EXPECT_EQ(left[0] - half, left[2]);  // half to each side, the advance as it was
    EXPECT_EQ(right[0] + half, right[2]);
    EXPECT_EQ(metrics[0].advanceX, metrics[2].advanceX);
    EXPECT_EQ(metrics[1].top, metrics[2].top);  // both stand on the baseline
  }
  // On synthetic bold, whose own growth widens the advance as it did.
  EpdGlyph regular{};
  EpdGlyph bold{};
  ASSERT_EQ(Status::Ok, rasterizer.load(bytes, face, 1, ppem, &regular));
  ASSERT_EQ(Status::Ok, rasterizer.load(bytes, face, 1, ppem, &bold));
  ASSERT_EQ(Status::Ok, rasterizer.embolden(drawnStrength(ppem, true, 2, true), &bold));
  EXPECT_EQ(regular.advanceX + (strength.x + 2) / 4, bold.advanceX);
}

namespace {

uint32_t blankInside(const EpdGlyph& m, const uint8_t* bitmap) {
  uint32_t blank = 0;
  const uint32_t pixels = static_cast<uint32_t>(m.width) * m.height;
  for (uint32_t p = 0; p < pixels; ++p) blank += ((bitmap[p >> 2] >> (6 - 2 * (p & 3))) & 3) == 0;
  return blank;
}

uint32_t inkOf(const EpdGlyph& m, const uint8_t* bitmap) {
  uint32_t ink = 0;
  const uint32_t pixels = static_cast<uint32_t>(m.width) * m.height;
  for (uint32_t p = 0; p < pixels; ++p) ink += (bitmap[p >> 2] >> (6 - 2 * (p & 3))) & 3;
  return ink;
}

}  // namespace

// Synthetic bold on dense CJK characters (spec 7.2): at reading sizes the strength must leave their counters open.
TEST_F(TtfEmbolden, DenseCharactersKeepTheirCountersOpen) {
  const uint32_t dense[] = {0x9B31, 0x66F8, 0x6176, 0x8B70, 0x9A5A};  // 鬱 書 慶 議 驚
  for (const char* name : {"NotoSansJP-TrueType.ttf", "NotoSansJP-Cff.otf", "NotoSerifJP-Cff.otf"}) {
    const std::vector<uint8_t> data = readFixture(name);
    ASSERT_FALSE(data.empty()) << name;
    FontBytes bytes(data.data(), static_cast<uint32_t>(data.size()));
    Face face;
    ASSERT_EQ(FaceStatus::Ok, parseFace(bytes, &face)) << name;
    for (const uint32_t points : {10u, 12u, 14u}) {
      const uint32_t ppem = ppemFromPoints(points);
      Rasterizer rasterizer;
      ASSERT_TRUE(rasterizer.allocate(planScratch(face, ppem, true)));
      for (const uint32_t cp : dense) {
        const uint16_t glyph = glyphIndex(bytes, face, cp);
        ASSERT_NE(0, glyph) << name << " U+" << std::hex << cp;
        EpdGlyph regular{};
        ASSERT_EQ(Status::Ok, rasterizer.render(bytes, face, glyph, ppem, &regular));
        // The regular glyph's bitmap and box are copied: the bold one reuses the output region.
        std::vector<uint8_t> regularBits(rasterizer.output(), rasterizer.output() + regular.dataLength);
        const uint32_t open = blankInside(regular, regularBits.data());
        const uint32_t regularInk = inkOf(regular, regularBits.data());

        EpdGlyph bold{};
        ASSERT_EQ(Status::Ok, rasterizer.load(bytes, face, glyph, ppem, &bold));
        ASSERT_EQ(Status::Ok, rasterizer.embolden(emboldenStrength(ppem), &bold));
        ASSERT_EQ(Status::Ok, rasterizer.rasterize(rasterizer.output()));
        const uint8_t* boldBits = rasterizer.output();
        // A regular pixel's place in the bold bitmap, by absolute position: the bitmap's left may move a pixel, as
        // FreeType's does (the left side bearing in the metrics stays, the bitmap box does not).
        const int dx = regular.left - bold.left;
        const int dy = bold.top - regular.top;
        auto blankIn = [](const EpdGlyph& m, const uint8_t* bits, const int x, const int y) {
          if (x < 0 || y < 0 || x >= m.width || y >= m.height) return true;  // outside the box: nothing drawn
          const uint32_t p = static_cast<uint32_t>(y) * m.width + x;
          return ((bits[p >> 2] >> (6 - 2 * (p & 3))) & 3) == 0;
        };
        uint32_t kept = 0;
        for (int y = 0; y < regular.height; ++y) {
          for (int x = 0; x < regular.width; ++x) {
            kept += blankIn(regular, regularBits.data(), x, y) && blankIn(bold, boldBits, x + dx, y + dy);
          }
        }
        // The enclosed blank regions (4-connected, not touching the box edge) of 5 or more pixels, and whether any
        // pixel of each stays blank.
        std::vector<uint8_t> seen(static_cast<size_t>(regular.width) * regular.height, 0);
        uint32_t counters = 0;
        uint32_t countersOpen = 0;
        for (int y0 = 0; y0 < regular.height; ++y0) {
          for (int x0 = 0; x0 < regular.width; ++x0) {
            if (seen[y0 * regular.width + x0] || !blankIn(regular, regularBits.data(), x0, y0)) continue;
            std::vector<int> stack{y0 * regular.width + x0};
            seen[y0 * regular.width + x0] = 1;
            uint32_t size = 0;
            bool touchesEdge = false;
            bool anyBlank = false;
            while (!stack.empty()) {
              const int at = stack.back();
              stack.pop_back();
              const int x = at % regular.width;
              const int y = at / regular.width;
              ++size;
              touchesEdge |= x == 0 || y == 0 || x == regular.width - 1 || y == regular.height - 1;
              anyBlank |= blankIn(bold, boldBits, x + dx, y + dy);
              const int next[4][2] = {{x + 1, y}, {x - 1, y}, {x, y + 1}, {x, y - 1}};
              for (const auto& n : next) {
                if (n[0] < 0 || n[1] < 0 || n[0] >= regular.width || n[1] >= regular.height) continue;
                const int ni = n[1] * regular.width + n[0];
                if (seen[ni] || !blankIn(regular, regularBits.data(), n[0], n[1])) continue;
                seen[ni] = 1;
                stack.push_back(ni);
              }
            }
            if (touchesEdge || size < 5) continue;
            ++counters;
            countersOpen += anyBlank;
          }
        }
        std::printf("%s %u pt U+%04X: %u of %u blank pixels kept, %u of %u counters open\n", name, points, cp, kept,
                    open, countersOpen, counters);
        // Measured against FreeType at this strength: across only, a regular blank pixel stays blank in 69-91% of
        // cases and no enclosed counter fills; with the vertical strength too, 35-57% and 66 counters fill.
        EXPECT_GE(kept * 3, open * 2);
        EXPECT_EQ(counters, countersOpen);
        EXPECT_GT(inkOf(bold, rasterizer.output()), regularInk);
        EXPECT_EQ(regular.top, bold.top);
        EXPECT_EQ(regular.height, bold.height);
      }
    }
  }
}
