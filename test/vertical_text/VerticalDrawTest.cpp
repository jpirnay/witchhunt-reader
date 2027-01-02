#include <GfxRenderer.h>
#include <gtest/gtest.h>

#include <string>

#include "AllocationCounter.h"
#include "Epub/TurnedFrame.h"
#include "Epub/VerticalDraw.h"

namespace {

constexpr int kFontId = 1;

void expectCall(const GfxRenderer::DrawCall& call, const std::string& text, const GfxRenderer::Orientation frame,
                const int x, const int y) {
  EXPECT_EQ(text, call.text);
  EXPECT_EQ(frame, call.frame) << text;
  EXPECT_EQ(x, call.x) << text;
  EXPECT_EQ(y, call.y) << text;
}

}  // namespace

// em 10, ascender 16: baseline 50 + 16 = 66, axis 66 - (380 + 50) / 100 = 62, upright x = 479 - 62 - 10 / 2 = 412,
// upright y = pen + (880 + 50) / 100 - 16 = pen - 7. Pens: 日 100, 本 110, Latin 120, 語 170.
TEST(VerticalDraw, UprightPiecesDrawInTheReadersFrameRunsInTheTurnedFrame) {
  GfxRenderer r;
  r.setOrientation(GfxRenderer::Portrait);
  r.setDrawOrientation(GfxRenderer::LandscapeCounterClockwise);
  drawTextVertical(r, kFontId, 100, 50, "日本Latin語", EpdFontFamily::REGULAR, TextScale(), ColumnMarks::Standard);
  ASSERT_EQ(4u, r.drawCalls.size());
  expectCall(r.drawCalls[0], "日", GfxRenderer::Portrait, 412, 93);
  expectCall(r.drawCalls[1], "本", GfxRenderer::Portrait, 412, 103);
  expectCall(r.drawCalls[2], "Latin", GfxRenderer::LandscapeCounterClockwise, 120, 50);
  expectCall(r.drawCalls[3], "語", GfxRenderer::Portrait, 412, 163);
  EXPECT_EQ(GfxRenderer::LandscapeCounterClockwise, r.getOrientation());
  EXPECT_EQ(80,
            verticalTextAdvance(r, kFontId, "日本Latin語", EpdFontFamily::REGULAR, TextScale(), ColumnMarks::Standard));
}

// A scan pass draws the text as is, and must also ask for 一 in the word's style: the draw pass measures the column
// with it, and an unprewarmed glyph is a miss on an SD or TTF font.
TEST(VerticalDraw, AScanPassRecordsTheEmGlyphInTheWordsStyle) {
  GfxRenderer r;
  r.scanning = true;
  drawTextVertical(r, kFontId, 100, 50, "日本", EpdFontFamily::BOLD, TextScale(), ColumnMarks::Standard);
  bool askedForOneInBold = false;
  for (const auto& q : r.hasGlyphQueries) askedForOneInBold |= q.first == 0x4E00 && q.second == EpdFontFamily::BOLD;
  EXPECT_TRUE(askedForOneInBold);
  ASSERT_EQ(1u, r.drawCalls.size());
  EXPECT_EQ("日本", r.drawCalls[0].text);
}

// An italic that leaves Han to the upright face (BackupFont) has no 一: the upright one's advance is the column's em,
// not the ascender (16), which stands in only where neither face has it.
TEST(VerticalDraw, AnItalicWithoutHanTakesTheUprightFacesEm) {
  GfxRenderer full, compact;
  compact.compactFont = kFontId;
  compact.compactKeepsMarks = true;
  for (GfxRenderer* const r : {&full, &compact}) {
    r->setOrientation(GfxRenderer::Portrait);
    r->setDrawOrientation(GfxRenderer::LandscapeCounterClockwise);
    for (const auto style : {EpdFontFamily::ITALIC, EpdFontFamily::BOLD_ITALIC}) {
      EXPECT_EQ(10, columnEm(*r, kFontId, style, TextScale()));
      EXPECT_EQ(15, columnEm(*r, kFontId, style, TextScale::ratio(3, 2)));
      drawCombinedVertical(*r, kFontId, 100, 50, "13", style, TextScale());
      drawTextVertical(*r, kFontId, 110, 50, "。「", style, TextScale(), ColumnMarks::Standard);
    }
  }
  ASSERT_EQ(6u, full.drawCalls.size());
  ASSERT_EQ(6u, compact.drawCalls.size());
  for (size_t i = 0; i < full.drawCalls.size(); ++i) {
    const auto& expected = full.drawCalls[i];
    expectCall(compact.drawCalls[i], expected.text, expected.frame, expected.x, expected.y);
    EXPECT_EQ(expected.scale, compact.drawCalls[i].scale) << expected.text;
    EXPECT_EQ(expected.style, compact.drawCalls[i].style) << expected.text;
  }
}

TEST(VerticalDraw, AFontWithoutHanInEitherFaceKeepsTheAscenderAsItsEm) {
  const GfxRenderer r;
  EXPECT_EQ(16, columnEm(r, GfxRenderer::LATIN_FONT, EpdFontFamily::REGULAR, TextScale()));
  EXPECT_EQ(16, columnEm(r, GfxRenderer::LATIN_FONT, EpdFontFamily::ITALIC, TextScale()));
}

// The scan pass must record the 一 the draw pass will measure with: the upright face's.
TEST(VerticalDraw, AScanPassRecordsTheUprightEmGlyphForAnItalicWithoutHan) {
  GfxRenderer r;
  r.scanning = true;
  r.compactFont = kFontId;
  r.compactKeepsMarks = true;
  drawTextVertical(r, kFontId, 100, 50, "。", EpdFontFamily::BOLD_ITALIC, TextScale(), ColumnMarks::Standard);
  bool askedForOneInBold = false;
  for (const auto& q : r.hasGlyphQueries) askedForOneInBold |= q.first == 0x4E00 && q.second == EpdFontFamily::BOLD;
  EXPECT_TRUE(askedForOneInBold);
}

TEST(VerticalDraw, AScaledColumnRoundsOnceAsLayoutDoes) {
  GfxRenderer r;
  r.setOrientation(GfxRenderer::Portrait);
  r.setDrawOrientation(GfxRenderer::LandscapeCounterClockwise);
  EXPECT_EQ(15, columnEm(r, kFontId, EpdFontFamily::REGULAR, TextScale::ratio(3, 2)));
  drawTextVertical(r, kFontId, 100, 50, "日本Latin語", EpdFontFamily::REGULAR, TextScale::ratio(3, 2),
                   ColumnMarks::Standard);
  ASSERT_EQ(4u, r.drawCalls.size());
  expectCall(r.drawCalls[0], "日", GfxRenderer::Portrait, 404, 89);
  expectCall(r.drawCalls[1], "本", GfxRenderer::Portrait, 404, 104);
  expectCall(r.drawCalls[2], "Latin", GfxRenderer::LandscapeCounterClockwise, 130, 50);
  expectCall(r.drawCalls[3], "語", GfxRenderer::Portrait, 404, 194);
  for (const auto& call : r.drawCalls) EXPECT_EQ(TextScale::ratio(3, 2), call.scale);
  EXPECT_EQ(120, verticalTextAdvance(r, kFontId, "日本Latin語", EpdFontFamily::REGULAR, TextScale::ratio(3, 2),
                                     ColumnMarks::Standard));
}

TEST(VerticalDraw, ALongSidewaysRunIsDrawnInPiecesAtTheirPens) {
  GfxRenderer r;
  r.setOrientation(GfxRenderer::Portrait);
  r.setDrawOrientation(GfxRenderer::LandscapeCounterClockwise);
  const std::string text(70, 'a');
  drawTextVertical(r, kFontId, 100, 50, text.c_str(), EpdFontFamily::REGULAR, TextScale(), ColumnMarks::Standard);
  ASSERT_EQ(2u, r.drawCalls.size());
  EXPECT_EQ(64u, r.drawCalls[0].text.size());
  EXPECT_EQ(100, r.drawCalls[0].x);
  EXPECT_EQ(6u, r.drawCalls[1].text.size());
  EXPECT_EQ(740, r.drawCalls[1].x);
  EXPECT_EQ(700,
            verticalTextAdvance(r, kFontId, text.c_str(), EpdFontFamily::REGULAR, TextScale(), ColumnMarks::Standard));
}

TEST(VerticalDraw, ACombiningMarkStaysOnItsBase) {
  GfxRenderer r;
  r.setOrientation(GfxRenderer::Portrait);
  r.setDrawOrientation(GfxRenderer::LandscapeCounterClockwise);
  const std::string text = "か\u3099";
  drawTextVertical(r, kFontId, 100, 50, text.c_str(), EpdFontFamily::REGULAR, TextScale(), ColumnMarks::Standard);
  ASSERT_EQ(1u, r.drawCalls.size());
  EXPECT_EQ(6u, r.drawCalls[0].text.size());
  EXPECT_EQ(10,
            verticalTextAdvance(r, kFontId, text.c_str(), EpdFontFamily::REGULAR, TextScale(), ColumnMarks::Standard));
}

TEST(VerticalDraw, TheReadersFrameIsTheHeldOne) {
  for (int held = 0; held < 4; ++held) {
    GfxRenderer r;
    r.setOrientation(static_cast<GfxRenderer::Orientation>(held));
    r.setDrawOrientation(static_cast<GfxRenderer::Orientation>(turnedframe::contentOf(held)));
    drawTextVertical(r, kFontId, 100, 50, "日", EpdFontFamily::REGULAR, TextScale(), ColumnMarks::Standard);
    ASSERT_EQ(1u, r.drawCalls.size());
    const int width = held == turnedframe::Portrait || held == turnedframe::PortraitInverted ? 480 : 800;
    expectCall(r.drawCalls[0], "日", static_cast<GfxRenderer::Orientation>(held), width - 1 - 62 - 5, 93);
    EXPECT_EQ(turnedframe::contentOf(held), static_cast<int>(r.getOrientation()));
  }
}

TEST(VerticalDraw, DrawingAllocatesNothing) {
  GfxRenderer r;
  r.setOrientation(GfxRenderer::Portrait);
  r.setDrawOrientation(GfxRenderer::LandscapeCounterClockwise);
  r.drawCalls.reserve(16);
  const long live = liveAllocations();
  const long all = allocations();
  drawTextVertical(r, kFontId, 100, 50, "日。っLatin語", EpdFontFamily::REGULAR, TextScale(), ColumnMarks::Standard);
  EXPECT_EQ(all, allocations());
  EXPECT_EQ(live, liveAllocations());
}

// A sideways run past std::string's small-string buffer: the recorder's copy of the 64 B piece allocates (the 6 B
// rest fits the buffer). That cost is measured with the same string in a direct drawText; the draw path adds nothing
// to it, where a std::string built per piece would.
TEST(VerticalDraw, ALongSidewaysRunAllocatesOnlyWhatTheRecorderDoes) {
  const std::string run(70, 'a');
  const std::string piece(64, 'a');

  GfxRenderer baseline;
  baseline.drawCalls.reserve(16);
  const long baseLive = liveAllocations();
  const long baseAll = allocations();
  baseline.drawText(kFontId, 100, 50, piece.c_str());
  const long recorderAll = allocations() - baseAll;
  const long recorderLive = liveAllocations() - baseLive;
  ASSERT_GT(recorderAll, 0) << "the recorder's copy of a 64 B string must allocate, or this measures nothing";

  GfxRenderer r;
  r.setOrientation(GfxRenderer::Portrait);
  r.setDrawOrientation(GfxRenderer::LandscapeCounterClockwise);
  r.drawCalls.reserve(16);
  const long live = liveAllocations();
  const long all = allocations();
  drawTextVertical(r, kFontId, 100, 50, run.c_str(), EpdFontFamily::REGULAR, TextScale(), ColumnMarks::Standard);
  ASSERT_EQ(2u, r.drawCalls.size());
  EXPECT_EQ(64u, r.drawCalls[0].text.size());
  EXPECT_EQ(6u, r.drawCalls[1].text.size());
  EXPECT_EQ(all + recorderAll, allocations());
  EXPECT_EQ(live + recorderLive, liveAllocations());
}

namespace {
constexpr int kLatinFont = 9;  // the shim's font without CJK glyphs

GfxRenderer turned() {
  GfxRenderer r;
  r.setOrientation(GfxRenderer::Portrait);
  r.setDrawOrientation(GfxRenderer::LandscapeCounterClockwise);
  return r;
}
}  // namespace

// 。 in the shim: ink left 0, width 5, top 3, height 3. b = 9. dx = 2 * (10 / 2) - 2 * 0 - 5 = 5,
// dy = 10 - 2 * 9 + 2 * 3 - 3 = -5. Unplaced it is at (412, 93).
TEST(VerticalDraw, AFullStopIsReflectedIntoTheTopRightCorner) {
  GfxRenderer r = turned();
  drawTextVertical(r, kFontId, 100, 50, "。", EpdFontFamily::REGULAR, TextScale(), ColumnMarks::Standard);
  ASSERT_EQ(1u, r.drawCalls.size());
  expectCall(r.drawCalls[0], "。", GfxRenderer::Portrait, 417, 88);
}

// A small kana moves by (10 * 10 + 50) / 100 = 1 up and right.
TEST(VerticalDraw, ASmallKanaMovesUpAndRight) {
  GfxRenderer r = turned();
  drawTextVertical(r, kFontId, 100, 50, "っ", EpdFontFamily::REGULAR, TextScale(), ColumnMarks::Standard);
  ASSERT_EQ(1u, r.drawCalls.size());
  expectCall(r.drawCalls[0], "っ", GfxRenderer::Portrait, 413, 92);
}

// Centred marks use the reflection's halves: (5 / 2, -5 / 2) = (2, -2).
TEST(VerticalDraw, ACentredMarkIsCentred) {
  GfxRenderer r = turned();
  drawTextVertical(r, kFontId, 100, 50, "。", EpdFontFamily::REGULAR, TextScale(), ColumnMarks::Centred);
  ASSERT_EQ(1u, r.drawCalls.size());
  expectCall(r.drawCalls[0], "。", GfxRenderer::Portrait, 414, 91);
}

// A Simplified Chinese face draws ！？ in the left of their advance (SC_FONT: ink 2 to 4 of 10, from the baseline to 8
// above it). A Mainland column reflects them into the right half, where the face's vertical forms sit: dx = 2 x 5 -
// 2 x 2 - 2 = 4, dy = 10 - 2 x 9 + 2 x 8 - 8 = 0, so x = 412 + 4. A Traditional Chinese column centres them (half of
// that, 414); a Japanese one leaves them where the face draws them.
TEST(VerticalDraw, AChineseColumnPlacesExclamationAndQuestionMarks) {
  struct Case {
    ColumnMarks marks;
    int x;
  };
  for (const char* mark : {"\xEF\xBC\x81", "\xEF\xBC\x9F"}) {  // ！ ？
    for (const Case& c :
         {Case{ColumnMarks::Mainland, 416}, Case{ColumnMarks::Centred, 414}, Case{ColumnMarks::Standard, 412}}) {
      GfxRenderer r = turned();
      drawTextVertical(r, GfxRenderer::SC_FONT, 100, 50, mark, EpdFontFamily::REGULAR, TextScale(), c.marks);
      ASSERT_EQ(1u, r.drawCalls.size());
      expectCall(r.drawCalls[0], mark, GfxRenderer::Portrait, c.x, 93);
    }
  }
}

TEST(VerticalDraw, AnUnplacedCharacterDoesNotMove) {
  GfxRenderer r = turned();
  drawTextVertical(r, kFontId, 100, 50, "日！", EpdFontFamily::REGULAR, TextScale(), ColumnMarks::Standard);
  ASSERT_EQ(2u, r.drawCalls.size());
  expectCall(r.drawCalls[0], "日", GfxRenderer::Portrait, 412, 93);
  expectCall(r.drawCalls[1], "！", GfxRenderer::Portrait, 412, 103);
}

// The Latin font has no glyph for 。: em is the ascender 16, axis 66 - (16 * 38 + 50) / 100 = 60, x = 479 - 60 - 5 =
// 414, y = 100 + (16 * 88 + 50) / 100 - 16 = 98, and the draw does not move it.
TEST(VerticalDraw, AMarkTheFontLacksIsNotMoved) {
  GfxRenderer r = turned();
  drawTextVertical(r, kLatinFont, 100, 50, "。", EpdFontFamily::REGULAR, TextScale(), ColumnMarks::Standard);
  ASSERT_EQ(1u, r.drawCalls.size());
  expectCall(r.drawCalls[0], "。", GfxRenderer::Portrait, 414, 98);
}

// Scale 2: em 20, ascender 32, b = (20 * 88 + 50) / 100 = 18, adv 20; the ink scales to left 0, width 10, top 6,
// height 6. dx = 2 * 10 - 0 - 10 = 10, dy = 20 - 36 + 12 - 6 = -10. Axis (50 + 32) - (20 * 38 + 50) / 100 = 74,
// unplaced x = 479 - 74 - 10 = 395, y = 100 + 18 - 32 = 86.
TEST(VerticalDraw, PlacementScalesWithTheEm) {
  GfxRenderer r = turned();
  drawTextVertical(r, kFontId, 100, 50, "。", EpdFontFamily::REGULAR, TextScale::ratio(2, 1), ColumnMarks::Standard);
  ASSERT_EQ(1u, r.drawCalls.size());
  expectCall(r.drawCalls[0], "。", GfxRenderer::Portrait, 405, 76);
}

TEST(VerticalDraw, ColumnInkIsWhereTheDrawPutsIt) {
  GfxRenderer r = turned();
  int start = -1, size = -1, cell = -1;
  ASSERT_TRUE(columnInk(r, kFontId, 0x3002, EpdFontFamily::REGULAR, ColumnMarks::Standard, start, size, cell));
  EXPECT_EQ(1, start);  // (b - top) + dy = 9 - 3 - 5
  EXPECT_EQ(3, size);
  EXPECT_EQ(10, cell);
  ASSERT_TRUE(columnInk(r, kFontId, 0x3002, EpdFontFamily::REGULAR, ColumnMarks::Centred, start, size, cell));
  EXPECT_EQ(4, start);  // 9 - 3 - 2
  ASSERT_TRUE(columnInk(r, kFontId, 0x65E5, EpdFontFamily::REGULAR, ColumnMarks::Standard, start, size, cell));
  EXPECT_EQ(0, start);
  EXPECT_EQ(10, size);
  EXPECT_FALSE(columnInk(r, kFontId, 'a', EpdFontFamily::REGULAR, ColumnMarks::Standard, start, size, cell));
}

// The shim's ： is drawn as Noto Sans CJK SC draws it: ink left 2, width 2, top 6, height 6. In a Mainland column it is
// reflected into the right half of its cell: dx = 2 * (10 / 2) - 2 * 2 - 2 = 4, dy = 10 - 2 * 9 + 2 * 6 - 6 = -2.
// Unplaced it would be at (412, 93).
TEST(VerticalDraw, AMainlandColonGoesToTheRightHalfOfItsCell) {
  GfxRenderer r = turned();
  drawTextVertical(r, kFontId, 100, 50, "：", EpdFontFamily::REGULAR, TextScale(), ColumnMarks::Mainland);
  ASSERT_EQ(1u, r.drawCalls.size());
  expectCall(r.drawCalls[0], "：", GfxRenderer::Portrait, 416, 91);
}

// ； (left 1, width 2, top 6, height 8: the tail below its baseline) moves across by its own ink, 10 - 2 - 2 = 6, and
// along the column by ：'s -2, as a Simplified Chinese font's vertical forms move both: by its own ink it would move
// 10 - 18 + 12 - 8 = -4, and its top would leave the cell.
TEST(VerticalDraw, AMainlandSemicolonMovesAlongTheColumnAsTheColonDoes) {
  GfxRenderer r = turned();
  drawTextVertical(r, kFontId, 100, 50, "；", EpdFontFamily::REGULAR, TextScale(), ColumnMarks::Mainland);
  ASSERT_EQ(1u, r.drawCalls.size());
  expectCall(r.drawCalls[0], "；", GfxRenderer::Portrait, 418, 91);
}

// Centred marks move halfway: ： by (4 / 2, -2 / 2), ； at the next pen by (6 / 2, -2 / 2).
TEST(VerticalDraw, ACentredColonAndSemicolonAreCentred) {
  GfxRenderer r = turned();
  drawTextVertical(r, kFontId, 100, 50, "：；", EpdFontFamily::REGULAR, TextScale(), ColumnMarks::Centred);
  ASSERT_EQ(2u, r.drawCalls.size());
  expectCall(r.drawCalls[0], "：", GfxRenderer::Portrait, 414, 92);
  expectCall(r.drawCalls[1], "；", GfxRenderer::Portrait, 415, 102);
}

// In a Japanese column ：； lie sideways: one run through the turned frame at the pen.
TEST(VerticalDraw, AStandardColonAndSemicolonLieSideways) {
  GfxRenderer r = turned();
  drawTextVertical(r, kFontId, 100, 50, "：；", EpdFontFamily::REGULAR, TextScale(), ColumnMarks::Standard);
  ASSERT_EQ(1u, r.drawCalls.size());
  expectCall(r.drawCalls[0], "：；", GfxRenderer::LandscapeCounterClockwise, 100, 50);
}

TEST(VerticalDraw, ColumnInkPlacesColonsAsTheDrawDoes) {
  GfxRenderer r = turned();
  int start = -1, size = -1, cell = -1;
  ASSERT_TRUE(columnInk(r, kFontId, 0xFF1A, EpdFontFamily::REGULAR, ColumnMarks::Mainland, start, size, cell));
  EXPECT_EQ(1, start);  // (b - top) + dy = 9 - 6 - 2
  EXPECT_EQ(6, size);
  ASSERT_TRUE(columnInk(r, kFontId, 0xFF1B, EpdFontFamily::REGULAR, ColumnMarks::Mainland, start, size, cell));
  EXPECT_EQ(1, start);  // 9 - 6 - 2: inside the 10 px cell, to 9
  EXPECT_EQ(8, size);
  ASSERT_TRUE(columnInk(r, kFontId, 0xFF1B, EpdFontFamily::REGULAR, ColumnMarks::Centred, start, size, cell));
  EXPECT_EQ(2, start);  // 9 - 6 - 1
  EXPECT_FALSE(columnInk(r, kFontId, 0xFF1A, EpdFontFamily::REGULAR, ColumnMarks::Standard, start, size, cell));
}

// A ； placed by ：'s ink needs ： on an SD or TTF font: the scan pass asks for it in the word's style, and only then.
TEST(VerticalDraw, AScanPassRecordsTheColonThatPlacesASemicolon) {
  const auto askedForColonInBold = [](const char* text, const ColumnMarks marks) {
    GfxRenderer r;
    r.scanning = true;
    drawTextVertical(r, kFontId, 100, 50, text, EpdFontFamily::BOLD, TextScale(), marks);
    bool asked = false;
    for (const auto& q : r.hasGlyphQueries) asked |= q.first == 0xFF1A && q.second == EpdFontFamily::BOLD;
    return asked;
  };
  EXPECT_TRUE(askedForColonInBold("說；", ColumnMarks::Mainland));
  EXPECT_TRUE(askedForColonInBold("說；", ColumnMarks::Centred));
  EXPECT_FALSE(askedForColonInBold("說；", ColumnMarks::Standard));
  EXPECT_FALSE(askedForColonInBold("說。", ColumnMarks::Mainland));
}

// A combined run (tate-chu-yoko): upright in the reader's frame, shrunk to the em when wider, centred on the axis.
// Line top 50, ascender 16: baseline 66, axis 66 - 4 = 62, em 10. "13" is 20 wide, so the scale is 10 / 20 = 0.5; the
// scaled width is 10 and the scaled em 5, the ascender at 0.5 is 8. Across: 479 - 62 - 10 / 2 = 412. Along: baseline
// = 100 + (10 - 5) / 2 + (5 * 88 + 50) / 100 = 100 + 2 + 4 = 106, top = 106 - 8 = 98.
TEST(VerticalDraw, ACombinedPairIsCentredUpright) {
  GfxRenderer r;
  r.setOrientation(GfxRenderer::Portrait);
  r.setDrawOrientation(GfxRenderer::LandscapeCounterClockwise);
  drawCombinedVertical(r, kFontId, 100, 50, "13", EpdFontFamily::REGULAR, TextScale());
  ASSERT_EQ(1u, r.drawCalls.size());
  expectCall(r.drawCalls[0], "13", GfxRenderer::Portrait, 412, 98);
  EXPECT_EQ(TextScale::ratio(1, 2), r.drawCalls[0].scale);
  EXPECT_EQ(GfxRenderer::LandscapeCounterClockwise, r.getOrientation());
}

// "7" is 10 wide, the em: no scaling, centred at 479 - 62 - 5 = 412, top = 100 + 9 - 16 = 93.
TEST(VerticalDraw, ANarrowRunIsNotScaled) {
  GfxRenderer r;
  r.setOrientation(GfxRenderer::Portrait);
  r.setDrawOrientation(GfxRenderer::LandscapeCounterClockwise);
  drawCombinedVertical(r, kFontId, 100, 50, "7", EpdFontFamily::REGULAR, TextScale());
  ASSERT_EQ(1u, r.drawCalls.size());
  expectCall(r.drawCalls[0], "7", GfxRenderer::Portrait, 412, 93);
  EXPECT_TRUE(r.drawCalls[0].scale.isOne());
}

TEST(VerticalDraw, AWhiteColumnDrawsWhite) {
  GfxRenderer black;
  black.setOrientation(GfxRenderer::Portrait);
  black.setDrawOrientation(GfxRenderer::LandscapeCounterClockwise);
  drawTextVertical(black, kFontId, 100, 50, "日a", EpdFontFamily::REGULAR, TextScale(), ColumnMarks::Standard);
  GfxRenderer white;
  white.setOrientation(GfxRenderer::Portrait);
  white.setDrawOrientation(GfxRenderer::LandscapeCounterClockwise);
  drawTextVertical(white, kFontId, 100, 50, "日a", EpdFontFamily::REGULAR, TextScale(), ColumnMarks::Standard, false);
  ASSERT_EQ(black.drawCalls.size(), white.drawCalls.size());
  ASSERT_FALSE(white.drawCalls.empty());
  for (size_t i = 0; i < white.drawCalls.size(); ++i) {
    EXPECT_TRUE(black.drawCalls[i].black);
    EXPECT_FALSE(white.drawCalls[i].black);
    EXPECT_EQ(black.drawCalls[i].x, white.drawCalls[i].x);
    EXPECT_EQ(black.drawCalls[i].y, white.drawCalls[i].y);
  }
}

TEST(VerticalDraw, AWhiteCombinedRunDrawsWhite) {
  GfxRenderer black;
  black.setOrientation(GfxRenderer::Portrait);
  black.setDrawOrientation(GfxRenderer::LandscapeCounterClockwise);
  drawCombinedVertical(black, kFontId, 100, 50, "13", EpdFontFamily::REGULAR, TextScale());
  GfxRenderer white;
  white.setOrientation(GfxRenderer::Portrait);
  white.setDrawOrientation(GfxRenderer::LandscapeCounterClockwise);
  drawCombinedVertical(white, kFontId, 100, 50, "13", EpdFontFamily::REGULAR, TextScale(), false);
  ASSERT_EQ(1u, black.drawCalls.size());
  ASSERT_EQ(1u, white.drawCalls.size());
  EXPECT_TRUE(black.drawCalls[0].black);
  EXPECT_FALSE(white.drawCalls[0].black);
  EXPECT_EQ(black.drawCalls[0].x, white.drawCalls[0].x);
  EXPECT_EQ(black.drawCalls[0].y, white.drawCalls[0].y);
}

TEST(VerticalDraw, AScanPassDrawsACombinedRunPlainly) {
  GfxRenderer r;
  r.scanning = true;
  drawCombinedVertical(r, kFontId, 100, 50, "13", EpdFontFamily::REGULAR, TextScale());
  ASSERT_EQ(1u, r.drawCalls.size());
  EXPECT_EQ("13", r.drawCalls[0].text);
}

TEST(VerticalDraw, CombinedDrawingAllocatesNothing) {
  GfxRenderer r;
  r.setOrientation(GfxRenderer::Portrait);
  r.setDrawOrientation(GfxRenderer::LandscapeCounterClockwise);
  r.drawCalls.reserve(16);
  const long live = liveAllocations();
  const long all = allocations();
  drawCombinedVertical(r, kFontId, 100, 50, "13", EpdFontFamily::REGULAR, TextScale());
  EXPECT_EQ(all, allocations());
  EXPECT_EQ(live, liveAllocations());
}
