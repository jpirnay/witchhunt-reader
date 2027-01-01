// LineLayoutTest.cpp
//
// Where a line of words ends and how wide the gaps between its words are, on the real ParsedText against the
// fixed-width renderer shim (a glyph 10 px wide, a space 5 px, no kerning unless a test sets some):
//
//   - a line is broken for the gaps it is set with, at any size of its words
//   - justification gives every word space of a line the same share, whatever mark follows it
//   - a line may end after a dash, but not before the quotation mark that closes the dash's word
//   - a word with soft hyphens divides at one of them, and elsewhere only on a line none of them fits
//   - the geminate l of Catalan loses its dot where a line ends at it, and has it again when the line is set anew
//   - beside a float a word is cut only where its own row is too narrow for it

#include <Utf8.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "Epub/ParsedText.h"
#include "Epub/blocks/TextBlock.h"
#include "Epub/hyphenation/Hyphenator.h"
#include "Epub/hyphenation/LanguageRegistry.h"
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

// Six words of a justified line, the third one opening with the mark. Every space of the line is as wide as the others:
// a list of closing marks cannot tell »So« from «So».
TEST(Justification, EveryWordSpaceOfALineGetsTheSameShare) {
  const GfxRenderer renderer;
  for (const char* marked :
       {"»So«", "›So‹", "«So»", "‹So›", "„So“", "‚So‘", "“So”", "‘So’", "”So”", "»So»", "’So’", "’twas", "\"So\"",
        "– so", "— so", "… so", "…so",  "–",    "—",    "…",    "?",    "!",    ":",    ";",    ")"}) {
    ParsedText text(false, false, blockStyle(CssTextAlign::Justify));
    for (const std::string word : {"Er", "sagte"}) text.addWord(word, kRegular);
    std::string word;
    for (const char* p = marked;; ++p) {
      if (*p != ' ' && *p != 0) {
        word += *p;
        continue;
      }
      text.addWord(word, kRegular);
      word.clear();
      if (*p == 0) break;
    }
    for (const std::string rest : {"und", "ging", "weiter"}) text.addWord(rest, kRegular);
    text.addWord("xxxxxxxxxxxxxxxxxxxxxxxxx", kRegular);  // the second line: the first is justified
    const auto lines = layout(text, renderer, 400);
    ASSERT_EQ(2u, lines.size()) << marked;
    const std::vector<int>& gaps = lines[0].gapsIn;
    ASSERT_GE(gaps.size(), 5u) << marked;
    EXPECT_GT(gaps[0], GfxRenderer::SPACE_W) << marked;
    for (const int gap : gaps) EXPECT_EQ(gaps[0], gap) << marked;
  }
}

// A Chinese line with a Hebrew word in it is set by the line pass for bidi text, which gives the CJK marks their whole
// width where the breaker counted half: 90 px of words or more on a measure of 80. Its space keeps its width, and the
// line runs over; a share of what it lacked drew the word over the marks before it.
TEST(Justification, ABidiLineWiderThanItsMeasureKeepsItsSpaces) {
  const GfxRenderer renderer;
  for (const bool hyphenation : {false, true}) {
    ParsedText text(false, hyphenation, blockStyle(CssTextAlign::Justify));
    text.addWord("字」。", kRegular);
    text.addWord("של「字」。字字字字字", kRegular);
    const auto lines = layout(text, renderer, 80);
    ASSERT_GE(lines.size(), 2u) << hyphenation;
    for (const Line& line : lines) {
      for (const int gap : line.gapsIn) EXPECT_GE(gap, 0) << hyphenation;
    }
    const std::vector<int>& gaps = lines[0].gapsIn;
    EXPECT_GT(lines[0].right, 80) << hyphenation;
    EXPECT_EQ(GfxRenderer::SPACE_W, *std::max_element(gaps.begin(), gaps.end())) << hyphenation;
  }
}

// A space the book did not write stays away: French with no-break spaces, each glued to its mark, and the full stop
// glued to the word before it. The no-break spaces stretch as the word spaces do; the seams of the marks do not open.
TEST(Justification, AGluedMarkStaysWithItsWord) {
  const GfxRenderer renderer;
  ParsedText text(false, false, blockStyle(CssTextAlign::Justify));
  text.addWord("Il", kRegular);
  text.addWord("«", kRegular);
  text.addWord(" ", kRegular, false, true);
  text.addWord("Non", kRegular, false, true);
  text.addWord(" ", kRegular, false, true);
  text.addWord("»", kRegular, false, true);
  text.addWord(".", kRegular, false, true);
  text.addWord("puis", kRegular);
  text.addWord("xxxxxxxxxxxxxxxxxxxxxxxxx", kRegular);
  const auto lines = layout(text, renderer, 250);
  ASSERT_EQ(2u, lines.size());
  ASSERT_EQ(8u, lines[0].words.size());
  EXPECT_EQ(0, lines[0].gapsIn[5]) << "between » and the full stop";
  EXPECT_EQ(0, lines[0].gapsIn[1]) << "between « and its no-break space";
  EXPECT_GT(lines[0].gapsIn[0], GfxRenderer::SPACE_W);
  EXPECT_EQ(lines[0].gapsIn[0], lines[0].gapsIn[6]);
}

// "Never—" and its closing quote: the line has room for the dash and not for the mark (130 px of words, a space, 70 px
// to the dash, of 210). The word goes over whole, as it does before a full stop.
TEST(DashBreaks, AQuoteThatClosesStaysWithItsDash) {
  const GfxRenderer renderer;
  for (const bool hyphenation : {false, true}) {
    for (const char* quote : {"\"", "”", "'", "’", "«", "“", "‘", "‹", "»", "›", ".", "!\"", "’”", "\",", "'—"}) {
      const std::string word = std::string("\"Never—") + quote;
      ParsedText text(false, hyphenation, blockStyle(CssTextAlign::Left));
      for (const std::string& w : {std::string("aaaa"), std::string("bbbb"), std::string("cccc"), word,
                                   std::string("he"), std::string("said")}) {
        text.addWord(w, kRegular);
      }
      const auto lines = layout(text, renderer, 210);
      ASSERT_EQ(2u, lines.size()) << word;
      EXPECT_EQ((std::vector<std::string>{"aaaa", "bbbb", "cccc"}), lines[0].words) << word;
    }
  }
}

// The closing mark after an inline tag comes as a token of its own, glued to the dash. 208 px: a curly quote alone in
// its token counts half at the line's end here, as wide as its em in the shim's font (CjkPunctuation).
TEST(DashBreaks, AQuoteGluedAfterATagStaysWithItsDash) {
  const GfxRenderer renderer;
  for (const char* quote : {"\"", "”", "’", "“", "«"}) {
    ParsedText text(false, false, blockStyle(CssTextAlign::Left));
    for (const char* w : {"aaaa", "bbbb", "cccc", "\"Never—"}) text.addWord(w, kRegular);
    text.addWord(quote, kRegular, false, /*attachToPrevious=*/true);
    for (const char* w : {"he", "said"}) text.addWord(w, kRegular);
    const auto lines = layout(text, renderer, 208);
    ASSERT_EQ(2u, lines.size()) << quote;
    EXPECT_EQ((std::vector<std::string>{"aaaa", "bbbb", "cccc"}), lines[0].words) << quote;
  }
}

// A quotation mark that opens the next word goes with it: the line ends after the dash.
TEST(DashBreaks, AQuoteThatOpensGoesWithTheNextWord) {
  const GfxRenderer renderer;
  for (const char* next :
       {"\"Never\"", "“Never”", "„Never“", "»Never«", "”Never”", "’twas", "\"'Tis", "Never", "(no)"}) {
    for (const bool glued : {false, true}) {
      ParsedText text(false, false, blockStyle(CssTextAlign::Left));
      for (const char* w : {"aaaa", "bbbb"}) text.addWord(w, kRegular);
      if (glued) {
        text.addWord("cccc—", kRegular);
        text.addWord(next, kRegular, false, /*attachToPrevious=*/true);
      } else {
        text.addWord(std::string("cccc—") + next, kRegular);
      }
      const auto lines = layout(text, renderer, 145);
      ASSERT_EQ(2u, lines.size()) << next;
      EXPECT_EQ((std::vector<std::string>{"aaaa", "bbbb", "cccc—"}), lines[0].words) << next;
      EXPECT_EQ(std::vector<std::string>{next}, lines[1].words);
    }
  }
}

// "Satelliten" + soft hyphen + "systems" at the end of a line, and on lines of its own narrower than either part: there
// the language's breaks come before a cut between any two letters.
TEST(SoftHyphens, AWordDividesAtOneAndElsewhereOnlyWhereNoneFits) {
  const GfxRenderer renderer;
  const ScopedLanguageHyphenator scoped(Hyphenator::forLanguage("de"));
  const auto linesAt = [&](const uint16_t width) {
    ParsedText text(false, /*hyphenationEnabled=*/true, blockStyle(CssTextAlign::Left));
    text.addWord("drei", kRegular);
    text.addWord("Satelliten\xC2\xADsystems", kRegular);
    std::vector<std::string> lines;
    for (const Line& line : layout(text, renderer, width)) {
      lines.emplace_back();
      for (const std::string& word : line.words) lines.back() += (lines.back().empty() ? "" : " ") + word;
    }
    return lines;
  };
  EXPECT_EQ((std::vector<std::string>{"drei Satelliten-", "systems"}), linesAt(160));
  // "drei Satelli-" fits 130 px, and is not where the word says it divides.
  EXPECT_EQ((std::vector<std::string>{"drei", "Satelliten-", "systems"}), linesAt(130));
  EXPECT_EQ((std::vector<std::string>{"drei", "Satelli-", "ten-", "systems"}), linesAt(80));
}

namespace {

// The Catalan patterns, from the pack the repo hosts: its header (HyphenationPack.h) holds the root at 12 and the
// trie's size at 16.
struct CatalanPack {
  std::vector<uint8_t> bytes;
  LanguageHyphenator hyphenator;

  CatalanPack() {
    std::ifstream in(HYPHENATION_PACK_DIR "/Hyphenation-Catalan/hyph-ca.cphyph", std::ios::binary);
    bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    if (bytes.size() <= 24) return;
    const auto word = [&](const size_t at) {
      return bytes[at] | bytes[at + 1] << 8 | bytes[at + 2] << 16 | static_cast<uint32_t>(bytes[at + 3]) << 24;
    };
    const LanguageEntry& entry = *findLanguageEntry("ca");
    hyphenator = LanguageHyphenator(SerializedHyphenationPatterns{word(12), bytes.data() + 24, word(16)},
                                    entry.isLetter, entry.toLower, entry.minPrefix, entry.minSuffix);
  }
};

// The lines of "molt" and `word` at `width`, the first one set anew without its hyphenation when `retry`, as at the
// foot of a page; `lastOffset` gets the book's offset of the last line's first word, whose own is 4.
std::vector<std::string> linesAfterMolt(const std::string& word, const uint16_t width, const bool retry,
                                        uint32_t* lastOffset = nullptr) {
  const GfxRenderer renderer;
  ParsedText text(false, /*hyphenationEnabled=*/true, blockStyle(CssTextAlign::Left));
  text.addWord("molt", kRegular, false, false, 100, /*visibleOffset=*/0);
  text.addWord(word, kRegular, false, false, 100, /*visibleOffset=*/4);
  std::vector<std::string> lines;
  text.layoutAndExtractLines(
      renderer, kFontId, width,
      [&](std::unique_ptr<TextBlock> block, const bool endsHyphenated, const bool suppressRetry) {
        if (retry && endsHyphenated && !suppressRetry && lines.empty()) {
          return ParsedText::LineProcessResult::RetryWithoutHyphenation;
        }
        std::string line;
        for (uint16_t i = 0; i < block->wordCount(); ++i) line += (i > 0 ? " " : "") + std::string(block->wordText(i));
        lines.push_back(line);
        if (lastOffset) *lastOffset = text.lastLineVisibleOffset();
        return ParsedText::LineProcessResult::Accepted;
      },
      /*includeLastLine=*/true);
  return lines;
}

}  // namespace

// "intel·ligent" over two lines is "intel-" and "ligent" (the Institut's Ortografia catalana). The line has room for
// "molt intel-" to the pixel: the dot is neither drawn nor counted.
TEST(GeminateL, LosesItsDotWhereTheLineEndsAtIt) {
  const CatalanPack catalan;
  ASSERT_TRUE(catalan.hyphenator.hasPatterns());
  const ScopedLanguageHyphenator scoped(&catalan.hyphenator);
  uint32_t offset = 0;
  EXPECT_EQ((std::vector<std::string>{"molt intel-", "ligent"}), linesAfterMolt("intel·ligent", 105, false, &offset));
  EXPECT_EQ(4u + 7u, offset) << "the dot is text of the book: its two bytes count";
  EXPECT_EQ((std::vector<std::string>{"molt IL-", "LUSIÓ"}), linesAfterMolt("IL·LUSIÓ", 75, false));
  // A break elsewhere leaves the dot where it is.
  EXPECT_EQ((std::vector<std::string>{"molt intel·li-", "gent"}), linesAfterMolt("intel·ligent", 135, false));
}

// The line is asked for again without its hyphenation at a page's foot: the word is the book's again.
TEST(GeminateL, HasItsDotAgainWhenTheLineIsSetAnew) {
  const CatalanPack catalan;
  {
    const ScopedLanguageHyphenator scoped(&catalan.hyphenator);
    EXPECT_EQ((std::vector<std::string>{"molt", "intel·ligent"}), linesAfterMolt("intel·ligent", 120, true));
    EXPECT_EQ((std::vector<std::string>{"molt", "excel·lent"}), linesAfterMolt("excel·lent", 110, true));
  }
  // A soft hyphen between two letters l was never a dot.
  const ScopedLanguageHyphenator scoped(Hyphenator::forLanguage("de"));
  EXPECT_EQ((std::vector<std::string>{"molt Satel-", "liten"}), linesAfterMolt("Satel\xC2\xADliten", 110, false));
  EXPECT_EQ((std::vector<std::string>{"molt", "Satelliten"}), linesAfterMolt("Satel\xC2\xADliten", 110, true));
}

// A float 150 px wide beside the first two rows of 300 px. The word of twenty letters is 200 px wide: it comes on the
// fourth row, which holds it.
TEST(FloatRows, AWordIsMeasuredAgainstItsOwnRow) {
  const GfxRenderer renderer;
  const std::string longWord = "abcdefghijklmnopqrst";
  for (const bool hyphenation : {false, true}) {
    BlockStyle style = blockStyle(CssTextAlign::Left);
    style.floatZones[0] = FloatZone{0, 40, 150, false};
    style.floatZoneCount = 1;
    ParsedText text(false, hyphenation, style);
    for (const char* word : {"aaaa", "bbbb", "cccc", "dddd", "eeee", "ffff", longWord.c_str(), "gggg", "hhhh"}) {
      text.addWord(word, kRegular);
    }
    const auto lines = layout(text, renderer, 300, 100, /*lineHeight=*/20);
    bool whole = false;
    for (const Line& line : lines) {
      for (const std::string& word : line.words) whole |= word == longWord;
    }
    EXPECT_TRUE(whole) << hyphenation;
    ASSERT_GE(lines.size(), 3u);
    EXPECT_LE(lines[0].right, 150);
    EXPECT_LE(lines[1].right, 150);
  }
}

// On the first row it fits no line: it is cut there, for that row, and goes on below.
TEST(FloatRows, AWordTooWideForItsRowIsCutForIt) {
  const GfxRenderer renderer;
  BlockStyle style = blockStyle(CssTextAlign::Left);
  style.floatZones[0] = FloatZone{0, 20, 150, false};
  style.floatZoneCount = 1;
  ParsedText text(false, false, style);
  for (const char* word : {"abcdefghijklmnopqrst", "gggg"}) text.addWord(word, kRegular);
  const auto lines = layout(text, renderer, 300, 100, /*lineHeight=*/20);
  ASSERT_EQ(2u, lines.size());
  EXPECT_LE(lines[0].right, 150);
  EXPECT_GE(lines[0].right, 120);
}
