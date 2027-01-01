// The integer TrueType loader and the span packer, on fonts built in memory. At 1000 units per em and a size of
// 1000 in 26.6 (15.6 px), one font unit is exactly 1/64 px, so the outlines below are written in 26.6.
#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "CffBuilder.h"
#include "TtfBuilder.h"
#include "TtfCff.h"
#include "TtfCffCharString.h"
#include "TtfRasterizer.h"
#include "TtfTestUtil.h"

using namespace ttf;
using namespace ttf_test;

namespace {

constexpr uint32_t kUnitPpem = 1000;  // one font unit = 1/64 px

ScratchPlan roomyPlan() {
  ScratchPlan plan;
  plan.outputBytes = 1024;
  return plan;
}

class TtfRasterizerTest : public ::testing::Test {
 protected:
  void SetUp() override {
    font.glyphs.resize(1);
    font.glyphs[0].contours = {rect(0, 0, 64, 64)};
  }

  // Builds the font, then loads and draws `glyph`; the picture is empty when the load fails.
  Status draw(const uint16_t glyph, const uint32_t ppem26_6 = kUnitPpem, const ScratchPlan& plan = roomyPlan()) {
    data = buildFont(font);
    bytes = FontBytes(data.data(), static_cast<uint32_t>(data.size()));
    if (parseFace(bytes, &face) != FaceStatus::Ok) return Status::Malformed;
    if (!rasterizer.allocated() || rasterizer.plan().heldPoints != plan.heldPoints ||
        rasterizer.plan().outputBytes != plan.outputBytes || rasterizer.plan().workBytes != plan.workBytes ||
        rasterizer.plan().maxPpem26_6 != plan.maxPpem26_6) {
      if (!rasterizer.allocate(plan)) return Status::Transient;
    }
    metrics = EpdGlyph{};
    const Status status = rasterizer.render(bytes, face, glyph, ppem26_6, &metrics);
    image = status == Status::Ok ? picture(metrics, rasterizer.output()) : std::string();
    return status;
  }

  uint16_t add(const Glyph& glyph) {
    font.glyphs.push_back(glyph);
    return static_cast<uint16_t>(font.glyphs.size() - 1);
  }

  Font font;
  Bytes data;
  FontBytes bytes;
  Face face;
  Rasterizer rasterizer;
  EpdGlyph metrics{};
  std::string image;
};

Glyph outline(std::vector<std::vector<Point>> contours, const uint16_t advance = 500) {
  Glyph glyph;
  glyph.contours = std::move(contours);
  glyph.advance = advance;
  return glyph;
}

Glyph compound(std::vector<Component> components) {
  Glyph glyph;
  glyph.components = std::move(components);
  return glyph;
}

Glyph raw(Bytes record) {
  Glyph glyph;
  glyph.raw = std::move(record);
  glyph.lsbIsXMin = false;
  return glyph;
}

// A simple-glyph header: contour count and a box.
Bytes header(const int16_t contours) {
  Bytes out;
  put16(out, static_cast<uint16_t>(contours));
  for (int i = 0; i < 4; ++i) put16(out, 0);
  return out;
}

}  // namespace

TEST_F(TtfRasterizerTest, AGlyphWithNoOutlineLoadsEmpty) {
  Glyph space;
  space.advance = 250;
  const uint16_t g = add(space);
  ASSERT_EQ(Status::Ok, draw(g));
  EXPECT_EQ(0, metrics.width);
  EXPECT_EQ(0, metrics.height);
  EXPECT_EQ(0, metrics.dataLength);
  EXPECT_EQ(63, metrics.advanceX);  // 250 units = 3.906 px = 62.5 in 12.4, rounded up
  uint8_t canary[4] = {0xEE, 0xEE, 0xEE, 0xEE};
  EXPECT_EQ(Status::Ok, rasterizer.rasterize(canary));
  EXPECT_EQ(0xEE, canary[0]);
}

TEST_F(TtfRasterizerTest, PointMatchedAndScaledOffsetComponentsAreUnsupported) {
  const uint16_t dot = add(outline({rect(0, 0, 64, 64)}));
  Bytes record = header(-1);
  put16(record, 0x0000);  // byte args that are point numbers: ARGS_ARE_XY_VALUES clear
  put16(record, dot);
  record.push_back(0);
  record.push_back(0);
  const uint16_t matched = add(raw(record));
  EXPECT_EQ(Status::Unsupported, draw(matched));
  const uint16_t scaledOffset = add(compound({{dot, 64, 0, {0x4000}, 0x0800}}));
  EXPECT_EQ(Status::Unsupported, draw(scaledOffset));
}

TEST_F(TtfRasterizerTest, ACompoundThatContainsItselfStopsAtTheDepthLimit) {
  const uint16_t self = static_cast<uint16_t>(font.glyphs.size());
  add(compound({{self, 0, 0}}));
  EXPECT_EQ(Status::Unsupported, draw(self));
}

TEST_F(TtfRasterizerTest, TooManyComponentsAreUnsupported) {
  const uint16_t empty = add(Glyph{});
  const uint16_t wide = add(compound(std::vector<Component>(200, Component{empty, 0, 0})));
  const uint16_t bomb = add(compound(std::vector<Component>(200, Component{wide, 0, 0})));  // 40,000 loads
  EXPECT_EQ(Status::Ok, draw(wide));
  EXPECT_EQ(Status::Unsupported, draw(bomb));
}

TEST_F(TtfRasterizerTest, AnOutlineWithMorePointsThanTheBlockHoldsIsStreamed) {
  // The records take the work region but for the 2 KB ftgrays needs at least, four bytes a point.
  ScratchPlan plan = roomyPlan();
  plan.workBytes = 5120;
  constexpr int kHeld = (5120 - 2048) / 4;
  // A comb of `teeth`, four points each, and one point more with `extra`.
  const auto comb = [](const int teeth, const bool extra) {
    std::vector<Point> points;
    for (int i = 0; i < teeth; ++i) {
      const auto x = static_cast<int16_t>(i * 4);
      const auto right = static_cast<int16_t>(x + 2);
      points.insert(points.end(), {{x, 0}, {x, 200}, {right, 200}, {right, static_cast<int16_t>(i % 90 + 10)}});
    }
    if (extra) points.push_back({static_cast<int16_t>(teeth * 4), -50});
    return points;
  };
  const uint16_t most = add(outline({comb(kHeld / 4, false)}));
  const uint16_t over = add(outline({comb(kHeld / 4, true)}));
  ASSERT_EQ(Status::Ok, draw(most, 200, plan));
  EXPECT_FALSE(rasterizer.streamed());
  const std::string held = image;
  ASSERT_EQ(Status::Ok, draw(over, 200, plan));
  EXPECT_TRUE(rasterizer.streamed());
  const std::string streamed = image;
  // Either as a block with more room holds it, and as one that holds nothing streams it.
  for (const uint16_t held26 : {UINT16_MAX, 0}) {
    ScratchPlan other = roomyPlan();
    other.workBytes = 16384;
    other.heldPoints = held26;
    ASSERT_EQ(Status::Ok, draw(most, 200, other));
    EXPECT_EQ(held26 == 0, rasterizer.streamed());
    EXPECT_EQ(held, image);
    ASSERT_EQ(Status::Ok, draw(over, 200, other));
    EXPECT_EQ(held26 == 0, rasterizer.streamed());
    EXPECT_EQ(streamed, image);
  }
}

TEST_F(TtfRasterizerTest, APointIsHeldWhereverTheGlyphLies) {
  // A record keeps a coordinate modulo 256 px: the same shape at the origin and hundreds of pixels off it, either way,
  // through every step that moves points.
  const std::vector<Point> shape = {{0, 0}, {900, 30}, {700, 400, false}, {950, 800}, {40, 760}, {300, 300, false}};
  const int16_t offsets[] = {0, 8192, 16384, 24576, -8192, -24576};
  for (const bool held : {true, false}) {
    ScratchPlan plan = roomyPlan();
    if (!held) plan.heldPoints = 0;
    std::string plain;
    std::string bold;
    for (const int16_t dx : offsets) {
      for (const int16_t dy : offsets) {
        std::vector<Point> moved = shape;
        for (Point& point : moved) {
          point.x = static_cast<int16_t>(point.x + dx);
          point.y = static_cast<int16_t>(point.y + dy);
        }
        const uint16_t g = add(outline({moved}));
        SCOPED_TRACE(testing::Message() << dx << ", " << dy << (held ? " held" : " streamed"));
        ASSERT_EQ(Status::Ok, draw(g, kUnitPpem, plan));
        ASSERT_EQ(!held, rasterizer.streamed());
        ASSERT_EQ(dx / 64, metrics.left);
        ASSERT_EQ(dy / 64 + 13, metrics.top);
        if (plain.empty()) plain = image;
        ASSERT_EQ(plain, image);
        ASSERT_EQ(Status::Ok, rasterizer.load(bytes, face, g, kUnitPpem, &metrics));
        ASSERT_EQ(Status::Ok, rasterizer.embolden({40, 24}, &metrics));
        ASSERT_EQ(Status::Ok, rasterizer.rasterize(rasterizer.output()));
        if (bold.empty()) bold = picture(metrics, rasterizer.output());
        ASSERT_EQ(bold, picture(metrics, rasterizer.output()));
      }
    }
    EXPECT_NE(plain, bold);
  }
}

TEST_F(TtfRasterizerTest, AdvancesTooWideForAnEpdGlyphAreUnsupported) {
  // 65,535 units at 255 px per em is 16,711 px: past the 4,095.9 px a 12.4 advanceX can hold.
  const uint16_t wide = add(outline({rect(0, 0, 64, 64)}, 65535));
  EXPECT_EQ(Status::Unsupported, draw(wide, kMaxPpem26_6));
}

TEST_F(TtfRasterizerTest, GlyphsPlacedPastAnInt16AreUnsupported) {
  // On a 16-unit em at 14 pt one unit is 117 px: a glyph at the int16 limits lands about 59,700 px away.
  font.unitsPerEm = 16;
  const uint16_t below = add(outline({rect(0, -32768, 1, -32767)}));
  const uint16_t right = add(outline({rect(32766, 0, 32767, 1)}));
  EXPECT_EQ(Status::Unsupported, draw(below, ppemFromPoints(14)));  // top would wrap to +5,794
  EXPECT_EQ(Status::Unsupported, draw(right, ppemFromPoints(14)));  // left would wrap to -5,796
}

TEST_F(TtfRasterizerTest, BitmapsTooLargeAreUnsupported) {
  const uint16_t big = add(outline({rect(0, 0, 2000, 2000)}));
  EXPECT_EQ(Status::Unsupported, draw(big, kMaxPpem26_6));  // 510 px a side
  ScratchPlan tight = roomyPlan();
  tight.outputBytes = 6;
  const uint16_t square = add(outline({rect(0, 0, 320, 320)}));  // 5 x 5 px: 7 bytes
  EXPECT_EQ(Status::Unsupported, draw(square, kUnitPpem, tight));
  EXPECT_EQ(Status::Unsupported, draw(square, 0));
  EXPECT_EQ(Status::Unsupported, draw(square, kMaxPpem26_6 + 1));
}

TEST_F(TtfRasterizerTest, BrokenGlyphDataIsMalformed) {
  Bytes backwards = header(2);
  put16(backwards, 5);
  put16(backwards, 3);  // contour ends must increase
  Bytes longRun = header(1);
  put16(longRun, 2);                                  // 3 points
  put16(longRun, 0);                                  // no instructions
  longRun.push_back(0x3F);                            // on the curve, one-byte positive x and y, repeated...
  longRun.push_back(5);                               // ...5 more times: 6 flags for 3 points
  for (int i = 0; i < 6; ++i) longRun.push_back(10);  // the 3 points' coordinates are all there
  Bytes noCoordinates = header(1);
  put16(noCoordinates, 2);
  put16(noCoordinates, 0);
  for (int i = 0; i < 3; ++i) noCoordinates.push_back(0x01);  // word coordinates follow, but the record ends
  const Bytes cutHeader = {0x00, 0x01, 0x00};
  for (const Bytes& record : {backwards, longRun, noCoordinates, cutHeader}) {
    const uint16_t g = add(raw(record));
    EXPECT_EQ(Status::Malformed, draw(g)) << g;
  }
  EXPECT_EQ(Status::Malformed, draw(static_cast<uint16_t>(font.glyphs.size())));  // past numGlyphs
}

TEST_F(TtfRasterizerTest, ALocaEntryPastGlyfIsMalformed) {
  const uint16_t g = add(outline({rect(0, 0, 64, 64)}));
  data = buildFont(font);
  const size_t locaRecord = findRecord(data, "loca");
  const uint32_t loca = static_cast<uint32_t>(data[locaRecord + 8] << 24 | data[locaRecord + 9] << 16 |
                                              data[locaRecord + 10] << 8 | data[locaRecord + 11]);
  set16(data, loca + 2 * (g + 1), 0xFFFF);  // short loca: the glyph's end, in words
  bytes = FontBytes(data.data(), static_cast<uint32_t>(data.size()));
  ASSERT_EQ(FaceStatus::Ok, parseFace(bytes, &face));
  ASSERT_TRUE(rasterizer.allocate(roomyPlan()));
  EXPECT_EQ(Status::Malformed, rasterizer.load(bytes, face, g, kUnitPpem, &metrics));
}

TEST_F(TtfRasterizerTest, AFailedLoadDrawsNothing) {
  const uint16_t g = add(raw({0x00, 0x01, 0x00}));
  ASSERT_EQ(Status::Malformed, draw(g));
  uint8_t canary[4] = {0xEE, 0xEE, 0xEE, 0xEE};
  EXPECT_EQ(Status::Malformed, rasterizer.rasterize(canary));
  EXPECT_EQ(0xEE, canary[0]);
}

TEST_F(TtfRasterizerTest, WithoutAScratchBlockNothingIsWrongWithTheGlyph) {
  data = buildFont(font);
  bytes = FontBytes(data.data(), static_cast<uint32_t>(data.size()));
  ASSERT_EQ(FaceStatus::Ok, parseFace(bytes, &face));
  EXPECT_EQ(Status::Transient, rasterizer.load(bytes, face, 0, kUnitPpem, &metrics));
  EXPECT_FALSE(isPermanent(Status::Transient));
  EXPECT_TRUE(isPermanent(Status::Malformed));
  EXPECT_TRUE(isPermanent(Status::Unsupported));
}

TEST_F(TtfRasterizerTest, ALentBlockDrawsAsTheOneItMakes) {
  const uint16_t g = add(outline({rect(0, 0, 192, 64), rect(32, 96, 160, 192)}));
  ASSERT_EQ(Status::Ok, draw(g));
  const std::string made = image;
  // Planned, not made: nothing to draw in yet, and nothing wrong with the glyph.
  ASSERT_TRUE(rasterizer.setPlan(roomyPlan()));
  EXPECT_FALSE(rasterizer.allocated());
  EXPECT_EQ(Status::Transient, rasterizer.load(bytes, face, g, kUnitPpem, &metrics));
  // The caller's block, as a section build's arena lends it, 8-aligned.
  std::vector<uint64_t> lent((rasterizer.scratchBytes() + 7) / 8);
  rasterizer.attach(reinterpret_cast<uint8_t*>(lent.data()));
  ASSERT_EQ(Status::Ok, rasterizer.render(bytes, face, g, kUnitPpem, &metrics));
  EXPECT_EQ(made, picture(metrics, rasterizer.output()));
  rasterizer.release();  // given back, not freed: the vector frees it
  EXPECT_FALSE(rasterizer.allocated());
}

TEST_F(TtfRasterizerTest, RasterizeWritesWhereItIsTold) {
  const uint16_t g = add(outline({rect(0, 0, 192, 64)}));
  data = buildFont(font);
  bytes = FontBytes(data.data(), static_cast<uint32_t>(data.size()));
  ASSERT_EQ(FaceStatus::Ok, parseFace(bytes, &face));
  ASSERT_TRUE(rasterizer.allocate(roomyPlan()));
  ASSERT_EQ(Status::Ok, rasterizer.load(bytes, face, g, kUnitPpem, &metrics));
  uint8_t dst[2] = {0xFF, 0xFF};  // a GlyphBatch slot starts erased: every byte must be written
  ASSERT_EQ(Status::Ok, rasterizer.rasterize(dst));
  EXPECT_EQ(0xFC, dst[0]);  // 3 3 3 and a padding pixel of 0
  EXPECT_EQ(0xFF, dst[1]);  // past dataLength: untouched
}

TEST_F(TtfRasterizerTest, TheCellsLeaveTheBitmapsBeforeAlone) {
  // A caller fills the output region with one bitmap after another (TtfFont's prefetch): the cells take what lies
  // behind the bitmap drawn, never one before it, and with the bitmap outside the block all but the outline.
  std::vector<std::vector<Point>> bars;
  for (int16_t i = 0; i < 40; ++i)
    bars.push_back(rect(static_cast<int16_t>(i * 50), 0, static_cast<int16_t>(i * 50 + 30), 3000));
  const uint16_t g = add(outline(bars));
  for (const uint16_t heldPoints : {UINT16_MAX, 0}) {
    ScratchPlan plan;
    plan.outputBytes = kMaxOutputBytes;
    plan.heldPoints = heldPoints;
    ASSERT_EQ(Status::Ok, draw(g, kUnitPpem, plan));
    const std::string want = image;
    const uint32_t length = metrics.dataLength;
    std::vector<uint8_t> outside(length + 1, 0xA5);
    ASSERT_EQ(Status::Ok, rasterizer.load(bytes, face, g, kUnitPpem, &metrics));
    ASSERT_EQ(Status::Ok, rasterizer.rasterize(outside.data()));
    EXPECT_EQ(want, picture(metrics, outside.data()));
    EXPECT_EQ(0xA5, outside[length]);
    for (const uint32_t at : {uint32_t{1}, uint32_t{900}, kMaxOutputBytes - length}) {
      ASSERT_EQ(Status::Ok, rasterizer.load(bytes, face, g, kUnitPpem, &metrics));
      std::memset(rasterizer.output(), 0xA5, at);
      ASSERT_EQ(Status::Ok, rasterizer.rasterize(rasterizer.output() + at));
      EXPECT_EQ(want, picture(metrics, rasterizer.output() + at)) << at;
      for (uint32_t i = 0; i < at; ++i) ASSERT_EQ(0xA5, rasterizer.output()[i]) << i << " of " << at;
    }
  }
}

TEST(TtfScratch, TheOutputFollowsTheFontAndItsCap) {
  Face face;
  face.unitsPerEm = 1000;
  face.xMax = 1000;
  face.yMax = 1000;
  const ScratchPlan plan = planScratch(face, 1000);
  EXPECT_EQ(81u, plan.outputBytes);  // 16 px and a pixel each way: 18 x 18 at 2 bits
  EXPECT_EQ(kWorkBytes, plan.workBytes);
  EXPECT_EQ(UINT16_MAX, plan.heldPoints);
  EXPECT_EQ(1000u, plan.maxPpem26_6);
  EXPECT_EQ(kMaxOutputBytes, planScratch(face, kMaxPpem26_6).outputBytes);
}

TEST(TtfScratch, TheOutputRegionNeverTrustsAnEmptyHeadBox) {
  // FreeType does not trust head's box; a font that leaves it 0 must still fit em-sized glyphs.
  Face face;
  face.unitsPerEm = 1000;
  EXPECT_EQ(81u, planScratch(face, 1000).outputBytes);  // the em square: 16 px + 2
}

TEST_F(TtfRasterizerTest, AGlyphTooBigForThePlannedSizesIsTransient) {
  // The region was sized for kUnitPpem: twice that size is the caller's mistake, not the glyph's, so it
  // must not be marked missing for good (Unsupported is permanent, spec 6.1).
  ScratchPlan plan = roomyPlan();
  plan.outputBytes = 7;
  plan.maxPpem26_6 = kUnitPpem;
  const uint16_t square = add(outline({rect(0, 0, 320, 320)}));  // 5 x 5 px at kUnitPpem: 7 bytes
  EXPECT_EQ(Status::Ok, draw(square, kUnitPpem, plan));
  EXPECT_EQ(Status::Transient, draw(square, 2 * kUnitPpem, plan));  // 10 x 10: 25 bytes
}

TEST(TtfScratch, OneBlockServesEveryStyle) {
  const ScratchPlan a{500, 1000, 8192};
  const ScratchPlan b{900, 800, 6144};
  for (const ScratchPlan& m : {mergePlans(a, b), mergePlans(b, a)}) {
    EXPECT_EQ(900u, m.outputBytes);
    EXPECT_EQ(1000u, m.maxPpem26_6);
    EXPECT_EQ(8192u, m.workBytes);
  }
}

TEST(TtfScratch, EveryKindOfFaceTakesTheSameBlock) {
  // The charstring interpreter's state lies where the cells will, so a CFF face asks for no more.
  Face face;
  face.unitsPerEm = 1000;
  face.xMax = 1000;
  face.yMax = 1000;
  Rasterizer trueType;
  ASSERT_TRUE(trueType.setPlan(planScratch(face, 1000)));
  face.outlines = Face::Outlines::Cff;
  Rasterizer cff;
  ASSERT_TRUE(cff.setPlan(planScratch(face, 1000)));
  EXPECT_EQ(88u + kWorkBytes, trueType.scratchBytes());  // 81 bytes of output, and the region on 8
  EXPECT_EQ(trueType.scratchBytes(), cff.scratchBytes());
}

TEST(TtfScratch, AnEmboldenedPlanHasRoomForTheGrowth) {
  Face face;
  face.outlines = Face::Outlines::Cff;
  face.unitsPerEm = 1000;
  face.xMax = 1000;
  face.yMax = 1000;
  const ScratchPlan plain = planScratch(face, 1000);
  const ScratchPlan bold = planScratch(face, 1000, true);
  EXPECT_EQ(81u, plain.outputBytes);
  EXPECT_EQ(90u, bold.outputBytes);  // 20 x 18: two pixels across for emboldenStrength(1000).x = 42/64, none down
  EXPECT_EQ(plain.workBytes, bold.workBytes);
  EXPECT_EQ(kMaxOutputBytes, planScratch(face, kMaxPpem26_6, true).outputBytes);
  // The heaviest Font Weight at 1000: 23/64 more on both axes, so 2 px each way, and 4 across with the bold's 42/64.
  EXPECT_EQ(100u, planScratch(face, 1000, false, false, false, kMaxWeight).outputBytes);  // 20 x 20
  EXPECT_EQ(110u, planScratch(face, 1000, true, false, false, kMaxWeight).outputBytes);   // 22 x 20
}

TEST(TtfScratch, TheEmboldenedGrowthIsClampedWithTheBox) {
  // 60 px per em: the box is 5000 units wide, 302 px, past the 255 cap before the growth (6 px) is added; the height
  // is the em square, 62 px, with no growth down.
  Face face;
  face.unitsPerEm = 1000;
  face.xMax = 5000;
  face.yMax = 1000;
  const ScratchPlan bold = planScratch(face, 3840, true);
  EXPECT_EQ(255u * 62u / 4u + 1u, bold.outputBytes);  // 255 x 62 at 2 bits: 3953, not a width of 261
  EXPECT_EQ(bold.outputBytes, planScratch(face, 3840).outputBytes);
}

TEST(TtfScratch, ASlantedPlanHasRoomForTheShear) {
  Face face;
  face.outlines = Face::Outlines::Cff;
  face.unitsPerEm = 1000;
  face.xMax = 1000;
  face.yMax = 1000;
  EXPECT_EQ(99u, planScratch(face, 1000, false, true).outputBytes);  // 22 x 18: 18 rows x kSlant,
                                                                     // rounded up, is 4 px across
  const ScratchPlan both = planScratch(face, 1000, true, true);
  EXPECT_EQ(108u, both.outputBytes);  // 24 x 18: and emboldening's 2
  EXPECT_EQ(kMaxOutputBytes, planScratch(face, kMaxPpem26_6, true, true).outputBytes);
}

TEST(TtfCffLoad, APointPastThirtyTwoBitsOnceOffsetIsUnsupported) {
  // A Top DICT offset of 2,147,482,993 font units ([1E-5 0 0 1E-5 32767.99 0], normalized to an em of 65,536) leaves
  // 654 units below INT32_MAX. Glyph 1 lies 1,000 units left of the offset and draws; glyph 2 lies 1,000 units right
  // and is refused before it is scaled. Kept to 32 bits it would wrap to about -2^31, which at this size lands in
  // range, 2,048 px left of the origin.
  CffSpec spec;
  spec.topMatrix = "0.00001 0 0 0.00001 32767.99 0";
  spec.fds = {CffFontDict{}};
  Bytes inside;
  putType2Op(inside, {-1000, 0}, 21);       // rmoveto
  putType2Op(inside, {100, 0, 0, 100}, 5);  // rlineto
  putType2Op(inside, {}, 14);               // endchar
  Bytes past;
  putType2Op(past, {1000, 0}, 21);
  putType2Op(past, {100, 0, 0, 100}, 5);
  putType2Op(past, {}, 14);
  spec.charStrings = {{14}, inside, past};
  const Bytes data = buildOtf(spec, 16384);
  FontBytes bytes(data.data(), static_cast<uint32_t>(data.size()));
  Face face;
  ASSERT_EQ(FaceStatus::Ok, parseFace(bytes, &face));
  CffGlyphSource source;
  ASSERT_EQ(Status::Ok, cffGlyphSource(bytes, face, 2, &source));
  ASSERT_EQ(2147482993, source.matrix.dx);
  Rasterizer rasterizer;
  ASSERT_TRUE(rasterizer.allocate(planScratch(face, ppemFromPoints(14))));
  // At a 26.6 ppem of 1 and head's 16,384 units per em the scale is 4 (16.16): 2,147,481,993 units are 131,072 in
  // 26.6, 2,048 px.
  EpdGlyph metrics{};
  ASSERT_EQ(Status::Ok, rasterizer.render(bytes, face, 1, 1, &metrics));
  EXPECT_EQ(2048, metrics.left);
  EXPECT_EQ(Status::Unsupported, rasterizer.render(bytes, face, 2, 1, &metrics));
}

TEST(TtfCffLoad, AFontDictScalePastThirtyTwoBitsIsUnsupported) {
  // A font DICT matrix of [100 0 0 100 0 0] under a Top DICT one of [1E-5 0 0 1E-5 0 0] scales its glyphs by the Top
  // DICT's units per em over the font DICT's, 100,000 / 1,000 (cff_slot_load). With head's 16 units per em the size
  // scale is 4,096 x the 26.6 ppem, times 100 past INT32_MAX from 5,243 (82 px) on: refused before any point, so an
  // empty glyph shows it.
  CffSpec spec;
  spec.cid = true;
  spec.topMatrix = "0.00001 0 0 0.00001 0 0";
  spec.fds = {cffFontDict("100 0 0 100 0 0")};
  const Bytes data = buildOtf(spec, 16);
  FontBytes bytes(data.data(), static_cast<uint32_t>(data.size()));
  Face face;
  ASSERT_EQ(FaceStatus::Ok, parseFace(bytes, &face));
  CffGlyphSource source;
  ASSERT_EQ(Status::Ok, cffGlyphSource(bytes, face, 1, &source));
  ASSERT_EQ(100000u, source.scaleNum);
  ASSERT_EQ(1000u, source.scaleDen);
  Rasterizer rasterizer;
  ASSERT_TRUE(rasterizer.allocate(planScratch(face, kMaxPpem26_6)));
  EpdGlyph metrics{};
  EXPECT_EQ(Status::Ok, rasterizer.render(bytes, face, 1, 5242, &metrics));
  EXPECT_EQ(Status::Unsupported, rasterizer.render(bytes, face, 1, 5243, &metrics));
  EXPECT_EQ(Status::Unsupported, rasterizer.render(bytes, face, 1, kMaxPpem26_6, &metrics));
}

TEST(TtfScratch, AllocationHoldsThePlanAndRefusesImpossibleOnes) {
  Rasterizer rasterizer;
  const ScratchPlan plan{4096};
  ASSERT_TRUE(rasterizer.allocate(plan));
  EXPECT_TRUE(rasterizer.allocated());
  EXPECT_EQ(4096 + kWorkBytes, rasterizer.scratchBytes());
  EXPECT_NE(nullptr, rasterizer.output());
  const uint32_t bytes = rasterizer.scratchBytes();
  rasterizer.release();
  EXPECT_FALSE(rasterizer.allocated());
  EXPECT_EQ(nullptr, rasterizer.output());
  // The plan stays, and its size: the same block is made again from it.
  EXPECT_EQ(bytes, rasterizer.scratchBytes());
  EXPECT_EQ(4096u, rasterizer.plan().outputBytes);
  ASSERT_TRUE(rasterizer.allocate());
  EXPECT_EQ(bytes, rasterizer.scratchBytes());
  ASSERT_TRUE(rasterizer.allocate(rasterizer.plan()));
  EXPECT_EQ(bytes, rasterizer.scratchBytes());
  EXPECT_FALSE(rasterizer.allocate({4096, 1000, 2048}));  // no room for a streamed outline's state beside the cells
  EXPECT_FALSE(rasterizer.allocate({4096, 1000, kWorkBytes + 4}));  // the cells and tables start on 8 bytes
  EXPECT_FALSE(rasterizer.allocate({kMaxOutputBytes + 1}));
  EXPECT_FALSE(rasterizer.allocate({4096, kMaxPpem26_6 + 1}));
  EXPECT_FALSE(rasterizer.allocate({4096, 0}));
  // A plan refused leaves the one before, and its block.
  EXPECT_EQ(4096u, rasterizer.plan().outputBytes);
  EXPECT_EQ(bytes, rasterizer.scratchBytes());
  EXPECT_TRUE(rasterizer.allocated());
}
