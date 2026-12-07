// The stem fitter (TtfStemFit.h) against its reference, tools/stem-fitter/stemfit.py: every glyph of a few test fonts
// at a few sizes, fitted point for point as the reference fits it (stem_fit_golden.h, which gen_golden.py writes).
// Then the gates and the rules that the golden fonts do not show on their own.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "TtfBuilder.h"
#include "TtfRasterizer.h"
#include "TtfStemFit.h"
#include "TtfTestUtil.h"
#include "stem_fit_golden.h"
#include "ttf_raster_golden.h"

using namespace ttf;
using namespace ttf_test;

namespace {

uint32_t fnv1a(const uint8_t* data, const size_t size, uint32_t hash) {
  for (size_t i = 0; i < size; ++i) hash = (hash ^ data[i]) * 16777619u;
  return hash;
}

uint32_t hashLe(uint32_t hash, const uint32_t value, const int bytes) {
  uint8_t le[4];
  for (int i = 0; i < bytes; ++i) le[i] = static_cast<uint8_t>(value >> (8 * i));
  return fnv1a(le, static_cast<size_t>(bytes), hash);
}

std::vector<int32_t> pointsOf(const Rasterizer& rasterizer) {
  std::vector<int32_t> out;
  int32_t x = 0;
  int32_t y = 0;
  for (uint16_t i = 0; rasterizer.outlinePoint(i, &x, &y); ++i) {
    out.push_back(x);
    out.push_back(y);
  }
  return out;
}

// The references as the engine measures them (TtfFont::fitReferences without the bold): the OS/2 lines, then 'o'.
StemFitReferences measure(Rasterizer& rasterizer, FontBytes& bytes, const Face& face, const uint32_t ppem) {
  StemFitReferences references = stemFitLines(face, ppem);
  const uint16_t o = glyphIndex(bytes, face, 'o');
  if (o != 0) {
    EpdGlyph metrics{};
    if (rasterizer.load(bytes, face, o, ppem, &metrics) == Status::Ok) rasterizer.measureStemFit(&references);
  }
  return references;
}

class StemFitGolden : public ::testing::TestWithParam<stem_fit_golden::Case> {};

TEST_P(StemFitGolden, FitsEveryGlyphAsTheReference) {
  const stem_fit_golden::Case& c = GetParam();
  const std::vector<uint8_t> data = c.fixture ? readFixture(c.file) : readFont(c.file);
  ASSERT_FALSE(data.empty()) << c.file;
  FontBytes bytes(data.data(), static_cast<uint32_t>(data.size()));
  Face face;
  ASSERT_EQ(FaceStatus::Ok, parseFace(bytes, &face));
  ASSERT_EQ(c.glyphs, face.numGlyphs);
  const uint32_t ppem = ppemFromPoints(c.points);
  Rasterizer rasterizer;
  ScratchPlan plan = planScratch(face, ppem, kPoolBytesFlash);
  plan.outputBytes = kMaxOutputBytes;
  ASSERT_TRUE(rasterizer.allocate(plan));

  const StemFitReferences references = measure(rasterizer, bytes, face, ppem);
  EXPECT_EQ(c.stdX, references.stdWidth[0]);
  EXPECT_EQ(c.stdY, references.stdWidth[1]);

  uint32_t moved = 0;
  uint32_t loadFailures = 0;
  uint32_t block = 2166136261u;
  uint32_t mismatchedBlocks = 0;
  std::string firstMismatch;
  for (uint32_t g = 0; g < face.numGlyphs; ++g) {
    if (g != 0 && g % stem_fit_golden::kBlockGlyphs == 0) {
      const uint32_t index = g / stem_fit_golden::kBlockGlyphs - 1;
      if (block != c.blocks[index] && mismatchedBlocks++ == 0) firstMismatch = "glyphs from " + std::to_string(g - 256);
      block = 2166136261u;
    }
    EpdGlyph metrics{};
    if (rasterizer.load(bytes, face, static_cast<uint16_t>(g), ppem, &metrics) != Status::Ok) {
      ++loadFailures;
      continue;
    }
    const std::vector<int32_t> before = pointsOf(rasterizer);
    ASSERT_EQ(Status::Ok, rasterizer.fit(references, !face.italic, &metrics)) << "glyph " << g;
    const std::vector<int32_t> after = pointsOf(rasterizer);
    moved += after != before;
    block = hashLe(block, g, 2);
    block = hashLe(block, static_cast<uint32_t>(after.size() / 2), 2);
    for (const int32_t v : after) block = hashLe(block, static_cast<uint32_t>(v), 4);
  }
  const uint32_t last = (face.numGlyphs + stem_fit_golden::kBlockGlyphs - 1) / stem_fit_golden::kBlockGlyphs - 1;
  if (block != c.blocks[last] && mismatchedBlocks++ == 0) firstMismatch = "glyphs from " + std::to_string(last * 256);
  ASSERT_EQ(last + 1, c.blockCount);
  EXPECT_EQ(0u, loadFailures);
  EXPECT_EQ(c.moved, moved);
  EXPECT_EQ(0u, mismatchedBlocks) << c.file << " at " << c.points << " pt: first in " << firstMismatch;
}

std::string caseName(const ::testing::TestParamInfo<stem_fit_golden::Case>& info) {
  std::string name = info.param.file;
  name = name.substr(name.find('/') + 1);
  name = name.substr(0, name.find('.'));
  for (char& ch : name) {
    if (ch == '-') ch = '_';
  }
  return name + "_" + std::to_string(info.param.points) + "pt";
}

INSTANTIATE_TEST_SUITE_P(Reference, StemFitGolden, ::testing::ValuesIn(stem_fit_golden::kCases), caseName);

// A font of one glyph besides .notdef: a 1.4 px stem at a fractional place, a bar from the baseline to 0.6 em, and
// OS/2 lines at 0.5 and 0.7 em.
class StemFitRules : public ::testing::Test {
 protected:
  void SetUp() override {
    Font font;
    font.unitsPerEm = 1000;
    Glyph notdef;
    notdef.contours = {rect(0, 0, 64, 64)};
    Glyph bar;
    // TrueType orientation: clockwise. x 113..183 (70 units, 1.4 px at 20 px per em), y 0..600.
    std::vector<Point> stem = rect(113, 0, 183, 600);
    std::reverse(stem.begin(), stem.end());
    bar.contours = {stem};
    bar.advance = 300;
    font.glyphs = {notdef, bar};
    font.cmap = {{'I', 1}};
    font.os2 = true;
    font.os2Version = 2;
    font.os2Bytes = 96;
    font.xHeight = 500;
    font.capHeight = 700;
    data_ = buildFont(font);
    bytes_ = FontBytes(data_.data(), static_cast<uint32_t>(data_.size()));
    ASSERT_EQ(FaceStatus::Ok, parseFace(bytes_, &face_));
  }

  // Loads 'I' at `ppem` and fits it; its outline's x and y extents, 26.6.
  void fitBar(const uint32_t ppem, const bool fitX, int32_t* xMin, int32_t* xMax, int32_t* yMax) {
    Rasterizer rasterizer;
    ASSERT_TRUE(rasterizer.allocate(planScratch(face_, ppem, kPoolBytesFlash)));
    const StemFitReferences references = stemFitLines(face_, ppem);
    EpdGlyph metrics{};
    ASSERT_EQ(Status::Ok, rasterizer.load(bytes_, face_, 1, ppem, &metrics));
    ASSERT_EQ(Status::Ok, rasterizer.fit(references, fitX, &metrics));
    const std::vector<int32_t> points = pointsOf(rasterizer);
    *xMin = *xMax = points[0];
    *yMax = points[1];
    for (size_t i = 0; i < points.size(); i += 2) {
      *xMin = std::min(*xMin, points[i]);
      *xMax = std::max(*xMax, points[i]);
      *yMax = std::max(*yMax, points[i + 1]);
    }
  }

  Bytes data_;
  FontBytes bytes_;
  Face face_;
};

TEST_F(StemFitRules, ReadsTheLinesFromOs2) {
  EXPECT_EQ(500, face_.xHeight);
  EXPECT_EQ(700, face_.capHeight);
  const StemFitReferences references = stemFitLines(face_, 20 * 64);
  EXPECT_TRUE(references.hasXHeight);
  EXPECT_EQ(10 * 64, references.xHeight);  // 0.5 em at 20 px
  EXPECT_EQ(14 * 64, references.capHeight);
}

TEST_F(StemFitRules, PutsAStemOnTheGridWithItsFractionAboveIt) {
  // At 20 px the stem's edges are at 145 and 234 (26.6): 89 wide, 1.39 px, whose fraction (25/64) stays. Its low edge
  // goes to the grid at 2 px, the fraction is the gray column right of it.
  int32_t xMin = 0;
  int32_t xMax = 0;
  int32_t yMax = 0;
  fitBar(20 * 64, true, &xMin, &xMax, &yMax);
  EXPECT_EQ(2 * 64, xMin);
  EXPECT_EQ(2 * 64 + 89, xMax);
  // Its flat top at 0.6 em, 12 px, is near no line: a single on its own row, unmoved.
  EXPECT_EQ(12 * 64, yMax);
}

TEST_F(StemFitRules, LeavesTheXAxisAloneWhenAsked) {
  int32_t xMin = 0;
  int32_t xMax = 0;
  int32_t yMax = 0;
  fitBar(20 * 64, false, &xMin, &xMax, &yMax);
  EXPECT_EQ(145, xMin);  // 113 units at 20 px: 144.6
  EXPECT_EQ(234, xMax);
}

TEST_F(StemFitRules, LeavesAGlyphAboveTheSizeCapAlone) {
  int32_t xMin = 0;
  int32_t xMax = 0;
  int32_t yMax = 0;
  fitBar(kStemFitMaxPpem26_6 + 64, true, &xMin, &xMax, &yMax);
  // 49 px: 113 and 183 units are 5.537 and 8.967 px, unmoved.
  EXPECT_EQ(354, xMin);
  EXPECT_EQ(574, xMax);
}

TEST(StemFitBench, TheDeviceBenchExpectsThisOutput) {
  // bench/ttf_raster_main.cpp computes the same hash on the device: every glyph of Source Serif 4 Caption at 14 pt,
  // fitted with the references measured on its 'o', as the bitmaps the engine draws, in the bench's block.
  const std::vector<uint8_t> data = readFont("SourceSerif4Caption/SourceSerif4Caption-Regular.ttf");
  FontBytes bytes(data.data(), static_cast<uint32_t>(data.size()));
  Face face;
  ASSERT_EQ(FaceStatus::Ok, parseFace(bytes, &face));
  Rasterizer rasterizer;
  ASSERT_TRUE(rasterizer.allocate(planScratch(face, ppemFromPoints(40), kPoolBytesFlash, true, true, true)));
  const uint32_t ppem = ppemFromPoints(14);
  const StemFitReferences references = measure(rasterizer, bytes, face, ppem);
  uint32_t hash = ttf_golden::kSeed;
  for (uint16_t g = 0; g < face.numGlyphs; ++g) {
    EpdGlyph metrics{};
    Status status = rasterizer.load(bytes, face, g, ppem, &metrics);
    if (status == Status::Ok) status = rasterizer.fit(references, !face.italic, &metrics);
    if (status == Status::Ok) status = rasterizer.rasterize(rasterizer.output());
    if (status != Status::Ok) continue;
    hash = ttf_golden::hashGlyph(hash, g, metrics, rasterizer.output());
  }
  EXPECT_EQ(ttf_golden::kSerifRegular14ptFitted, hash) << std::hex << hash;
}

TEST(StemFit, PlansRoomForTheMoves) {
  // Two pixels each way on the box the plan would have had: 4 more rows and columns.
  Font font;
  font.unitsPerEm = 1000;
  Glyph notdef;
  notdef.contours = {rect(0, 0, 1000, 1000)};
  font.glyphs = {notdef};
  const Bytes data = buildFont(font);
  FontBytes bytes(data.data(), static_cast<uint32_t>(data.size()));
  Face face;
  ASSERT_EQ(FaceStatus::Ok, parseFace(bytes, &face));
  // At 16 px: the em square, 16 + 2 px a side; fitted, 4 more: 22 x 22 at 2 bits.
  EXPECT_EQ(glyphDataBytes(18, 18, true), planScratch(face, 16 * 64, kPoolBytesFlash).outputBytes);
  EXPECT_EQ(glyphDataBytes(22, 22, true), planScratch(face, 16 * 64, kPoolBytesFlash, false, false, true).outputBytes);
}

}  // namespace
