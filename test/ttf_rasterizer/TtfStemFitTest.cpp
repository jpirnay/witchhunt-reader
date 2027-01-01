// The stem fitter (TtfStemFit.h) against its reference, tools/stem-fitter/stemfit.py: every glyph of a few test fonts
// at a few sizes, fitted point for point as the reference fits it (stem_fit_golden.h, which gen_golden.py writes).
// Then the gates and the rules that the golden fonts do not show on their own.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <map>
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

// The references as the engine measures them (TtfFontSet::fitReferences without the bold): the OS/2 lines, then 'o';
// for a shaped script, its own characters.
StemFitReferences measure(Rasterizer& rasterizer, FontBytes& bytes, const Face& face, const uint32_t ppem,
                          const FitScript script = FitScript::Default) {
  if (script != FitScript::Default) {
    StemFitReferences references;
    EXPECT_EQ(Status::Ok, rasterizer.measureScript(bytes, face, ppem, Strength{}, script, &references));
    return references;
  }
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
  ScratchPlan plan = planScratch(face, ppem);
  plan.outputBytes = kMaxOutputBytes;
  ASSERT_TRUE(rasterizer.allocate(plan));

  const auto script = static_cast<FitScript>(c.script);
  const StemFitReferences references = measure(rasterizer, bytes, face, ppem, script);
  EXPECT_EQ(c.stdX, references.stdWidth[0]);
  EXPECT_EQ(c.stdY, references.stdWidth[1]);
  if (script != FitScript::Default) {
    ASSERT_TRUE(references.fits);
    EXPECT_EQ(c.line != 0, references.hasXHeight);  // the top line takes the x-height's place
    EXPECT_EQ(c.line != 0, references.marksFollow);
    if (c.line != 0) {
      EXPECT_EQ(c.line, references.xHeight);
    }
    EXPECT_FALSE(references.hasCapHeight);
  }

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
    ASSERT_TRUE(rasterizer.allocate(planScratch(face_, ppem)));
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

TEST(StemFitRow, TheRoundLettersRowIsTakenOnlyWhereTheFlatOnesReachIt) {
  Font font;
  font.glyphs.resize(3);
  font.glyphs[0].contours = {rect(0, 0, 64, 64)};
  std::vector<Point> flat = rect(100, 0, 400, 500);
  std::reverse(flat.begin(), flat.end());
  font.glyphs[1].contours = {flat};  // 'x', as high as the line
  std::vector<Point> round = rect(100, 0, 400, 520);
  std::reverse(round.begin(), round.end());
  font.glyphs[2].contours = {round};  // 'o', 0.02 em higher
  font.cmap = {{'o', 2}, {'x', 1}};
  font.os2 = true;
  font.os2Version = 2;
  font.os2Bytes = 96;
  font.xHeight = 500;
  const Bytes data = buildFont(font);
  FontBytes bytes(data.data(), static_cast<uint32_t>(data.size()));
  Face face;
  ASSERT_EQ(FaceStatus::Ok, parseFace(bytes, &face));
  struct {
    uint32_t ppem;
    int32_t row;
  } const sizes[] = {
      {40 * 64, 21},  // the line at 1280, 'o' at 1331: row 21 (1344), 64 up, which 'x' just reaches
      {2528, 20},     // at 1264 and 1315: row 21 is 80 up, so both take the line's own, 20
  };
  for (const auto& [ppem, row] : sizes) {
    SCOPED_TRACE(ppem);
    Rasterizer rasterizer;
    ASSERT_TRUE(rasterizer.allocate(planScratch(face, ppem)));
    StemFitReferences references = stemFitLines(face, ppem);
    EpdGlyph metrics{};
    ASSERT_EQ(Status::Ok, rasterizer.load(bytes, face, 2, ppem, &metrics));
    ASSERT_EQ(Status::Ok, rasterizer.measureStemFit(&references));
    EXPECT_EQ(row * 64, references.xHeightRow);
    ASSERT_EQ(Status::Ok, rasterizer.load(bytes, face, 1, ppem, &metrics));
    ASSERT_EQ(Status::Ok, rasterizer.fit(references, true, &metrics));
    EXPECT_EQ(row, metrics.top);
  }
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

TEST(StemFitScripts, TakesACodePointsScriptFromItsBlock) {
  EXPECT_EQ(FitScript::Default, fitScriptOf('a'));
  EXPECT_EQ(FitScript::Default, fitScriptOf(0x4E00));  // CJK: fitted as the default, on the face's 'o' and OS/2
  EXPECT_EQ(FitScript::Default, fitScriptOf(0x05FF));
  EXPECT_EQ(FitScript::Arabic, fitScriptOf(0x0600));
  EXPECT_EQ(FitScript::Arabic, fitScriptOf(0x0644));
  EXPECT_EQ(FitScript::Default, fitScriptOf(0x0700));  // Syriac
  EXPECT_EQ(FitScript::Arabic, fitScriptOf(0x0750));
  EXPECT_EQ(FitScript::Arabic, fitScriptOf(0x08FF));
  EXPECT_EQ(FitScript::Arabic, fitScriptOf(0xFB50));
  EXPECT_EQ(FitScript::Arabic, fitScriptOf(0xFEFF));
  EXPECT_EQ(FitScript::Devanagari, fitScriptOf(0x0900));
  EXPECT_EQ(FitScript::Devanagari, fitScriptOf(0x097F));
  EXPECT_EQ(FitScript::Devanagari, fitScriptOf(0x1CD0));
  EXPECT_EQ(FitScript::Devanagari, fitScriptOf(0x1CFF));
  EXPECT_EQ(FitScript::Devanagari, fitScriptOf(0xA8E0));
  EXPECT_EQ(FitScript::Bengali, fitScriptOf(0x0980));
  EXPECT_EQ(FitScript::Bengali, fitScriptOf(0x09FF));
  EXPECT_EQ(FitScript::Unfitted, fitScriptOf(0x0A00));  // Gurmukhi to Sinhala: no rules yet
  EXPECT_EQ(FitScript::Unfitted, fitScriptOf(0x0D9A));
  EXPECT_EQ(FitScript::Unfitted, fitScriptOf(0x0DFF));
  EXPECT_EQ(FitScript::Default, fitScriptOf(0x0E01));  // Thai
  EXPECT_EQ(FitScript::Myanmar, fitScriptOf(0x1000));
  EXPECT_EQ(FitScript::Myanmar, fitScriptOf(0x109F));
  EXPECT_EQ(FitScript::Default, fitScriptOf(0x10A0));  // Georgian
  EXPECT_EQ(FitScript::Myanmar, fitScriptOf(0xAA60));
}

TEST(StemFitScripts, TakesAFacesShapedScriptFromItsCharacters) {
  const struct {
    bool fixture;
    const char* file;
    FitScript script;
  } kFaces[] = {
      {true, "NotoSansDevanagari-Shaping-Regular.ttf", FitScript::Devanagari},
      {true, "NotoSansBengali-Book-Regular.ttf", FitScript::Bengali},
      {true, "NotoNaskhArabic-Shaping-Regular.ttf", FitScript::Arabic},
      {true, "NotoSansMyanmar-Shaping-Regular.ttf", FitScript::Myanmar},
      {false, "NotoSans/NotoSans-Regular.ttf", FitScript::Devanagari},  // Latin with a Devanagari block
      {false, "SourceSerif4Caption/SourceSerif4Caption-Regular.ttf", FitScript::Default},
      {true, "NotoSansJP-TrueType.ttf", FitScript::Default},
  };
  for (const auto& f : kFaces) {
    const std::vector<uint8_t> data = f.fixture ? readFixture(f.file) : readFont(f.file);
    ASSERT_FALSE(data.empty()) << f.file;
    FontBytes bytes(data.data(), static_cast<uint32_t>(data.size()));
    Face face;
    ASSERT_EQ(FaceStatus::Ok, parseFace(bytes, &face));
    FitScript script = FitScript::Shaped;
    ASSERT_TRUE(shapedScriptOf(bytes, face, &script)) << f.file;
    EXPECT_EQ(f.script, script) << f.file;
  }
}

// A font of a Devanagari-like base with a flat top at 0.615 em, 12.3 px at 20 px per em, off the grid, under every
// character of the script's top line; and marks above it.
class StemFitShaped : public ::testing::Test {
 protected:
  static constexpr uint32_t kPpem = 20 * 64;

  void build(const std::map<uint32_t, uint16_t>& extra) {
    Font font;
    font.unitsPerEm = 1000;
    Glyph notdef;
    notdef.contours = {rect(0, 0, 64, 64)};
    font.glyphs = {notdef, clockwise(100, 0, 500, 615), clockwise(200, 700, 300, 800), clockwise(200, 600, 300, 800),
                   clockwise(200, 580, 300, 800)};
    for (const uint32_t cp : {0x0915, 0x0928, 0x092E, 0x0909, 0x091B, 0x091F, 0x0920, 0x0921}) font.cmap[cp] = 1;
    for (const auto& [cp, glyph] : extra) font.cmap[cp] = glyph;
    data_ = buildFont(font);
    bytes_ = FontBytes(data_.data(), static_cast<uint32_t>(data_.size()));
    ASSERT_EQ(FaceStatus::Ok, parseFace(bytes_, &face_));
    ASSERT_TRUE(rasterizer_.allocate(planScratch(face_, kPpem)));
  }

  // A glyph of one TrueType (clockwise) rectangle.
  static Glyph clockwise(const int16_t x0, const int16_t y0, const int16_t x1, const int16_t y1) {
    std::vector<Point> contour = rect(x0, y0, x1, y1);
    std::reverse(contour.begin(), contour.end());
    Glyph glyph;
    glyph.contours = {contour};
    glyph.advance = 600;
    return glyph;
  }

  // Glyph `glyph`'s points as loaded, then as fitted with `references`.
  void loadAndFit(const uint16_t glyph, const StemFitReferences& references, std::vector<int32_t>* before,
                  std::vector<int32_t>* after) {
    EpdGlyph metrics{};
    ASSERT_EQ(Status::Ok, rasterizer_.load(bytes_, face_, glyph, kPpem, &metrics));
    *before = pointsOf(rasterizer_);
    ASSERT_EQ(Status::Ok, rasterizer_.fit(references, true, &metrics));
    *after = pointsOf(rasterizer_);
  }

  Bytes data_;
  FontBytes bytes_;
  Face face_;
  Rasterizer rasterizer_;
};

TEST_F(StemFitShaped, TakesTheTopLineFromTheScriptsCharacters) {
  build({});
  StemFitReferences references;
  ASSERT_EQ(Status::Ok, rasterizer_.measureScript(bytes_, face_, kPpem, Strength{}, FitScript::Shaped, &references));
  EXPECT_TRUE(references.fits);
  EXPECT_TRUE(references.marksFollow);
  ASSERT_TRUE(references.hasXHeight);
  EXPECT_EQ(787, references.xHeight);  // 615 units at 20 px: 787.2
  EXPECT_EQ(768, references.xHeightRow);
  EXPECT_FALSE(references.hasCapHeight);
}

TEST_F(StemFitShaped, MovesAMarkAboveTheLineWithIt) {
  build({});
  StemFitReferences references;
  ASSERT_EQ(Status::Ok,
            rasterizer_.measureScript(bytes_, face_, kPpem, Strength{}, FitScript::Devanagari, &references));
  const int32_t shift = references.xHeightRow - references.xHeight;
  ASSERT_EQ(-19, shift);
  // Wholly above the line (glyph 2), and reaching below it by less than the tolerance (glyph 3: 768 against 787, a
  // tolerance of 32 at 20 px): each point moves down with the line, by as much, and nothing else.
  for (const uint16_t glyph : {2, 3}) {
    std::vector<int32_t> before;
    std::vector<int32_t> after;
    loadAndFit(glyph, references, &before, &after);
    ASSERT_EQ(before.size(), after.size());
    for (size_t i = 0; i < before.size(); i += 2) {
      EXPECT_EQ(before[i], after[i]) << "glyph " << glyph << " point " << i / 2;
      EXPECT_EQ(before[i + 1] + shift, after[i + 1]) << "glyph " << glyph << " point " << i / 2;
    }
  }
}

TEST_F(StemFitShaped, FitsAGlyphReachingBelowTheLineAsAnyOther) {
  build({});
  StemFitReferences references;
  ASSERT_EQ(Status::Ok,
            rasterizer_.measureScript(bytes_, face_, kPpem, Strength{}, FitScript::Devanagari, &references));
  StemFitReferences noMarks = references;
  noMarks.marksFollow = false;
  // Glyph 4 starts at 742, 45 below the line.
  std::vector<int32_t> before;
  std::vector<int32_t> asShaped;
  std::vector<int32_t> asAnyOther;
  loadAndFit(4, references, &before, &asShaped);
  loadAndFit(4, noMarks, &before, &asAnyOther);
  EXPECT_EQ(asAnyOther, asShaped);
}

TEST_F(StemFitShaped, CountsAShapedScriptWithoutRulesAsOneMore) {
  build({{0x0A15, 1}});  // and a Gurmukhi KA: a glyph key may be Gurmukhi's
  FitScript script = FitScript::Shaped;
  ASSERT_TRUE(shapedScriptOf(bytes_, face_, &script));
  EXPECT_EQ(FitScript::Default, script);
  StemFitReferences references;
  ASSERT_EQ(Status::Ok, rasterizer_.measureScript(bytes_, face_, kPpem, Strength{}, FitScript::Unfitted, &references));
  EXPECT_FALSE(references.fits);
}

TEST_F(StemFitShaped, LeavesAFaceOfSeveralShapedScriptsUnfitted) {
  build({{0x0644, 1}});  // and an Arabic lam
  FitScript script = FitScript::Shaped;
  ASSERT_TRUE(shapedScriptOf(bytes_, face_, &script));
  EXPECT_EQ(FitScript::Default, script);
  StemFitReferences references;
  ASSERT_EQ(Status::Ok, rasterizer_.measureScript(bytes_, face_, kPpem, Strength{}, FitScript::Shaped, &references));
  EXPECT_FALSE(references.fits);
  // A code point's glyph names its script itself: the Devanagari references are still there.
  ASSERT_EQ(Status::Ok,
            rasterizer_.measureScript(bytes_, face_, kPpem, Strength{}, FitScript::Devanagari, &references));
  EXPECT_TRUE(references.fits);
  EXPECT_TRUE(references.hasXHeight);
}

TEST(StemFitBench, TheDeviceBenchExpectsThisOutput) {
  // bench/ttf_raster_main.cpp computes the same hash on the device: every glyph of Source Serif 4 Caption at 14 pt,
  // fitted with the references measured on its 'o', as the bitmaps the engine draws, in the bench's block.
  const std::vector<uint8_t> data = readFont("SourceSerif4Caption/SourceSerif4Caption-Regular.ttf");
  FontBytes bytes(data.data(), static_cast<uint32_t>(data.size()));
  Face face;
  ASSERT_EQ(FaceStatus::Ok, parseFace(bytes, &face));
  Rasterizer rasterizer;
  ASSERT_TRUE(rasterizer.allocate(planScratch(face, ppemFromPoints(40), true, true, true)));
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
  EXPECT_EQ(glyphDataBytes(18, 18, true), planScratch(face, 16 * 64).outputBytes);
  EXPECT_EQ(glyphDataBytes(22, 22, true), planScratch(face, 16 * 64, false, false, true).outputBytes);
}

}  // namespace
