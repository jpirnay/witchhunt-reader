// CJK punctuation widths, line-edge widths, flush justification, push-in, the CJK-Latin gap and the whole-em grid
// (spec sections 5.1-5.5), through the real ParsedText and TextBlock against the fixed-width shim of
// test/word_size_layout: every codepoint 10 px (so 一 is a 10 px em and every CJK mark is full-width), a space 5 px.
// The shim draws a CJK opening bracket's ink on the right half of its advance, a closing bracket, 。 and 、 on the
// left half.
#include <gtest/gtest.h>

#include <cstdlib>
#include <memory>
#include <new>
#include <string>
#include <vector>

#include "Epub/ParsedText.h"
#include "Epub/TextEmphasis.h"
#include "Epub/TypographyProfile.h"
#include "Epub/blocks/TextBlock.h"
#include "Epub/hyphenation/Hyphenator.h"
#include "GfxRenderer.h"

namespace {

constexpr int kFontId = 1;

struct Line {
  std::vector<std::string> words;
  std::vector<int16_t> xpos;
  std::vector<bool> continues;
};

BlockStyle aligned(const CssTextAlign alignment, const int16_t indent = 0) {
  BlockStyle bs;
  bs.alignment = alignment;
  bs.textIndent = indent;
  bs.textIndentDefined = true;
  return bs;
}

std::vector<Line> layout(ParsedText& text, const uint16_t width, const int fontId = kFontId,
                         const int16_t blockStartY = 0, const int lineHeight = 0) {
  GfxRenderer renderer;
  std::vector<Line> lines;
  text.layoutAndExtractLines(
      renderer, fontId, width,
      [&](std::unique_ptr<TextBlock> block, bool, bool) {
        Line& line = lines.emplace_back();
        for (uint16_t i = 0; i < block->wordCount(); ++i) {
          line.words.emplace_back(block->wordText(i));
          line.xpos.push_back(block->wordXpos(i));
          line.continues.push_back(block->wordContinues(i));
        }
        return ParsedText::LineProcessResult::Accepted;
      },
      /*includeLastLine=*/true, blockStartY, lineHeight);
  return lines;
}

std::vector<std::vector<std::string>> wordsOf(const std::vector<Line>& lines) {
  std::vector<std::vector<std::string>> result;
  for (const auto& line : lines) result.push_back(line.words);
  return result;
}

using Words = std::vector<std::vector<std::string>>;
using X = std::vector<int16_t>;

// The language's profile with the whole-em grid off, so a test line is as wide as it asks.
TypographyProfile withoutGrid(const char* language) {
  TypographyProfile profile = TypographyProfile::forLanguage(language);
  profile.wholeEmGrid = false;
  return profile;
}

// One paragraph of `text`; `greedy` selects the greedy breaker (hyphenation on), else the optimal one.
std::vector<Line> layoutText(const char* text, const TypographyProfile& profile, const CssTextAlign alignment,
                             const uint16_t width, const bool greedy = false, const int fontId = kFontId) {
  ParsedText paragraph(false, greedy, aligned(alignment));
  paragraph.setTypography(profile);
  paragraph.addWord(text, EpdFontFamily::REGULAR);
  return layout(paragraph, width, fontId);
}

}  // namespace

TEST(CjkPunctuationWidths, EachMarkIsATokenGluedWhereKinsokuHoldsIt) {
  ParsedText text(false, false, aligned(CssTextAlign::Left));
  text.addWord("字」。次", EpdFontFamily::REGULAR);
  const auto lines = layout(text, 400);
  ASSERT_EQ(lines.size(), 1u);
  EXPECT_EQ(lines[0].words, (std::vector<std::string>{"字", "」", "。", "次"}));
  EXPECT_EQ(lines[0].continues, (std::vector<bool>{false, true, true, false}));
  // 」 before 。 is half-width (all but the last of a run), 。 before text keeps its width.
  EXPECT_EQ(lines[0].xpos, (X{0, 10, 15, 25}));
}
TEST(CjkPunctuationWidths, ALatinWordKeepsItsCurlyQuotes) {
  ParsedText text(false, false, aligned(CssTextAlign::Left));
  text.addWord("\xE2\x80\x9CHello\xE2\x80\x9D", EpdFontFamily::REGULAR);  // “Hello”
  const auto lines = layout(text, 400);
  ASSERT_EQ(lines.size(), 1u);
  EXPECT_EQ(lines[0].words.size(), 1u);
}
TEST(CjkPunctuationWidths, ACurlyQuotePairInCjkTextSetsAQuarterEmEachSide) {
  // ”“ in Chinese dialogue, at 160 % (16 px glyphs; the shim draws curly quotes full-width): ” before an opening
  // mark and “ after a closing one are 6/8 each, 12 px. The “ judges ” by its full width: narrowed to 12 px, ” is
  // below the 4/5 em a curly quote needs to count as CJK punctuation.
  ParsedText text(false, false, aligned(CssTextAlign::Left));
  text.addWord("\xE5\xA5\xBD\xE2\x80\x9D\xE2\x80\x9C\xE5\xAD\x97", EpdFontFamily::REGULAR, false, false,
               160);  // 好”“字
  const auto lines = layout(text, 400);
  ASSERT_EQ(lines.size(), 1u);
  // “ keeps its ink (the right half): drawn 4 px left of its 12 px box at 28.
  EXPECT_EQ(lines[0].xpos, (X{0, 16, 24, 40}));
}
TEST(CjkPunctuationWidths, AMarkEndingALineIsHalfWidthSoTheLineHoldsIt) {
  // 字字字字。 is 45 px with the line-end 。 at half width: it fits a 45 px line. Measured at full width the line
  // would end before 字。.
  for (const bool hyphenation : {false, true}) {
    ParsedText text(false, hyphenation, aligned(CssTextAlign::Left));
    text.addWord("字字字字。字字", EpdFontFamily::REGULAR);
    EXPECT_EQ(wordsOf(layout(text, 45)), (Words{{"字", "字", "字", "字", "。"}, {"字", "字"}}))
        << (hyphenation ? "greedy breaker" : "DP breaker");
  }
}
TEST(CjkPunctuationWidths, AnOpeningBracketStartingALineIsHalfWidthAndDrawnByItsInk) {
  ParsedText text(false, false, aligned(CssTextAlign::Left));
  text.addWord("字字字字「字」", EpdFontFamily::REGULAR);
  const auto lines = layout(text, 40);
  ASSERT_EQ(wordsOf(lines), (Words{{"字", "字", "字", "字"}, {"「", "字", "」"}}));
  // 「 keeps only its ink (the right half of its em): drawn 5 px left of the line start, so the ink starts there.
  EXPECT_EQ(lines[1].xpos, (X{-5, 5, 15}));
}
TEST(CjkPunctuationWidths, TraditionalChineseKeepsItsCentredMarksFullWidth) {
  ParsedText text(false, false, aligned(CssTextAlign::Left));
  text.setTypography(TypographyProfile::forLanguage("zh-TW"));
  text.addWord("字」。次", EpdFontFamily::REGULAR);
  EXPECT_EQ(layout(text, 400)[0].xpos, (X{0, 10, 20, 30}));
}
// Across a line the Simplified Chinese table ends a line with ： at half width, so 字字字字： fits 45 px. Down a
// Chinese column ： stands upright, most of an em tall, and keeps its em (CLREQ's fixed punctuation), so 字： goes to
// the next column, kinsoku keeping ： off a column's head.
TEST(CjkPunctuationWidths, AnUprightColonKeepsItsEmAtTheEndOfAChineseColumn) {
  for (const bool hyphenation : {false, true}) {
    for (const bool vertical : {false, true}) {
      ParsedText text(false, hyphenation, aligned(CssTextAlign::Left));
      text.setTypography(withoutGrid("zh-CN"));
      text.setVertical(vertical);
      text.addWord("字字字字：字字", EpdFontFamily::REGULAR);
      EXPECT_EQ(wordsOf(layout(text, 45)), vertical ? (Words{{"字", "字", "字"}, {"字", "：", "字", "字"}})
                                                    : (Words{{"字", "字", "字", "字", "："}, {"字", "字"}}))
          << (vertical ? "vertical, " : "horizontal, ") << (hyphenation ? "greedy breaker" : "DP breaker");
    }
  }
}
// Mid-line push-in may take a quarter of a Traditional Chinese ： across a line (字字：字字, 50 px, in 48 px); down a
// column it takes none.
TEST(CjkPunctuationWidths, PushInLeavesAnUprightColonWhole) {
  for (const bool vertical : {false, true}) {
    ParsedText text(false, /*hyphenationEnabled=*/true, aligned(CssTextAlign::Left));
    text.setTypography(withoutGrid("zh-TW"));
    text.setVertical(vertical);
    text.addWord("字字：字字", EpdFontFamily::REGULAR);
    EXPECT_EQ(wordsOf(layout(text, 48)).size(), vertical ? 2u : 1u) << (vertical ? "vertical" : "horizontal");
  }
}
// A Japanese column turns ：, and its widths are the horizontal line's.
TEST(CjkPunctuationWidths, AJapaneseColumnSetsItsColonsAsALineDoes) {
  for (const bool hyphenation : {false, true}) {
    std::vector<Words> laidOut;
    for (const bool vertical : {false, true}) {
      ParsedText text(false, hyphenation, aligned(CssTextAlign::Left));
      text.setTypography(withoutGrid("ja"));
      text.setVertical(vertical);
      text.addWord("字字字字：字字", EpdFontFamily::REGULAR);
      laidOut.push_back(wordsOf(layout(text, 45)));
    }
    EXPECT_EQ(laidOut[0], laidOut[1]) << (hyphenation ? "greedy breaker" : "DP breaker");
  }
}
// ！？ are CLREQ's fixed punctuation down a Chinese column too. Across a line the Simplified Chinese table halves them
// at its end (字字字字！ fits 45 px) and before 」 (字字？」字: 」 at 25, and ？, whose ink the shim centres, drawn
// from 18 to centre it in its 5 px box); down a column they keep their em.
TEST(CjkPunctuationWidths, AnExclamationOrQuestionMarkKeepsItsEmDownAChineseColumn) {
  for (const char* mark : {"\xEF\xBC\x81", "\xEF\xBC\x9F"}) {  // ！ ？
    for (const bool hyphenation : {false, true}) {
      for (const bool vertical : {false, true}) {
        const std::string where = std::string(vertical ? "vertical, " : "horizontal, ") +
                                  (hyphenation ? "greedy breaker, " : "DP breaker, ") + mark;
        ParsedText atEnd(false, hyphenation, aligned(CssTextAlign::Left));
        atEnd.setTypography(withoutGrid("zh-CN"));
        atEnd.setVertical(vertical);
        atEnd.addWord((std::string("字字字字") + mark + "字字").c_str(), EpdFontFamily::REGULAR);
        EXPECT_EQ(wordsOf(layout(atEnd, 45)), vertical ? (Words{{"字", "字", "字"}, {"字", mark, "字", "字"}})
                                                       : (Words{{"字", "字", "字", "字", mark}, {"字", "字"}}))
            << where;

        ParsedText beforeBracket(false, hyphenation, aligned(CssTextAlign::Left));
        beforeBracket.setTypography(withoutGrid("zh-CN"));
        beforeBracket.setVertical(vertical);
        beforeBracket.addWord((std::string("字字") + mark + "」字").c_str(), EpdFontFamily::REGULAR);
        const auto lines = layout(beforeBracket, 400);
        ASSERT_EQ(lines.size(), 1u) << where;
        EXPECT_EQ(lines[0].xpos, vertical ? (X{0, 10, 20, 30, 40}) : (X{0, 10, 18, 25, 35})) << where;
      }
    }
  }
}
// Mid-line push-in may take a quarter of a Traditional Chinese ？ across a line (字字？字字, 50 px, in 48 px); down a
// column it takes none.
TEST(CjkPunctuationWidths, PushInLeavesAColumnsQuestionMarkWhole) {
  for (const bool vertical : {false, true}) {
    ParsedText text(false, /*hyphenationEnabled=*/true, aligned(CssTextAlign::Left));
    text.setTypography(withoutGrid("zh-TW"));
    text.setVertical(vertical);
    text.addWord("字字？字字", EpdFontFamily::REGULAR);
    EXPECT_EQ(wordsOf(layout(text, 48)).size(), vertical ? 2u : 1u) << (vertical ? "vertical" : "horizontal");
  }
}
// A Japanese column sets ！？ as a line does.
TEST(CjkPunctuationWidths, AJapaneseColumnSetsItsQuestionMarksAsALineDoes) {
  for (const char* text : {"字字字字？字字", "字字？」字"}) {
    for (const bool hyphenation : {false, true}) {
      std::vector<std::vector<Line>> laidOut;
      for (const bool vertical : {false, true}) {
        ParsedText paragraph(false, hyphenation, aligned(CssTextAlign::Left));
        paragraph.setTypography(withoutGrid("ja"));
        paragraph.setVertical(vertical);
        paragraph.addWord(text, EpdFontFamily::REGULAR);
        laidOut.push_back(layout(paragraph, 45));
      }
      ASSERT_EQ(wordsOf(laidOut[0]), wordsOf(laidOut[1])) << text << (hyphenation ? ", greedy" : ", DP");
      for (size_t i = 0; i < laidOut[0].size(); ++i) EXPECT_EQ(laidOut[0][i].xpos, laidOut[1][i].xpos) << text;
    }
  }
}
TEST(CjkPunctuationWidths, JapaneseLetsAFullStopEndingALineStayFull) {
  // JLREQ: 。 at a line end is half or full, and full unless push-in needs it. The grid makes the line 40 px, and
  // 字字字字。 is 45 px even with 。 at half, so 字。 does not fit after 字字字.
  ParsedText text(false, false, aligned(CssTextAlign::Left));
  text.setTypography(TypographyProfile::forLanguage("ja"));
  text.addWord("字字字字。字字", EpdFontFamily::REGULAR);
  EXPECT_EQ(wordsOf(layout(text, 45)), (Words{{"字", "字", "字"}, {"字", "。", "字", "字"}}));
}
TEST(CjkPunctuationWidths, APageBottomRetryKeepsTheMarksWidths) {
  // The retry re-lays a hyphenated line with its words whole: it merges tokens back and measures again, so the
  // line-edge widths must stay in step with the tokens. The last line's 」 is half-width before 。 as without a retry.
  Hyphenator::setPreferredLanguage("ko");
  ParsedText text(false, /*hyphenationEnabled=*/true, aligned(CssTextAlign::Justify));
  for (const char* word : {"가나", "다라마바사아", "자」。차"}) text.addWord(word, EpdFontFamily::REGULAR);
  GfxRenderer renderer;
  std::vector<Line> lines;
  bool retried = false;
  text.layoutAndExtractLines(
      renderer, kFontId, 62,
      [&](std::unique_ptr<TextBlock> block, const bool endsHyphenated, const bool suppressRetry) {
        if (endsHyphenated && !suppressRetry && !retried) {  // what the parser does at a page bottom
          retried = true;
          return ParsedText::LineProcessResult::RetryWithoutHyphenation;
        }
        Line& line = lines.emplace_back();
        for (uint16_t i = 0; i < block->wordCount(); ++i) {
          line.words.emplace_back(block->wordText(i));
          line.xpos.push_back(block->wordXpos(i));
        }
        return ParsedText::LineProcessResult::Accepted;
      },
      /*includeLastLine=*/true);
  ASSERT_TRUE(retried);
  ASSERT_EQ(wordsOf(lines), (Words{{"가나"}, {"다라마바사아"}, {"자", "」", "。", "차"}}));
  EXPECT_EQ(lines[2].xpos, (X{0, 10, 15, 25}));
}

// Live allocations of this test binary, and every allocation it made, counted by the replacements of the global
// operator new and delete below.
namespace {
long gLiveAllocations = 0;
long gAllocations = 0;
}  // namespace
void* operator new(const std::size_t size) {
  if (void* p = std::malloc(size ? size : 1)) {
    ++gLiveAllocations;
    ++gAllocations;
    return p;
  }
  throw std::bad_alloc();
}
void operator delete(void* p) noexcept {
  if (p != nullptr) --gLiveAllocations;
  std::free(p);
}
void operator delete(void* p, std::size_t) noexcept { ::operator delete(p); }

TEST(CjkPunctuationWidths, ReleasingTheLayoutScratchGivesBackTheMarksScratchToo) {
  // An incremental build gives the layout scratch back when it yields a slice: a laid-out block of text with marks
  // then holds nothing more than before its first word.
  ParsedText text(false, false, aligned(CssTextAlign::Left));
  text.setTypography(TypographyProfile::forLanguage("zh"));
  const long before = gLiveAllocations;
  text.addWord("字」。次", EpdFontFamily::REGULAR);
  layout(text, 400);
  text.releaseLayoutScratch();
  EXPECT_EQ(gLiveAllocations, before);
}
TEST(RubyGroups, ReleasingAnEmptyBlocksScratchGivesBackItsRuby) {
  ParsedText text(false, false, aligned(CssTextAlign::Left));
  const long before = gLiveAllocations;
  text.addWord("漢字", EpdFontFamily::REGULAR);
  ASSERT_TRUE(text.addRubyGroup(0, 2, "かんじ"));
  layout(text, 400);
  text.releaseLayoutScratch();
  EXPECT_EQ(gLiveAllocations, before);
}
// CjkRubyTest.cpp: the same hand-built line.
std::unique_ptr<TextBlock> rubyLine(std::vector<TextBlock::Annotation> annotations,
                                    std::vector<std::string> words = {"漢", "字"}, TextScale multiplier = TextScale(),
                                    std::vector<uint8_t> sizePct = {});
TEST(RubyTextBlock, DrawingRubyAllocatesNothing) {
  const auto line = rubyLine({{0, 2, 0, 20, TextBlock::AnnotationKind::Ruby, 0, "かんじ"}});
  GfxRenderer renderer;
  renderer.drawCalls.reserve(16);
  const long before = gLiveAllocations;
  line->render(renderer, kFontId, 0, 100);
  EXPECT_EQ(gLiveAllocations, before);
  EXPECT_EQ(renderer.drawCalls.size(), 5u);
}
TEST(RubyTextBlock, DrawingMarksAllocatesNothing) {
  for (const int font : {kFontId, GfxRenderer::LATIN_FONT}) {  // glyph path, square path
    const auto line = rubyLine({{0, 2, 0, 0, TextBlock::AnnotationKind::Emphasis, TextEmphasis::Sesame, ""}});
    GfxRenderer renderer;
    renderer.drawCalls.reserve(16);
    renderer.fillRectCalls.reserve(16);
    const long before = gLiveAllocations;
    const long made = gAllocations;
    line->render(renderer, font, 0, 100);
    EXPECT_EQ(gLiveAllocations, before);
    EXPECT_EQ(gAllocations, made) << "an allocation freed before render() returns is still one per render";
    EXPECT_EQ(renderer.drawCalls.size() + renderer.fillRectCalls.size(), 4u);
  }
}
TEST(CjkJustification, AJustifiedCjkLineEndsFlush) {
  // 4 characters on a 47 px line: 7 px over 3 gaps, 2 px each and the last pixel to one of them.
  ParsedText text(false, false, aligned(CssTextAlign::Justify));
  text.addWord("一二三四五六七八", EpdFontFamily::REGULAR);
  const auto lines = layout(text, 47);
  ASSERT_EQ(lines.size(), 2u);
  EXPECT_EQ(lines[0].xpos.back() + 10, 47);
  EXPECT_EQ(lines[0].xpos, (X{0, 12, 24, 37}));
}
TEST(CjkJustification, LatinLinesKeepTheirRounding) {
  // aa bb cc on 81 px: 11 px over 2 word gaps, 5 each; the last pixel stays at the end as before.
  ParsedText text(false, false, aligned(CssTextAlign::Justify));
  for (const char* word : {"aa", "bb", "cc", "dd"}) text.addWord(word, EpdFontFamily::REGULAR);
  const auto lines = layout(text, 81);
  ASSERT_EQ(lines.size(), 2u);
  EXPECT_EQ(lines[0].xpos, (X{0, 30, 60}));
}
TEST(CjkGrid, AJapaneseBookRoundsTheWidthDownToWholeEmsAndCentresIt) {
  // 47 px holds 4 ems of 10 px: the lines are 40 px wide, 3 px in from the left.
  ParsedText text(false, false, aligned(CssTextAlign::Left));
  text.setTypography(TypographyProfile::forLanguage("ja"));
  text.addWord("一二三四五", EpdFontFamily::REGULAR);
  const auto lines = layout(text, 47);
  EXPECT_EQ(wordsOf(lines), (Words{{"一", "二", "三", "四"}, {"五"}}));
  EXPECT_EQ(lines[0].xpos, (X{3, 13, 23, 33}));
  EXPECT_EQ(lines[1].xpos, (X{3}));
}
TEST(CjkGrid, AnIndentRoundsDownToWholeEmsAndNoIndentStaysNone) {
  for (const auto& [indent, firstX] : std::vector<std::pair<int16_t, int16_t>>{{15, 13}, {5, 13}, {0, 3}}) {
    ParsedText text(false, false, aligned(CssTextAlign::Left, indent));
    text.setTypography(TypographyProfile::forLanguage("zh"));
    text.addWord("一二三", EpdFontFamily::REGULAR);
    EXPECT_EQ(layout(text, 47)[0].xpos.front(), firstX) << "indent " << indent;
  }
}
TEST(CjkGrid, AFontWithoutCjkGlyphsGetsNoGridAndNoNarrowedMarks) {
  // A Latin reader font draws every CJK character as its replacement glyph, all at one advance. Measured by that
  // glyph, 一 would make a grid and the marks would pass as full-width; the font has no 一, so neither applies.
  ParsedText text(false, false, aligned(CssTextAlign::Left, 15));
  text.setTypography(TypographyProfile::forLanguage("ja"));
  text.addWord("字」。次", EpdFontFamily::REGULAR);
  const auto lines = layout(text, 47, GfxRenderer::LATIN_FONT);
  ASSERT_EQ(lines.size(), 2u);
  EXPECT_EQ(lines[0].xpos, (X{15, 25, 35}));
  EXPECT_EQ(lines[1].xpos, (X{0}));
}
TEST(CjkGrid, OtherBooksHaveNoGrid) {
  ParsedText text(false, false, aligned(CssTextAlign::Left));
  text.addWord("一二三四五", EpdFontFamily::REGULAR);
  EXPECT_EQ(layout(text, 47)[0].xpos, (X{0, 10, 20, 30}));
}
TEST(CjkGrid, AHeadingsGridIsInItsOwnEms) {
  // A block at 1.2 times the body size has 12 px ems: 47 px holds 3 of them, 5 px in from the left.
  BlockStyle heading = aligned(CssTextAlign::Left);
  heading.fontSizeMultiplier = TextScale::percent(120);
  ParsedText text(false, false, heading);
  text.setTypography(TypographyProfile::forLanguage("ja"));
  text.addWord("一二三四", EpdFontFamily::REGULAR);
  const auto lines = layout(text, 47);
  EXPECT_EQ(wordsOf(lines), (Words{{"一", "二", "三"}, {"四"}}));
  EXPECT_EQ(lines[0].xpos, (X{5, 17, 29}));
}
TEST(CjkGrid, ABlockBesideAFloatKeepsItsOwnWidth) {
  BlockStyle beside = aligned(CssTextAlign::Left);
  beside.floatZoneCount = 1;
  beside.floatZones[0] = {0, 0, 0, false};  // a zone no line meets: the block is beside a float all the same
  ParsedText text(false, false, beside);
  text.setTypography(TypographyProfile::forLanguage("ja"));
  text.addWord("一二三四五", EpdFontFamily::REGULAR);
  EXPECT_EQ(layout(text, 47)[0].xpos, (X{0, 10, 20, 30}));
}

// The optimal line breaker narrows only the paragraph's first line by its indent; every later line plans at the full
// width (the extraction indents the first line alone). Tokens of 20 px with 5 px gaps: 4 fit 100 px, 3 fit 80.
namespace {
size_t lineSize(const std::vector<Line>& lines, const size_t i) { return lines.at(i).words.size(); }
}  // namespace

TEST(OptimalBreakerIndent, OnlyTheFirstLineGivesUpTheIndent) {
  ParsedText text(false, false, aligned(CssTextAlign::Left, 20));
  for (int i = 0; i < 12; ++i) text.addWord("aa", EpdFontFamily::REGULAR);
  const auto lines = layout(text, 100);
  ASSERT_GE(lines.size(), 3u);
  EXPECT_EQ(lineSize(lines, 0), 3u);  // 100 - 20 = 80 px
  EXPECT_EQ(lineSize(lines, 1), 4u);  // the full 100 px
  EXPECT_EQ(lineSize(lines, 2), 4u);
}
TEST(OptimalBreakerIndent, ACjkParagraphKeepsTheWholeEmGridAfterTheFirstLine) {
  // 47 px holds 4 ems; the 10 px indent is one em, so the first line takes 3 characters and the rest 4.
  ParsedText text(false, false, aligned(CssTextAlign::Left, 10));
  text.setTypography(TypographyProfile::forLanguage("ja"));
  text.addWord("一二三四五六七八九十一二", EpdFontFamily::REGULAR);
  const auto lines = layout(text, 47);
  ASSERT_GE(lines.size(), 3u);
  EXPECT_EQ(lineSize(lines, 0), 3u);
  EXPECT_EQ(lineSize(lines, 1), 4u);
  EXPECT_EQ(lineSize(lines, 2), 4u);
}
TEST(OptimalBreakerIndent, BesideAFloatTheFirstLineTakesBothAndLaterLinesOnlyTheFloat) {
  // A 20 px float over the first two 10 px lines. Line 0: 100 - 20 (float) - 20 (indent) = 60 px, 2 tokens.
  // Line 1: 80 px, 3 tokens. Line 2 on: 100 px, 4 tokens.
  BlockStyle beside = aligned(CssTextAlign::Left, 20);
  beside.floatZoneCount = 1;
  beside.floatZones[0] = {0, 15, 20, false};
  ParsedText text(false, false, beside);
  for (int i = 0; i < 12; ++i) text.addWord("aa", EpdFontFamily::REGULAR);
  const auto lines = layout(text, 100, kFontId, /*blockStartY=*/0, /*lineHeight=*/10);
  ASSERT_GE(lines.size(), 4u);
  EXPECT_EQ(lineSize(lines, 0), 2u);
  EXPECT_EQ(lineSize(lines, 1), 3u);
  EXPECT_EQ(lineSize(lines, 2), 4u);
}

TEST(CjkLatinGap, AQuarterEmBetweenHanOrKanaAndLatinLettersOrDigits) {
  // 10 px ems: (2 × 10 + 4) / 8 = 3 px on each side of A and 1.
  EXPECT_EQ(layoutText("字A字1か", withoutGrid("ja"), CssTextAlign::Left, 400)[0].xpos, (X{0, 13, 26, 39, 52}));
  EXPECT_EQ(layoutText("字A", withoutGrid("zh"), CssTextAlign::Left, 400)[0].xpos, (X{0, 13}));
}
TEST(CjkLatinGap, NoGapAtASpaceAMarkAFullWidthLetterOrInOtherBooks) {
  const auto xpos = [](const TypographyProfile& profile, const std::vector<const char*>& words) {
    ParsedText text(false, false, aligned(CssTextAlign::Left));
    text.setTypography(profile);
    for (const char* word : words) text.addWord(word, EpdFontFamily::REGULAR);
    return layout(text, 400)[0].xpos;
  };
  EXPECT_EQ(xpos(withoutGrid("ja"), {"字", "A字"}), (X{0, 15, 28}));           // the source's space; the gap after A
  EXPECT_EQ(xpos(withoutGrid("ja"), {"字「A」字"}), (X{0, 10, 20, 30, 40}));   // next to brackets
  EXPECT_EQ(xpos(withoutGrid("ja"), {"字ＡＢ字"}), (X{0, 10, 20, 30}));        // full-width letters
  EXPECT_EQ(xpos(withoutGrid("ja"), {"ｱA"}), (X{0, 10}));                      // half-width katakana
  EXPECT_EQ(xpos(TypographyProfile::forLanguage("ko"), {"漢A"}), (X{0, 10}));  // Korean books (KLREQ)
  EXPECT_EQ(xpos(TypographyProfile{}, {"字A字"}), (X{0, 10, 20}));             // other books (spec 5.6)
}
TEST(CjkLatinGap, ALineBreakAtTheGapDropsIt) {
  // 字字字A is 43 px with its gap and fills 43 px; the last 字 would need 13 px more and starts the next line at 0.
  // The other way round, A starts the next line at 0.
  for (const bool greedy : {false, true}) {
    const auto after = layoutText("字字字A字", withoutGrid("ja"), CssTextAlign::Left, 43, greedy);
    ASSERT_EQ(wordsOf(after), (Words{{"字", "字", "字", "A"}, {"字"}})) << (greedy ? "greedy" : "DP");
    EXPECT_EQ(after[0].xpos, (X{0, 10, 20, 33}));
    EXPECT_EQ(after[1].xpos, (X{0}));
    const auto before = layoutText("字字字字A", withoutGrid("ja"), CssTextAlign::Left, 40, greedy);
    ASSERT_EQ(wordsOf(before), (Words{{"字", "字", "字", "字"}, {"A"}})) << (greedy ? "greedy" : "DP");
    EXPECT_EQ(before[1].xpos, (X{0}));
  }
}
TEST(CjkLatinGap, TheGapIsAQuarterEmOfTheCjkSide) {
  // 字 at 160 % is 16 px: the gaps on both of its sides are (2 × 16 + 4) / 8 = 4 px, though the letters are at 100 %.
  ParsedText text(false, false, aligned(CssTextAlign::Left));
  text.setTypography(withoutGrid("ja"));
  text.addWord("A", EpdFontFamily::REGULAR);
  text.addWord("字", EpdFontFamily::REGULAR, false, /*attachToPrevious=*/true, 160);
  text.addWord("A", EpdFontFamily::REGULAR, false, /*attachToPrevious=*/true);
  EXPECT_EQ(layout(text, 400)[0].xpos, (X{0, 14, 34}));
}
TEST(CjkLatinGap, TheGapIsTheCjkSidesAlsoWhenTheLatinSideIsLarger) {
  // A at 160 % is 16 px beside 字 at 100 %: the gap is (2 × 10 + 4) / 8 = 3 px, not the 4 px of the larger side.
  ParsedText text(false, false, aligned(CssTextAlign::Left));
  text.setTypography(withoutGrid("ja"));
  text.addWord("字", EpdFontFamily::REGULAR);
  text.addWord("A", EpdFontFamily::REGULAR, false, /*attachToPrevious=*/true, 160);
  text.addWord("字", EpdFontFamily::REGULAR, false, /*attachToPrevious=*/true);
  EXPECT_EQ(layout(text, 400)[0].xpos, (X{0, 13, 32}));
}
TEST(CjkLatinGap, AFontWithoutCjkGlyphsGetsNoGap) {
  // A Latin reader font has no 一 of its own: no em, so no gap, as no grid and no narrowed mark (A3a).
  EXPECT_EQ(layoutText("字A字", TypographyProfile::forLanguage("ja"), CssTextAlign::Left, 400, false,
                       GfxRenderer::LATIN_FONT)[0]
                .xpos,
            (X{0, 10, 20}));
}
TEST(CjkLatinGap, TheGapStretchesWithJustification) {
  // 字A字字 is 46 px; the 4 px left on 50 go 1, 1 and 2 to its three gaps (the two CJK-Latin gaps among them), flush.
  const auto lines = layoutText("字A字字字字", withoutGrid("ja"), CssTextAlign::Justify, 50);
  ASSERT_EQ(wordsOf(lines), (Words{{"字", "A", "字", "字"}, {"字", "字"}}));
  EXPECT_EQ(lines[0].xpos, (X{0, 14, 28, 40}));
}

// A superscript or subscript belongs to the text it is set beside (CLREQ 6.1.2.3): no line ends between the two, and
// the seam after it is the one that text has with what follows. The shim draws a shifted word at its full 10 px a
// character.
struct Piece {
  const char* text;
  EpdFontFamily::Style style = EpdFontFamily::REGULAR;
  bool spaceBefore = false;
};
std::vector<Line> layoutPieces(const std::vector<Piece>& pieces, const char* language, const uint16_t width,
                               const bool greedy = false) {
  ParsedText text(false, greedy, aligned(CssTextAlign::Left));
  text.setTypography(withoutGrid(language));
  for (const Piece& piece : pieces) {
    text.addWord(piece.text, piece.style, false, /*attachToPrevious=*/!piece.spaceBefore && &piece != &pieces.front());
  }
  return layout(text, width);
}
TEST(CjkNoteMarks, NoLineStartsWithTheMarkOfTheLineBefore) {
  // Four characters fill 40 px: the mark takes the one it stands on to the next line with it.
  for (const auto mark : {EpdFontFamily::SUP, EpdFontFamily::SUB}) {
    for (const char* language : {"ja", "zh", "zh-TW"}) {
      for (const bool greedy : {false, true}) {
        EXPECT_EQ(wordsOf(layoutPieces({{"字字字字"}, {"1", mark}, {"字字"}}, language, 40, greedy)),
                  (Words{{"字", "字", "字"}, {"字", "1", "字", "字"}}))
            << language << (greedy ? " greedy" : " DP");
      }
    }
  }
}
TEST(CjkNoteMarks, ThePunctuationAfterAMarkStaysWithIt) {
  // 字¹。: kinsoku keeps 。 with what is before it, the mark and its character.
  EXPECT_EQ(wordsOf(layoutPieces({{"字字字字"}, {"1", EpdFontFamily::SUP}, {"。字"}}, "ja", 50)),
            (Words{{"字", "字", "字"}, {"字", "1", "。", "字"}}));
}
TEST(CjkNoteMarks, AShortMarkIsSetWhole) {
  // 注四 is one mark. A note's text set as a superscript breaks as any other.
  EXPECT_EQ(wordsOf(layoutPieces({{"字字字"}, {"注四", EpdFontFamily::SUP}, {"字"}}, "zh", 40)),
            (Words{{"字", "字"}, {"字", "注", "四", "字"}}));
  EXPECT_EQ(layoutPieces({{"字"}, {"一二三四五六七八", EpdFontFamily::SUP}}, "zh", 40).size(), 3u);
}
TEST(CjkNoteMarks, AMarkInCjkTextHasNoGapBesideIt) {
  EXPECT_EQ(layoutPieces({{"字"}, {"1", EpdFontFamily::SUP}, {"字"}}, "ja", 400)[0].xpos, (X{0, 10, 20}));
  EXPECT_EQ(layoutPieces({{"字"}, {"[1]", EpdFontFamily::SUP}, {"字"}}, "ja", 400)[0].xpos, (X{0, 10, 40}));
  EXPECT_EQ(layoutPieces({{"字。"}, {"1", EpdFontFamily::SUP}, {"字"}}, "ja", 400)[0].xpos, (X{0, 10, 20, 30}));
}
TEST(CjkNoteMarks, TheGapAfterAMarkIsTheOneItsTextTakes) {
  // A¹字 and 10²字: the gap of A字. 字¹A: that of 字A, where a line may end too.
  EXPECT_EQ(layoutPieces({{"A"}, {"1", EpdFontFamily::SUP}, {"字"}}, "ja", 400)[0].xpos, (X{0, 10, 23}));
  EXPECT_EQ(layoutPieces({{"字"}, {"1", EpdFontFamily::SUP}, {"A"}}, "ja", 400)[0].xpos, (X{0, 10, 23}));
  EXPECT_EQ(wordsOf(layoutPieces({{"字字"}, {"1", EpdFontFamily::SUP}, {"AB"}}, "ja", 40)),
            (Words{{"字", "字", "1"}, {"AB"}}));
  // An opening bracket holds what follows its mark.
  EXPECT_EQ(wordsOf(layoutPieces({{"字字「"}, {"1", EpdFontFamily::SUP}, {"字"}}, "ja", 45)),
            (Words{{"字", "字"}, {"「", "1", "字"}}));
}
TEST(CjkNoteMarks, AMarkThatStandsOnNothingIsTextOfItsOwn) {
  // A note's number before its text, and one after a space: the gap beside Han as ever, the space the source's.
  EXPECT_EQ(layoutPieces({{"1", EpdFontFamily::SUP}, {"字"}}, "ja", 400)[0].xpos, (X{0, 13}));
  EXPECT_EQ(layoutPieces({{"字"}, {"1", EpdFontFamily::SUP, true}, {"字"}}, "ja", 400)[0].xpos, (X{0, 15, 28}));
}

// Push-in (spec 5.3): a line one token too long first narrows its marks to their minimum widths, then its CJK-Latin
// gaps, before it breaks earlier.
TEST(CjkPushIn, ALineEndMarkHalvesSoTheLineHoldsIt) {
  // Japanese: 字字字字。 is 50 px with 。 full at the line end, 45 with it at its line-end minimum (half): it holds 45
  // px. The DP pushes it in too: 5 px of 45 cost it 197, against 137,641 for the 15 px hole of 字字字 | 字。字字.
  for (const bool greedy : {false, true}) {
    const auto lines = layoutText("字字字字。字字", withoutGrid("ja"), CssTextAlign::Left, 45, greedy);
    EXPECT_EQ(wordsOf(lines), (Words{{"字", "字", "字", "字", "。"}, {"字", "字"}}))
        << (greedy ? "greedy breaker" : "DP breaker");
  }
}
TEST(CjkPushIn, AMidLineMarkGivesWayBeforeTheLineBreaksEarlier) {
  // Simplified Chinese (every book's table): 字、字字字。 is 55 px with the line-end 。 at half; 、 gives its 5 px
  // blank mid-line, so the line fits 50 px and 、 is drawn 5 px wide. The DP: 122 pushed in, 6,561 for 字、字字.
  for (const bool greedy : {false, true}) {
    const auto lines = layoutText("字、字字字。字字", TypographyProfile{}, CssTextAlign::Left, 50, greedy);
    ASSERT_EQ(wordsOf(lines), (Words{{"字", "、", "字", "字", "字", "。"}, {"字", "字"}}))
        << (greedy ? "greedy breaker" : "DP breaker");
    EXPECT_EQ(lines[0].xpos, (X{0, 10, 15, 25, 35, 45})) << (greedy ? "greedy breaker" : "DP breaker");
  }
}
TEST(CjkPushIn, LineEdgeMarksGiveWayFirst) {
  // Japanese 字、字字。 is 50 px. On 45 the line-end 。 halves and 、 keeps its width (JLREQ 3.8.3: the line-end blank
  // goes first); on 40 、 halves too. The DP takes the 45 px line pushed in (197 against 137,641 for 字、字), but on 40
  // it stretches 字、字 at 24,649 against 24,650 pushed in, so that half is greedy only.
  for (const bool greedy : {false, true}) {
    const auto wide = layoutText("字、字字。字字", withoutGrid("ja"), CssTextAlign::Left, 45, greedy);
    ASSERT_EQ(wordsOf(wide), (Words{{"字", "、", "字", "字", "。"}, {"字", "字"}}))
        << (greedy ? "greedy breaker" : "DP breaker");
    EXPECT_EQ(wide[0].xpos, (X{0, 10, 20, 30, 40})) << (greedy ? "greedy breaker" : "DP breaker");
  }
  const auto narrow = layoutText("字、字字。字字", withoutGrid("ja"), CssTextAlign::Left, 40, true);
  ASSERT_EQ(wordsOf(narrow), (Words{{"字", "、", "字", "字", "。"}, {"字", "字"}}));
  EXPECT_EQ(narrow[0].xpos, (X{0, 10, 15, 25, 35}));
}
TEST(CjkPushIn, ALineEndMarkIsHalfOrFullNothingInBetween) {
  // On 48 px the line needs 2 px and the line-end 。 gives its whole 5 (spec 5.2: half or full); justification spreads
  // the 3 left over, 1 and 2, and the line ends flush with 。 at half width. The DP: 2 pushed in, 278,784 for 字、字.
  for (const bool greedy : {false, true}) {
    const auto lines = layoutText("字、字字。字字", withoutGrid("ja"), CssTextAlign::Justify, 48, greedy);
    ASSERT_EQ(wordsOf(lines), (Words{{"字", "、", "字", "字", "。"}, {"字", "字"}}))
        << (greedy ? "greedy breaker" : "DP breaker");
    EXPECT_EQ(lines[0].xpos, (X{0, 10, 21, 33, 43})) << (greedy ? "greedy breaker" : "DP breaker");
  }
}
TEST(CjkPushIn, TheCjkLatinGapGivesWayLast) {
  // Japanese 字、字A字 is 56 px: 50 of characters and two 3 px gaps. On 49 px 、 gives its 5 px first, then each gap
  // 1 px (shares of the last 2), down from 3 to 2. The DP stretches 字、字A instead (6 px of 49 cost 361, the 7 px
  // pushed in 901), so this is greedy only.
  const auto lines = layoutText("字、字A字字字", withoutGrid("ja"), CssTextAlign::Left, 49, true);
  ASSERT_EQ(wordsOf(lines), (Words{{"字", "、", "字", "A", "字"}, {"字", "字"}}));
  EXPECT_EQ(lines[0].xpos, (X{0, 10, 15, 27, 39}));
}
TEST(CjkPushIn, APushedInLineFillsItsLineInEveryAlignment) {
  // The pushed-in line of AMidLineMarkGivesWay... is exactly 50 px: no stretch when justified, no offset when centred
  // or set right. Placed by its natural 55 px it would start 2 or 5 px left of the margin.
  for (const bool greedy : {false, true}) {
    for (const CssTextAlign alignment : {CssTextAlign::Justify, CssTextAlign::Center, CssTextAlign::Right}) {
      const auto lines = layoutText("字、字字字。字字", TypographyProfile{}, alignment, 50, greedy);
      ASSERT_EQ(lines.size(), 2u) << (greedy ? "greedy breaker" : "DP breaker");
      EXPECT_EQ(lines[0].xpos, (X{0, 10, 15, 25, 35, 45}))
          << static_cast<int>(alignment) << (greedy ? " greedy breaker" : " DP breaker");
    }
  }
  // With CJK-Latin gaps: the line of TheCjkLatinGapGivesWayLast is pushed in to exactly 49 px. The last line, 字A, is
  // 23 px with its 3 px gap: set right it starts 26 px in, centred 13 (justified, it is the paragraph's last line).
  // Greedy only, as that test.
  for (const auto& [alignment, lastX] : std::vector<std::pair<CssTextAlign, X>>{
           {CssTextAlign::Justify, {0, 13}}, {CssTextAlign::Center, {13, 26}}, {CssTextAlign::Right, {26, 39}}}) {
    const auto lines = layoutText("字、字A字字A", withoutGrid("ja"), alignment, 49, true);
    ASSERT_EQ(wordsOf(lines), (Words{{"字", "、", "字", "A", "字"}, {"字", "A"}})) << static_cast<int>(alignment);
    EXPECT_EQ(lines[0].xpos, (X{0, 10, 15, 27, 39})) << static_cast<int>(alignment);
    EXPECT_EQ(lines[1].xpos, lastX) << static_cast<int>(alignment);
  }
}
TEST(CjkPushIn, AWordHyphenatedEarlierKeepsTheShrinkInStep) {
  // 가나다라마바 splits after 가나다라마 (Korean, hyphenation on), inserting a token. The next line, 바 字、字字, is 55
  // px and fits 50 only with 、 halved: the inserted token must not move 、's shrink onto another token.
  Hyphenator::setPreferredLanguage("ko");
  ParsedText text(false, /*hyphenationEnabled=*/true, aligned(CssTextAlign::Left));
  text.addWord("가나다라마바", EpdFontFamily::REGULAR);
  text.addWord("字、字字字。字字", EpdFontFamily::REGULAR);
  const auto lines = layout(text, 50);
  ASSERT_EQ(wordsOf(lines), (Words{{"가나다라마"}, {"바", "字", "、", "字", "字"}, {"字", "。", "字", "字"}}));
  EXPECT_EQ(lines[1].xpos, (X{0, 15, 25, 30, 40}));
}
TEST(CjkPushIn, TheDpPrefersAsSlightAStretchToAPushIn) {
  // Simplified Chinese 字、字字字 is 50 px and fits 45 only pushed in; 字、字字 is 40 px, 5 short. Both have a cubic
  // badness of 13 (5 px of 45): stretched 196, pushed in 197. The DP stretches; the greedy breaker always pushes in.
  const auto dp = layoutText("字、字字字字字", TypographyProfile{}, CssTextAlign::Left, 45, /*greedy=*/false);
  ASSERT_EQ(wordsOf(dp), (Words{{"字", "、", "字", "字"}, {"字", "字", "字"}}));
  EXPECT_EQ(dp[0].xpos, (X{0, 10, 20, 30}));
  const auto greedy = layoutText("字、字字字字字", TypographyProfile{}, CssTextAlign::Left, 45, true);
  ASSERT_EQ(wordsOf(greedy), (Words{{"字", "、", "字", "字", "字"}, {"字", "字"}}));
  EXPECT_EQ(greedy[0].xpos, (X{0, 10, 15, 25, 35}));
}
TEST(CjkPushIn, ALastLineThatFitsOnlyPushedInPaysForIt) {
  // 字、字字字 alone: a last line costs nothing at its natural width only. Pushed in it costs 197 as above, and
  // 字、字字 | 字 196, so the DP stretches here too.
  const auto lines = layoutText("字、字字字", TypographyProfile{}, CssTextAlign::Left, 45, /*greedy=*/false);
  ASSERT_EQ(wordsOf(lines), (Words{{"字", "、", "字", "字"}, {"字"}}));
}
TEST(CjkPushIn, ThePenaltyTipsATieTowardTheParagraphWithoutPushIn) {
  // Simplified Chinese on 220 px, where 10 px of slack still has a badness of 0: 31 characters, 、, 10 characters,
  // 」』。 and 字字. Breaking after 21 characters (10 px short, cost 1) leaves a second line through 。 of 225 px that
  // fits only pushed in (cost 2); breaking after 22 (exact, 1) leaves it a character shorter, 215 px (1). Without
  // the penalty both paragraphs would cost 2, and the DP would keep the first it met: the shorter first line, with
  // push-in.
  std::string text;
  const auto han = [&text](const int count) {
    for (int k = 0; k < count; ++k) text += "字";
  };
  han(31);
  text += "、";
  han(10);
  text += "」』。";
  han(2);
  const auto lines = layoutText(text.c_str(), TypographyProfile{}, CssTextAlign::Left, 220, /*greedy=*/false);
  ASSERT_EQ(lines.size(), 3u);
  EXPECT_EQ(lineSize(lines, 0), 22u);
  EXPECT_EQ(lineSize(lines, 1), 23u);
  EXPECT_EQ(lines[1].xpos.back(), 210);  // 。 at its natural place: nothing gave way
}
TEST(CjkPushIn, TheDpCountsWhatTheCjkLatinGapsGive) {
  // Japanese 字字A字。 is 56 px with its two 3 px gaps and the line-end 。 full; 。 gives 5 and the gaps 2 each, so it
  // fits 50 px pushed in. The DP takes it (325, against 155,236 for the 17 px hole of 字字A): 。 halves and the
  // second gap gives the last pixel.
  for (const bool greedy : {false, true}) {
    const auto lines = layoutText("字字A字。字字", withoutGrid("ja"), CssTextAlign::Left, 50, greedy);
    ASSERT_EQ(wordsOf(lines), (Words{{"字", "字", "A", "字", "。"}, {"字", "字"}}))
        << (greedy ? "greedy breaker" : "DP breaker");
    EXPECT_EQ(lines[0].xpos, (X{0, 10, 23, 35, 45})) << (greedy ? "greedy breaker" : "DP breaker");
  }
}
TEST(CjkPushIn, APureCjkParagraphWithoutPunctuationLaysOutAsBefore) {
  // Nothing on these lines can give way: both breakers break and justify as before push-in (spec 5.3).
  for (const bool greedy : {false, true}) {
    const auto lines = layoutText("一二三四五六七八九十百千", withoutGrid("ja"), CssTextAlign::Justify, 55, greedy);
    ASSERT_EQ(wordsOf(lines), (Words{{"一", "二", "三", "四", "五"}, {"六", "七", "八", "九", "十"}, {"百", "千"}}));
    EXPECT_EQ(lines[0].xpos, (X{0, 11, 22, 33, 45}));
  }
}
