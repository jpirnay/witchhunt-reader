// Drawing a glyph at another size than its own (emitScaledGlyphPixels).
//
// Shrinking (a scale below 1): text the book sets smaller than the body, small
// caps, superscripts. Nearest-neighbour point sampling skipped whole source rows and columns (a 0.75 shrink drops
// every fourth), so a one-pixel stroke on a skipped row vanished and stems came out uneven, and it emitted no
// anti-aliasing levels at all. The glyph is integrated over the area each destination pixel covers instead, as
// enlarging a little does, and re-quantised into the font's four ink levels.
//
// Enlarging from kSmoothedFrom on, a drop cap above all: integrating areas repeated each source pixel, so a letter at
// 4x had 4-pixel steps and a grey rim as wide. The smoothed one is measured here for what that got wrong.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "GlyphKey.h"
#include "ScaledGlyphResample.h"

namespace {

// A 2-bit glyph from rows of '0'..'3' (ink levels), packed as the fonts store them: four pixels a byte, the first in
// the high bits, rows back to back.
struct Glyph {
  int w = 0;
  int h = 0;
  std::vector<uint8_t> bits;
};

Glyph glyphOf(const std::vector<std::string>& rows) {
  Glyph g;
  g.h = static_cast<int>(rows.size());
  g.w = static_cast<int>(rows[0].size());
  g.bits.assign((g.w * g.h + 3) / 4, 0);
  for (int y = 0; y < g.h; ++y) {
    for (int x = 0; x < g.w; ++x) {
      const int pos = y * g.w + x;
      g.bits[pos >> 2] |= static_cast<uint8_t>((rows[y][x] - '0') << ((3 - (pos & 3)) * 2));
    }
  }
  return g;
}

using Pixels = std::set<std::pair<int, int>>;

// The destination pixels whose ink level is in `drawMask` (bit n: level n), shrunk to `scale`.
Pixels shrink(const Glyph& g, const TextScale scale, const uint8_t drawMask) {
  const int dstW = scale.apply(g.w);
  const int dstH = scale.apply(g.h);
  Pixels out;
  emitScaledGlyphPixels(g.bits.data(), true, g.w, g.h, dstW, dstH, scale, drawMask,
                        [&out](const int x, const int y) { out.insert({x, y}); });
  return out;
}

constexpr uint8_t kAnyInk = 0x0E;   // levels 1-3: what the black-and-white pass draws
constexpr uint8_t kGreys = 0x06;    // levels 1-2
constexpr uint8_t kFullInk = 0x08;  // level 3

}  // namespace

TEST(ScaledGlyphShrink, AOnePixelStrokeSurvives) {
  // A crossbar on source row 4 of 12. At 0.75 point sampling reads rows 0, 1, 2, 3, 5, 6, 7, 9, 10: never 4 or 8.
  std::vector<std::string> rows(12, "00000000");
  rows[4] = "33333333";
  const Pixels drawn = shrink(glyphOf(rows), TextScale::ratio(3, 4), kAnyInk);
  EXPECT_FALSE(drawn.empty()) << "the stroke vanished";
}

TEST(ScaledGlyphShrink, AnEdgeAcrossAPixelIsGrey) {
  // A stem three pixels wide, shrunk to 0.75: destination columns 0 and 1 lie inside it, column 2 covers a quarter
  // of stem (source x 2.67 to 4), so it is a grey edge, not black and not missing.
  const Glyph stem = glyphOf(std::vector<std::string>(8, "33300000"));
  const Pixels black = shrink(stem, TextScale::ratio(3, 4), kFullInk);
  const Pixels grey = shrink(stem, TextScale::ratio(3, 4), kGreys);
  ASSERT_FALSE(black.empty());
  ASSERT_FALSE(grey.empty()) << "no anti-aliasing levels";
  for (const auto& [x, y] : black) EXPECT_LT(x, 2) << "black at column " << x;
  for (const auto& [x, y] : grey) EXPECT_EQ(x, 2) << "grey at column " << x;
}

namespace {

// The levels of `g` enlarged to `scale`, row by row, from one pass per level, as the screen's passes draw them.
std::vector<std::vector<int>> enlarge(const Glyph& g, const TextScale scale) {
  const int dstW = scale.apply(g.w);
  const int dstH = scale.apply(g.h);
  std::vector<std::vector<int>> out(dstH, std::vector<int>(dstW, 0));
  for (int level = 1; level <= 3; ++level) {
    emitScaledGlyphPixels(g.bits.data(), true, g.w, g.h, dstW, dstH, scale, static_cast<uint8_t>(1u << level),
                          [&](const int x, const int y) {
                            ASSERT_TRUE(x >= 0 && x < dstW && y >= 0 && y < dstH);
                            EXPECT_EQ(0, out[y][x]) << "two levels at one pixel";
                            out[y][x] = level;
                          });
  }
  return out;
}

int inkOf(const std::vector<std::vector<int>>& levels) {
  int ink = 0;
  for (const auto& row : levels) {
    for (const int level : row) ink += level;
  }
  return ink;
}

constexpr TextScale kFourTimes = TextScale::percent(400);

}  // namespace

// A diagonal edge, one source pixel a row. Repeated pixels leave steps of four; each row of the smoothed edge starts
// one pixel on from the last, give or take one.
TEST(ScaledGlyphEnlarge, ADiagonalHasNoSteps) {
  std::vector<std::string> rows;
  for (int y = 0; y < 12; ++y) rows.push_back(std::string(y, '0') + std::string(24 - y, '3'));
  const auto levels = enlarge(glyphOf(rows), kFourTimes);
  int before = -1;
  for (int y = 8; y < 40; ++y) {  // clear of the ends
    int start = 0;
    while (levels[y][start] < 2) ++start;
    if (before >= 0) {
      EXPECT_GE(start - before, 0) << "row " << y;
      EXPECT_LE(start - before, 2) << "row " << y;
    }
    before = start;
  }
}

// The grey at an edge is there to soften one step of the panel's pixels: a rim of four is a blurred letter.
TEST(ScaledGlyphEnlarge, AGreyRimDoesNotGrowWithTheScale) {
  const Glyph stem = glyphOf(std::vector<std::string>(8, "0133310"));
  for (const int percent : {200, 300, 400}) {
    const auto levels = enlarge(stem, TextScale::percent(percent));
    const auto& row = levels[levels.size() / 2];
    const auto grey = std::count_if(row.begin(), row.end(), [](const int level) { return level == 1 || level == 2; });
    EXPECT_LE(grey, 2) << percent << "%";
    EXPECT_GE(std::count(row.begin(), row.end(), 3), 3 * percent / 100 - 1) << percent << "%";
  }
}

// Bolder or lighter than its text, a drop cap looks like another font. A round letter, so that every slope is in it.
TEST(ScaledGlyphEnlarge, TheStrokesKeepTheirWeight) {
  std::vector<std::string> rows;
  for (int y = 0; y < 20; ++y) {
    std::string row;
    for (int x = 0; x < 20; ++x) {
      const int d = (2 * x - 19) * (2 * x - 19) + (2 * y - 19) * (2 * y - 19);
      row += d < 18 * 18 && d > 11 * 11 ? '3' : '0';
    }
    rows.push_back(row);
  }
  const Glyph ring = glyphOf(rows);
  const int ink = inkOf(enlarge(ring, TextScale()));
  for (const int percent : {140, 160, 200, 250, 330, 400}) {
    const double grown = inkOf(enlarge(ring, TextScale::percent(percent))) / (percent / 100.0) / (percent / 100.0);
    EXPECT_NEAR(1.0, grown / ink, 0.04) << percent << "%";
  }
}

// What the letter is made of must still be there: a hairline, a dot, and ink on the bitmap's border.
TEST(ScaledGlyphEnlarge, ThinStrokesAndBordersStay) {
  for (const char* row : {"0003000", "0002000", "3000000", "0000003"}) {
    EXPECT_GT(inkOf(enlarge(glyphOf(std::vector<std::string>(6, row)), kFourTimes)), 0) << row;
  }
  EXPECT_GT(inkOf(enlarge(glyphOf({"000", "030", "000"}), kFourTimes)), 0) << "a dot";
  const auto solid = enlarge(glyphOf(std::vector<std::string>(6, "333333")), kFourTimes);
  EXPECT_EQ(3, solid[12][0]) << "a stem at the bitmap's border lost its edge";
  EXPECT_EQ(3, solid[12][23]);
}

// Mirrored letters come out mirrored: the middle of a pixel is taken, not its start.
TEST(ScaledGlyphEnlarge, NeitherSideIsFavoured) {
  const std::vector<std::string> rows = {"0013300", "0133000", "1330000", "3300013", "0133331"};
  std::vector<std::string> mirrored = rows;
  for (auto& row : mirrored) std::reverse(row.begin(), row.end());
  for (const int percent : {200, 400}) {
    const auto levels = enlarge(glyphOf(rows), TextScale::percent(percent));
    auto other = enlarge(glyphOf(mirrored), TextScale::percent(percent));
    for (auto& row : other) std::reverse(row.begin(), row.end());
    // A centre between two pixels goes to one of them, and with it the rounding of a level that is exactly between two.
    int apart = 0;
    for (size_t y = 0; y < levels.size(); ++y) {
      for (size_t x = 0; x < levels[y].size(); ++x) apart += std::abs(levels[y][x] - other[y][x]);
    }
    EXPECT_LE(apart, static_cast<int>(levels.size())) << percent << "%";
  }
}

// Every size a glyph can have, and the largest scales: nothing outside the bitmap is drawn or read (the sanitizers of
// CI see a read), and no sum overflows.
TEST(ScaledGlyphEnlarge, AnySizeAndScaleStaysInside) {
  for (const int w : {1, 2, 5, 255}) {
    for (const int h : {1, 3, 255}) {
      const Glyph solid = glyphOf(std::vector<std::string>(h, std::string(w, '3')));
      for (const int percent : {140, 141, 199, 400, 1600}) {
        if (w * h > 1000 && percent > 400) continue;
        const auto levels = enlarge(solid, TextScale::percent(percent));
        // Rounding takes the corners, so a stroke one or two pixels wide is dark grey at the small scales, and a glyph
        // of one single pixel, which no font has, a light one.
        const int least = w * h == 1 ? 1 : std::min(w, h) < 3 ? 2 : 3;
        EXPECT_GE(levels[levels.size() / 2][levels[0].size() / 2], least) << w << "x" << h << " at " << percent << "%";
      }
    }
  }
}

// A shaped run's glyph keys share the mask cache with code points. Its key keeps them apart: glyph 0x41 and 'A' have
// the same 16 bits, and one's mask must never be served for the other.
TEST(ScaledGlyphResample, AGlyphKeyHasACacheKeyOfItsOwn) {
  constexpr ScaledGlyphKey glyph = scaledGlyphKeyOf(glyph_key::of(0x41));
  EXPECT_EQ(0x41, glyph.id);
  EXPECT_EQ(1, glyph.kind);
  EXPECT_TRUE(glyph.cacheable);
  constexpr ScaledGlyphKey letter = scaledGlyphKeyOf('A');
  EXPECT_EQ(0x41, letter.id);
  EXPECT_EQ(0, letter.kind);
  EXPECT_TRUE(letter.cacheable);

  EXPECT_EQ(0xFFFF, scaledGlyphKeyOf(glyph_key::kLast).id);  // the last glyph key, and the last BMP code point
  EXPECT_EQ(1, scaledGlyphKeyOf(glyph_key::kLast).kind);
  EXPECT_EQ(0xFFFF, scaledGlyphKeyOf(0xFFFF).id);
  EXPECT_EQ(0, scaledGlyphKeyOf(0xFFFF).kind);

  EXPECT_FALSE(scaledGlyphKeyOf(0x1F600).cacheable);  // above the BMP
  EXPECT_FALSE(scaledGlyphKeyOf(0x10FFFF).cacheable);
  EXPECT_FALSE(scaledGlyphKeyOf(glyph_key::kLast + 1).cacheable);
}

// The cache's own match (GfxRenderer's find): an entry stored for 'A' never serves glyph 0x41 of the same font at the
// same scale, size and drawMask, nor one stored for glyph 0x41 'A'.
TEST(ScaledGlyphResample, AGlyphKeyAndACodePointNeverShareAnEntry) {
  const int fontData = 0;  // stands for one style's EpdFontData
  constexpr TextScale kScale = TextScale::ratio(3, 2);
  const auto storedFor = [&](const ScaledGlyphKey& key) {
    ScaledGlyphEntry e{};
    e.fontData = &fontData;
    e.scaleRaw = kScale.raw();
    e.id = key.id;
    e.kind = key.kind;
    e.sel = 3;
    e.w = 10;
    e.h = 12;
    return e;
  };
  const ScaledGlyphKey letter = scaledGlyphKeyOf('A');
  const ScaledGlyphKey glyph = scaledGlyphKeyOf(glyph_key::of(0x41));
  ASSERT_EQ(letter.id, glyph.id);
  EXPECT_TRUE(scaledGlyphEntryMatches(storedFor(letter), &fontData, letter, kScale, 3, 10, 12));
  EXPECT_TRUE(scaledGlyphEntryMatches(storedFor(glyph), &fontData, glyph, kScale, 3, 10, 12));
  EXPECT_FALSE(scaledGlyphEntryMatches(storedFor(letter), &fontData, glyph, kScale, 3, 10, 12));
  EXPECT_FALSE(scaledGlyphEntryMatches(storedFor(glyph), &fontData, letter, kScale, 3, 10, 12));
  // Every other part of the key tells entries apart too.
  const int otherFont = 0;
  const ScaledGlyphEntry e = storedFor(letter);
  EXPECT_FALSE(scaledGlyphEntryMatches(e, &otherFont, letter, kScale, 3, 10, 12));
  EXPECT_FALSE(scaledGlyphEntryMatches(e, &fontData, scaledGlyphKeyOf('B'), kScale, 3, 10, 12));
  EXPECT_FALSE(scaledGlyphEntryMatches(e, &fontData, letter, TextScale::fromRaw(kScale.raw() + 1), 3, 10, 12));
  EXPECT_FALSE(scaledGlyphEntryMatches(e, &fontData, letter, kScale, 1, 10, 12));
  EXPECT_FALSE(scaledGlyphEntryMatches(e, &fontData, letter, kScale, 3, 11, 12));
  EXPECT_FALSE(scaledGlyphEntryMatches(e, &fontData, letter, kScale, 3, 10, 13));
}
