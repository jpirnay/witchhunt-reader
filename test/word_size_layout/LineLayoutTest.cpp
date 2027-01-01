// LineLayoutTest.cpp
//
// Where a line of words ends and how wide the gaps between its words are, on the real ParsedText against the
// fixed-width renderer shim (a glyph 10 px wide, a space 5 px, no kerning unless a test sets some):
//
//   - a line is broken for the gaps it is set with, at any size of its words

#include <Utf8.h>
#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

#include "Epub/ParsedText.h"
#include "Epub/blocks/TextBlock.h"
#include "GfxRenderer.h"

namespace {

constexpr int kFontId = 1;
constexpr auto kRegular = EpdFontFamily::REGULAR;

struct Line {
  std::vector<std::string> words;
  std::vector<int> x;
  int right = 0;            // where the last word ends
  std::vector<int> gapsIn;  // the room before each word but the first
};

// `scalePct` is the size of every word of the block, which the shim's glyph widths scale by.
std::vector<Line> layout(ParsedText& text, const GfxRenderer& renderer, const uint16_t width, const int scalePct = 100,
                         const int lineHeight = 0) {
  std::vector<Line> lines;
  text.layoutAndExtractLines(
      renderer, kFontId, width,
      [&](std::unique_ptr<TextBlock> block, bool, bool) {
        Line line;
        for (uint16_t i = 0; i < block->wordCount(); ++i) {
          line.words.emplace_back(block->wordText(i), block->wordTextLen(i));
          line.x.push_back(block->wordXpos(i));
          if (i > 0) line.gapsIn.push_back(line.x.back() - line.right);
          line.right = line.x.back() +
                       GfxRenderer::countCodepoints(line.words.back().c_str()) * GfxRenderer::GLYPH_W * scalePct / 100;
        }
        lines.push_back(std::move(line));
        return ParsedText::LineProcessResult::Accepted;
      },
      /*includeLastLine=*/true, /*blockStartY=*/0, lineHeight);
  return lines;
}

BlockStyle blockStyle(const CssTextAlign align, const int scalePct = 100) {
  BlockStyle style;
  style.textIndent = 0;
  style.textIndentDefined = true;
  style.alignment = align;
  style.textAlignDefined = true;
  style.fontSizeMultiplier = TextScale::percent(scalePct);
  return style;
}

}  // namespace

// Twelve letters at twice the size, 20 px each with 10 px between them: eight fill 230 px, and a ninth would end at
// 260. Counted at the 5 px of an unscaled space, ten of them seem to fit 245.
TEST(LineGaps, EnlargedWordsStayInsideTheMeasure) {
  const GfxRenderer renderer;
  for (const bool hyphenation : {false, true}) {
    ParsedText text(false, hyphenation, blockStyle(CssTextAlign::Left, 200));
    for (const char* word : {"a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l"}) text.addWord(word, kRegular);
    const auto lines = layout(text, renderer, 245, 200);
    ASSERT_EQ(2u, lines.size()) << hyphenation;
    EXPECT_EQ(8u, lines[0].words.size()) << hyphenation;
    for (const Line& line : lines) EXPECT_LE(line.right, 245) << hyphenation;
  }
}

// Justification widens a word space; a line broken for narrower ones gave a negative share to each.
TEST(LineGaps, JustifyingEnlargedWordsNeverNarrowsTheirSpaces) {
  const GfxRenderer renderer;
  ParsedText text(false, false, blockStyle(CssTextAlign::Justify, 200));
  for (const char* word : {"a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l"}) text.addWord(word, kRegular);
  const auto lines = layout(text, renderer, 245, 200);
  ASSERT_EQ(2u, lines.size());
  for (const int gap : lines[0].gapsIn) EXPECT_GE(gap, 2 * GfxRenderer::SPACE_W);
}

// At half the size a word of two letters is 10 px and the space 3: as many words as fit are on the line.
TEST(LineGaps, ReducedWordsFillTheMeasure) {
  const GfxRenderer renderer;
  for (const bool hyphenation : {false, true}) {
    ParsedText text(false, hyphenation, blockStyle(CssTextAlign::Left, 50));
    for (int i = 0; i < 30; ++i) text.addWord("ab", kRegular);
    const auto lines = layout(text, renderer, 130, 50);
    ASSERT_GE(lines.size(), 3u);
    const int gap = lines[0].gapsIn[0];
    EXPECT_LT(gap, GfxRenderer::SPACE_W);
    EXPECT_EQ(static_cast<size_t>((130 + gap) / (10 + gap)), lines[0].words.size()) << hyphenation;
  }
}

// The kerning across a glued seam is drawn at the left word's scale, so it is counted at it. At twice the size "ab" is
// 40 px, its "." 20, the space 10 and "c" 20; the seam's -3 px are -5 (TextScale::apply rounds halves up).
TEST(LineGaps, AGluedSeamsKerningIsCountedAtItsScale) {
  GfxRenderer renderer;
  renderer.kerningPx = -3;
  const auto linesAt = [&](const uint16_t width) {
    ParsedText text(false, false, blockStyle(CssTextAlign::Left, 200));
    text.addWord("ab", kRegular);
    text.addWord(".", kRegular, false, /*attachToPrevious=*/true);
    text.addWord("c", kRegular);
    return layout(text, renderer, width, 200);
  };
  const auto fits = linesAt(85);
  ASSERT_EQ(1u, fits.size());
  EXPECT_EQ(85, fits[0].right);
  EXPECT_EQ(2u, linesAt(84).size());
}
