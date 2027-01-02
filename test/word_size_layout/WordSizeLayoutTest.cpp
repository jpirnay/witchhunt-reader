// WordSizeLayoutTest.cpp
//
// Compiles the REAL ParsedText and TextBlock against a fixed-width GfxRenderer
// shim (see GfxRenderer.h in this directory) and verifies the per-word inline
// font-size channel introduced for size-aware rendering:
//
//   - addWord() clamps and carries sizePct into the TextBlock lines
//   - all-100% lines normalize to an empty wordSizes vector (zero-cost path)
//   - word measurement scales with the word's own size, changing line breaks
//   - hyphenation word splits keep the sizes vector in lockstep
//   - TextBlock serialization round-trips sizes (and stays 1 byte for uniform lines)
//   - render baseline-aligns mixed-size words (smaller words shift down)

#include <BufferedFileIO.h>
#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

#include "Epub/FontSizeLadder.h"
#include "Epub/ParsedText.h"
#include "Epub/blocks/TextBlock.h"
#include "Epub/hyphenation/Hyphenator.h"
#include "GfxRenderer.h"

namespace {

constexpr int kFontId = 1;

struct LayoutResult {
  std::vector<std::unique_ptr<TextBlock>> lines;
};

// Lay out the given ParsedText at viewportWidth and collect the emitted lines.
LayoutResult layout(ParsedText& text, const GfxRenderer& renderer, const uint16_t viewportWidth) {
  LayoutResult result;
  text.layoutAndExtractLines(
      renderer, kFontId, viewportWidth,
      [&result](std::unique_ptr<TextBlock> line, bool, bool) {
        result.lines.push_back(std::move(line));
        return ParsedText::LineProcessResult::Accepted;
      },
      /*includeLastLine=*/true);
  return result;
}

// Suppress the automatic one-em paragraph indent so width math in tests stays simple.
BlockStyle noIndentStyle() {
  BlockStyle bs;
  bs.textIndent = 0;
  bs.textIndentDefined = true;
  return bs;
}

}  // namespace

// ---------------------------------------------------------------------------
// Size propagation and normalization
// ---------------------------------------------------------------------------

TEST(WordSizePropagation, SizesReachTextBlockLines) {
  GfxRenderer renderer;
  ParsedText text(/*extraParagraphSpacing=*/false, /*hyphenationEnabled=*/false, noIndentStyle());
  text.addWord("normal", EpdFontFamily::REGULAR);
  text.addWord("small", EpdFontFamily::REGULAR, false, false, 80);
  text.addWord("big", EpdFontFamily::REGULAR, false, false, 150);

  const auto result = layout(text, renderer, 400);
  ASSERT_EQ(result.lines.size(), 1u);
  const auto& line = *result.lines[0];
  ASSERT_TRUE(line.hasWordSizes());
  ASSERT_EQ(line.getWordSizes().size(), 3u);
  EXPECT_EQ(line.getWordSizes()[0], 100);
  EXPECT_EQ(line.getWordSizes()[1], 80);
  EXPECT_EQ(line.getWordSizes()[2], 150);
  EXPECT_EQ(line.maxSizePct(), 150);
}

TEST(WordSizePropagation, AddWordClampsToRange) {
  GfxRenderer renderer;
  ParsedText text(false, false, noIndentStyle());
  text.addWord("tiny", EpdFontFamily::REGULAR, false, false, 10);   // below MIN -> 30
  text.addWord("huge", EpdFontFamily::REGULAR, false, false, 255);  // above MAX -> 250

  const auto result = layout(text, renderer, 800);
  ASSERT_EQ(result.lines.size(), 1u);
  ASSERT_TRUE(result.lines[0]->hasWordSizes());
  EXPECT_EQ(result.lines[0]->getWordSizes()[0], ParsedText::MIN_WORD_SIZE_PCT);
  EXPECT_EQ(result.lines[0]->getWordSizes()[1], ParsedText::MAX_WORD_SIZE_PCT);
}

TEST(WordSizePropagation, UniformLinesNormalizeToEmpty) {
  GfxRenderer renderer;
  ParsedText text(false, false, noIndentStyle());
  text.addWord("all", EpdFontFamily::REGULAR, false, false, 100);
  text.addWord("default", EpdFontFamily::REGULAR);

  const auto result = layout(text, renderer, 400);
  ASSERT_EQ(result.lines.size(), 1u);
  EXPECT_FALSE(result.lines[0]->hasWordSizes());
  EXPECT_EQ(result.lines[0]->maxSizePct(), 100);
}

// ---------------------------------------------------------------------------
// Measurement: an enlarged word takes proportionally more line width
// ---------------------------------------------------------------------------

TEST(WordSizeMeasurement, EnlargedWordForcesEarlierBreak) {
  GfxRenderer renderer;
  // Four 4-glyph words: 4*40 + 3*5 = 175 px -> fits one 175 px line at 100%.
  {
    ParsedText text(false, false, noIndentStyle());
    for (const char* w : {"aaaa", "bbbb", "cccc", "dddd"}) text.addWord(w, EpdFontFamily::REGULAR);
    const auto result = layout(text, renderer, 175);
    EXPECT_EQ(result.lines.size(), 1u);
  }
  // Same words, but one at 200% (80 px instead of 40) no longer fits -> 2 lines.
  {
    ParsedText text(false, false, noIndentStyle());
    text.addWord("aaaa", EpdFontFamily::REGULAR);
    text.addWord("bbbb", EpdFontFamily::REGULAR, false, false, 200);
    text.addWord("cccc", EpdFontFamily::REGULAR);
    text.addWord("dddd", EpdFontFamily::REGULAR);
    const auto result = layout(text, renderer, 175);
    EXPECT_GE(result.lines.size(), 2u);
    // Every emitted line must keep words/sizes vectors in lockstep.
    for (const auto& line : result.lines) {
      if (line->hasWordSizes()) {
        EXPECT_EQ(line->getWordSizes().size(), line->wordCount());
      }
    }
  }
}

TEST(WordSizeMeasurement, ShrunkWordsAllowLaterBreak) {
  GfxRenderer renderer;
  // Five 4-glyph words at 100%: 5*40 + 4*5 = 220 px -> needs 2 lines at 200 px.
  {
    ParsedText text(false, false, noIndentStyle());
    for (const char* w : {"aaaa", "bbbb", "cccc", "dddd", "eeee"}) text.addWord(w, EpdFontFamily::REGULAR);
    const auto result = layout(text, renderer, 200);
    EXPECT_GE(result.lines.size(), 2u);
  }
  // All words at 50% (20 px each): 5*20 + 4*5 = 120 px -> one line.
  {
    ParsedText text(false, false, noIndentStyle());
    for (const char* w : {"aaaa", "bbbb", "cccc", "dddd", "eeee"})
      text.addWord(w, EpdFontFamily::REGULAR, false, false, 50);
    const auto result = layout(text, renderer, 200);
    EXPECT_EQ(result.lines.size(), 1u);
  }
}

// ---------------------------------------------------------------------------
// Word splitting keeps the sizes vector in lockstep
// ---------------------------------------------------------------------------

TEST(WordSizeSplitting, OversizedWordSplitInheritsSize) {
  GfxRenderer renderer;
  ParsedText text(false, /*hyphenationEnabled=*/false, noIndentStyle());
  // 30 glyphs at 50% = 150 px > 100 px viewport -> fallback split must fire.
  text.addWord("abcdefghijklmnopqrstuvwxyzabcd", EpdFontFamily::REGULAR, false, false, 50);

  const auto result = layout(text, renderer, 100);
  ASSERT_GE(result.lines.size(), 2u);
  size_t totalWords = 0;
  for (const auto& line : result.lines) {
    totalWords += line->wordCount();
    ASSERT_TRUE(line->hasWordSizes());
    ASSERT_EQ(line->getWordSizes().size(), line->wordCount());
    for (const uint8_t sz : line->getWordSizes()) {
      EXPECT_EQ(sz, 50);  // every fragment of the split word keeps the original size
    }
  }
  EXPECT_GE(totalWords, 2u);
}

// ---------------------------------------------------------------------------
// Serialization
// ---------------------------------------------------------------------------

TEST(WordSizeSerialization, RoundTripsMixedSizes) {
  TextBlock original({"one", "two", "three"}, {0, 40, 80},
                     {EpdFontFamily::REGULAR, EpdFontFamily::BOLD, EpdFontFamily::ITALIC}, BlockStyle(),
                     {100, 80, 150});

  FsFile file = HalFile::forReadWrite();
  {
    serialization::BufferedFileWriter writer(file);
    ASSERT_TRUE(original.serialize(writer));
    ASSERT_TRUE(writer.flush());
  }
  ASSERT_TRUE(file.seek(0));

  serialization::BufferedFileReader reader(file);
  const auto restored = TextBlock::deserialize(reader);
  ASSERT_NE(restored, nullptr);
  ASSERT_EQ(restored->wordCount(), 3u);
  ASSERT_TRUE(restored->hasWordSizes());
  EXPECT_EQ(restored->getWordSizes(), (std::vector<uint8_t>{100, 80, 150}));
  EXPECT_EQ(std::string(restored->wordText(1)), "two");
}

TEST(WordSizeSerialization, UniformBlockCostsOneFlagByte) {
  TextBlock uniform({"one", "two"}, {0, 40}, {EpdFontFamily::REGULAR, EpdFontFamily::REGULAR}, BlockStyle());
  TextBlock mixed({"one", "two"}, {0, 40}, {EpdFontFamily::REGULAR, EpdFontFamily::REGULAR}, BlockStyle(), {100, 80});

  FsFile uniformFile = HalFile::forReadWrite();
  FsFile mixedFile = HalFile::forReadWrite();
  {
    serialization::BufferedFileWriter writer(uniformFile);
    ASSERT_TRUE(uniform.serialize(writer));
    ASSERT_TRUE(writer.flush());
  }
  {
    serialization::BufferedFileWriter writer(mixedFile);
    ASSERT_TRUE(mixed.serialize(writer));
    ASSERT_TRUE(writer.flush());
  }
  // Mixed pays the flag byte plus one byte per word; uniform only the flag byte.
  EXPECT_EQ(mixedFile.size(), uniformFile.size() + 2);

  ASSERT_TRUE(uniformFile.seek(0));
  serialization::BufferedFileReader uniformReader(uniformFile);
  const auto restored = TextBlock::deserialize(uniformReader);
  ASSERT_NE(restored, nullptr);
  EXPECT_FALSE(restored->hasWordSizes());
}

// The flat arena packs word text, offsets, xpos and styles into one allocation;
// verify every per-word field survives a serialize/deserialize round-trip and
// that wordText() stays NUL-terminated with the right length.
TEST(WordSizeSerialization, ArenaRoundTripPreservesPerWordFields) {
  const std::vector<std::string> words = {"Hello", "wörld", "!", "a"};
  const std::vector<int16_t> xpos = {0, 60, 120, 140};
  const std::vector<EpdFontFamily::Style> styles = {EpdFontFamily::REGULAR, EpdFontFamily::BOLD,
                                                    EpdFontFamily::UNDERLINE, EpdFontFamily::ITALIC};
  TextBlock original(words, xpos, styles, BlockStyle());
  ASSERT_TRUE(original.valid());

  FsFile file = HalFile::forReadWrite();
  {
    serialization::BufferedFileWriter writer(file);
    ASSERT_TRUE(original.serialize(writer));
    ASSERT_TRUE(writer.flush());
  }
  ASSERT_TRUE(file.seek(0));

  serialization::BufferedFileReader reader(file);
  const auto restored = TextBlock::deserialize(reader);
  ASSERT_NE(restored, nullptr);
  ASSERT_EQ(restored->wordCount(), words.size());
  EXPECT_FALSE(restored->hasWordSizes());
  for (uint16_t i = 0; i < words.size(); ++i) {
    EXPECT_EQ(std::string(restored->wordText(i)), words[i]);
    EXPECT_EQ(restored->wordTextLen(i), words[i].size());
    EXPECT_EQ(restored->wordXpos(i), xpos[i]);
    EXPECT_EQ(restored->wordStyle(i), styles[i]);
  }
}

// ---------------------------------------------------------------------------
// Word continuation (issue #206: bionic reading and hyphenation split one word)
// ---------------------------------------------------------------------------

// Bionic reading rewrites "reading" into a bold "rea" plus a plain "ding". The pieces have to
// reach the line marked as one word, or the dictionary overlay selects half of it.
TEST(WordContinuation, BionicHalvesAreMarkedAsOneWord) {
  GfxRenderer renderer;
  ParsedText text(false, false, noIndentStyle(), /*bionicReadingEnabled=*/true);
  text.addWord("reading", EpdFontFamily::REGULAR);
  text.addWord("here", EpdFontFamily::REGULAR);

  const auto result = layout(text, renderer, 400);
  ASSERT_EQ(result.lines.size(), 1u);
  const TextBlock& line = *result.lines[0];
  ASSERT_EQ(line.wordCount(), 4);
  EXPECT_STREQ(line.wordText(0), "read");
  EXPECT_STREQ(line.wordText(1), "ing");
  EXPECT_STREQ(line.wordText(2), "he");
  EXPECT_STREQ(line.wordText(3), "re");
  EXPECT_FALSE(line.wordContinues(0));
  EXPECT_TRUE(line.wordContinues(1));
  EXPECT_FALSE(line.wordContinues(2));
  EXPECT_TRUE(line.wordContinues(3));
  // The bold prefix is what makes the two pieces look like separate words on screen; the flag
  // has to survive alongside it.
  EXPECT_EQ(line.wordStyle(0), EpdFontFamily::BOLD);
  EXPECT_EQ(line.wordStyle(1), EpdFontFamily::REGULAR);
}

// A Greek word is split as a Latin one is, in either spelling.
TEST(WordContinuation, BionicReadingSplitsGreekWords) {
  GfxRenderer renderer;
  ParsedText text(false, false, noIndentStyle(), /*bionicReadingEnabled=*/true);
  text.addWord("διαβάζω", EpdFontFamily::REGULAR);
  text.addWord("ἀνάγνωση", EpdFontFamily::REGULAR);

  const auto result = layout(text, renderer, 400);
  ASSERT_EQ(result.lines.size(), 1u);
  const TextBlock& line = *result.lines[0];
  ASSERT_EQ(line.wordCount(), 4);
  EXPECT_STREQ(line.wordText(0), "διαβ");
  EXPECT_STREQ(line.wordText(1), "άζω");
  EXPECT_STREQ(line.wordText(2), "ἀνάγ");
  EXPECT_STREQ(line.wordText(3), "νωση");
  EXPECT_TRUE(line.wordContinues(1));
  EXPECT_TRUE(line.wordContinues(3));
  EXPECT_EQ(line.wordStyle(0), EpdFontFamily::BOLD);
  EXPECT_EQ(line.wordStyle(1), EpdFontFamily::REGULAR);
}

// Punctuation the parser attaches to a word arrives as its own token with the same flag, so it
// travels with the word instead of becoming a selectable "word" of its own.
TEST(WordContinuation, AttachedPunctuationIsMarkedAsContinuation) {
  GfxRenderer renderer;
  ParsedText text(false, false, noIndentStyle());
  text.addWord("question", EpdFontFamily::REGULAR);
  text.addWord("?", EpdFontFamily::REGULAR, /*underline=*/false, /*attachToPrevious=*/true);

  const auto result = layout(text, renderer, 400);
  ASSERT_EQ(result.lines.size(), 1u);
  EXPECT_FALSE(result.lines[0]->wordContinues(0));
  EXPECT_TRUE(result.lines[0]->wordContinues(1));
}

// A non-breaking space reaches layout as a " " token glued to the words on both sides. In a
// justified line it stretches like a word gap; the glue around it does not. No corpus book has one,
// so the goldens do not pin this.
TEST(WordContinuation, JustifiedNonBreakingSpaceStretchesLikeAWordGap) {
  GfxRenderer renderer;
  BlockStyle style = noIndentStyle();
  style.alignment = CssTextAlign::Justify;
  ParsedText text(false, false, style);
  text.addWord("aaaa", EpdFontFamily::REGULAR);
  text.addWord("bbbb", EpdFontFamily::REGULAR);
  text.addWord(" ", EpdFontFamily::REGULAR, /*underline=*/false, /*attachToPrevious=*/true);
  text.addWord("cccc", EpdFontFamily::REGULAR, /*underline=*/false, /*attachToPrevious=*/true);
  text.addWord("dddd", EpdFontFamily::REGULAR);
  text.addWord("eeee", EpdFontFamily::REGULAR);

  // aaaa bbbb_cccc dddd is 175 px wide (the space token measures as a space); eeee would need 45
  // more, so the first line is justified.
  const auto result = layout(text, renderer, 200);
  ASSERT_EQ(result.lines.size(), 2u);
  const TextBlock& line = *result.lines[0];
  ASSERT_EQ(line.wordCount(), 5);
  constexpr int kWord = 4 * GfxRenderer::GLYPH_W;
  const int wordGapStretch = line.wordXpos(1) - line.wordXpos(0) - kWord - GfxRenderer::SPACE_W;
  EXPECT_GT(wordGapStretch, 0);
  EXPECT_EQ(line.wordXpos(2) - line.wordXpos(1), kWord);  // bbbb is glued to the space
  EXPECT_EQ(line.wordXpos(3) - line.wordXpos(2) - GfxRenderer::SPACE_W, wordGapStretch);
  EXPECT_EQ(line.wordXpos(4) - line.wordXpos(3) - kWord - GfxRenderer::SPACE_W, wordGapStretch);
}

// "bbbb&nbsp; cccc" (how Word writes a double space): the parser glues the " " token to bbbb, but the
// whitespace after it ends the glue, so cccc comes after a real word gap. The " " has no glued word
// behind it and takes no stretch of its own, so the line must not hold a share back for it.
TEST(WordContinuation, JustifiedSpaceBeforeAWordGapLeavesTheLineFlush) {
  GfxRenderer renderer;
  BlockStyle style = noIndentStyle();
  style.alignment = CssTextAlign::Justify;
  ParsedText text(false, false, style);
  text.addWord("aaaa", EpdFontFamily::REGULAR);
  text.addWord("bbbb", EpdFontFamily::REGULAR);
  text.addWord(" ", EpdFontFamily::REGULAR, /*underline=*/false, /*attachToPrevious=*/true);
  text.addWord("cccc", EpdFontFamily::REGULAR);
  text.addWord("dddd", EpdFontFamily::REGULAR);
  text.addWord("eeee", EpdFontFamily::REGULAR);

  // aaaa bbbb_ cccc dddd is 180 px wide, eeee would need 45 more: the three word gaps share 21 px.
  constexpr int kWidth = 201;
  const auto result = layout(text, renderer, kWidth);
  ASSERT_EQ(result.lines.size(), 2u);
  const TextBlock& line = *result.lines[0];
  ASSERT_EQ(line.wordCount(), 5);
  constexpr int kWord = 4 * GfxRenderer::GLYPH_W;
  EXPECT_EQ(line.wordXpos(4) + kWord, kWidth);
}

// The same " " where the line breaks after it: nothing follows it on the line, so nothing stretches there.
TEST(WordContinuation, JustifiedSpaceEndingALineTakesNoShare) {
  GfxRenderer renderer;
  BlockStyle style = noIndentStyle();
  style.alignment = CssTextAlign::Justify;
  ParsedText text(false, false, style);
  text.addWord("aaaa", EpdFontFamily::REGULAR);
  text.addWord("bbbb", EpdFontFamily::REGULAR);
  text.addWord(" ", EpdFontFamily::REGULAR, /*underline=*/false, /*attachToPrevious=*/true);
  text.addWord("cccccccccc", EpdFontFamily::REGULAR);

  // aaaa bbbb_ is 90 px wide and the last word does not fit beside it: the one word gap takes all 11 px.
  const auto result = layout(text, renderer, 101);
  ASSERT_EQ(result.lines.size(), 2u);
  const TextBlock& line = *result.lines[0];
  ASSERT_EQ(line.wordCount(), 3);
  constexpr int kWord = 4 * GfxRenderer::GLYPH_W;
  EXPECT_EQ(line.wordXpos(1), kWord + GfxRenderer::SPACE_W + 11);
}

// A line of a bidi paragraph is placed piece by piece, and has the same rule: a " " piece at the end of the line
// stretches nothing, so the word gaps share all of what the line lacks. Here it ends the line on the right.
TEST(WordContinuation, JustifiedBidiLineGivesNoShareToASpaceAtItsRightEnd) {
  GfxRenderer renderer;
  BlockStyle style = noIndentStyle();
  style.alignment = CssTextAlign::Justify;
  ParsedText text(false, false, style);
  text.addWord("aaaa", EpdFontFamily::REGULAR);
  text.addWord("\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D", EpdFontFamily::REGULAR);  // a Hebrew word: the paragraph needs bidi
  text.addWord("bbbb", EpdFontFamily::REGULAR);
  text.addWord(" ", EpdFontFamily::REGULAR, /*underline=*/false, /*attachToPrevious=*/true);
  text.addWord("cccccccccccc", EpdFontFamily::REGULAR);

  // aaaa, the Hebrew word, bbbb_ is 135 px wide: the two word gaps share 16 px.
  const auto result = layout(text, renderer, 151);
  ASSERT_EQ(result.lines.size(), 2u);
  const TextBlock& line = *result.lines[0];
  ASSERT_EQ(line.wordCount(), 4);
  constexpr int kWord = 4 * GfxRenderer::GLYPH_W;
  EXPECT_EQ(line.wordXpos(1), kWord + GfxRenderer::SPACE_W + 8);
  EXPECT_EQ(line.wordXpos(2), 2 * kWord + 2 * (GfxRenderer::SPACE_W + 8));
}

// In a right-to-left paragraph the " " that ends the line stands at its left end, the first piece placed.
TEST(WordContinuation, JustifiedBidiLineGivesNoShareToASpaceAtItsLeftEnd) {
  GfxRenderer renderer;
  BlockStyle style = noIndentStyle();
  style.alignment = CssTextAlign::Justify;
  style.direction = CssDirection::Rtl;
  ParsedText text(false, false, style);
  text.addWord("\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D", EpdFontFamily::REGULAR);
  text.addWord("\xD7\xA2\xD7\x95\xD7\x9C\xD7\x9D", EpdFontFamily::REGULAR);
  text.addWord(" ", EpdFontFamily::REGULAR, /*underline=*/false, /*attachToPrevious=*/true);
  text.addWord("\xD7\x90\xD7\x91\xD7\x92\xD7\x93\xD7\x94\xD7\x95\xD7\x96\xD7\x97\xD7\x98\xD7\x99",
               EpdFontFamily::REGULAR);

  // The two words and the space are 90 px wide: the one word gap takes all 11 px, and the line starts at the left edge.
  const auto result = layout(text, renderer, 101);
  ASSERT_EQ(result.lines.size(), 2u);
  const TextBlock& line = *result.lines[0];
  ASSERT_EQ(line.wordCount(), 3);
  EXPECT_EQ(line.wordXpos(0), 0);                     // the space
  EXPECT_EQ(line.wordXpos(1), GfxRenderer::SPACE_W);  // the second word, right after it
}

// At a page bottom the parser refuses a line that ends hyphenated; layout re-lays that line without
// hyphenation (computeSingleLineBreakNoHyphen) and the rest with it (computeHyphenatedLineBreaksFromIndex).
// Both must back up over glued tokens instead of breaking before them. The goldens run the retry
// but never end a retried line at a glued token, so they do not pin this.
TEST(WordContinuation, PageBottomRetryKeepsGluedGroupsWhole) {
  GfxRenderer renderer;
  ParsedText text(false, /*hyphenationEnabled=*/true, noIndentStyle());
  text.addWord("aaaa", EpdFontFamily::REGULAR);
  text.addWord("bb", EpdFontFamily::REGULAR);
  text.addWord(" ", EpdFontFamily::REGULAR, /*underline=*/false, /*attachToPrevious=*/true);  // a no-break space
  // An underscore: the hyphenator breaks there, and a dash would be a token boundary rather than a hyphenation.
  text.addWord("cc_dddddd", EpdFontFamily::REGULAR, /*underline=*/false, /*attachToPrevious=*/true);
  text.addWord("eeeeeee", EpdFontFamily::REGULAR);
  text.addWord("ff", EpdFontFamily::REGULAR);
  text.addWord("?", EpdFontFamily::REGULAR, /*underline=*/false, /*attachToPrevious=*/true);

  std::vector<std::vector<std::string>> lines;
  bool retried = false;
  text.layoutAndExtractLines(
      renderer, kFontId, 100,
      [&](std::unique_ptr<TextBlock> line, const bool endsHyphenated, const bool suppressRetry) {
        if (endsHyphenated && !suppressRetry && !retried) {  // what the parser does at a page bottom
          retried = true;
          return ParsedText::LineProcessResult::RetryWithoutHyphenation;
        }
        std::vector<std::string> words;
        for (uint16_t i = 0; i < line->wordCount(); i++) words.emplace_back(line->wordText(i));
        lines.push_back(std::move(words));
        return ParsedText::LineProcessResult::Accepted;
      },
      /*includeLastLine=*/true);

  ASSERT_TRUE(retried);
  ASSERT_GE(lines.size(), 2u);
  EXPECT_EQ(lines[0], (std::vector<std::string>{"aaaa"}));      // the retried line backs up over "bb cc_dddddd"
  for (const auto& line : lines) EXPECT_NE(line.front(), "?");  // the resumed breaker backs up over "ff?"
}

// Hyphenation splits the word ACROSS lines, so the halves land in different blocks and no flag
// can join them. What survives is the shape the overlay keys on: the first line ends on the
// inserted hyphen and the next starts with the rest of the word.
TEST(WordContinuation, HyphenationLeavesTheHyphenOnTheFirstLine) {
  GfxRenderer renderer;
  ParsedText text(false, /*hyphenationEnabled=*/true, noIndentStyle());
  text.addWord("Quadratkilometer", EpdFontFamily::REGULAR);

  // Narrow enough that the single word cannot fit, so the breaker has to split it.
  const auto result = layout(text, renderer, 120);
  ASSERT_GE(result.lines.size(), 2u);
  const TextBlock& first = *result.lines[0];
  const std::string prefix = first.wordText(first.wordCount() - 1);
  ASSERT_FALSE(prefix.empty());
  EXPECT_EQ(prefix.back(), '-');
  EXPECT_FALSE(result.lines[1]->wordContinues(0));  // a new line always starts a new run
  const std::string suffix = result.lines[1]->wordText(0);
  ASSERT_FALSE(suffix.empty());
  // Dropping the inserted hyphen and joining is what reconstructs the word.
  EXPECT_EQ(prefix.substr(0, prefix.size() - 1) + suffix, "Quadratkilometer");
}

// The continuation flag shares the style byte with EpdFontFamily::Style, and the arena is
// written to the section cache verbatim, so the flag has to come back off disk intact.
TEST(WordSizeSerialization, ContinuationFlagRoundTrips) {
  const std::vector<std::string> words = {"rea", "ding", "next"};
  const std::vector<EpdFontFamily::Style> styles = {EpdFontFamily::BOLD, EpdFontFamily::REGULAR, EpdFontFamily::ITALIC};
  TextBlock original(words, {0, 30, 80}, styles, BlockStyle(), {}, {false, true, false});
  ASSERT_TRUE(original.valid());

  FsFile file = HalFile::forReadWrite();
  {
    serialization::BufferedFileWriter writer(file);
    ASSERT_TRUE(original.serialize(writer));
    ASSERT_TRUE(writer.flush());
  }
  ASSERT_TRUE(file.seek(0));

  serialization::BufferedFileReader reader(file);
  const auto restored = TextBlock::deserialize(reader);
  ASSERT_NE(restored, nullptr);
  ASSERT_EQ(restored->wordCount(), words.size());
  EXPECT_FALSE(restored->wordContinues(0));
  EXPECT_TRUE(restored->wordContinues(1));
  EXPECT_FALSE(restored->wordContinues(2));
  for (uint16_t i = 0; i < words.size(); ++i) EXPECT_EQ(restored->wordStyle(i), styles[i]);
}

// An empty word ("") is stored as a bare NUL; the offset table must still be
// strictly increasing and validation must accept it.
TEST(WordSizeSerialization, EmptyStringWordRoundTrips) {
  TextBlock original({"", "x", ""}, {0, 10, 20},
                     {EpdFontFamily::REGULAR, EpdFontFamily::REGULAR, EpdFontFamily::REGULAR}, BlockStyle());
  ASSERT_TRUE(original.valid());

  FsFile file = HalFile::forReadWrite();
  {
    serialization::BufferedFileWriter writer(file);
    ASSERT_TRUE(original.serialize(writer));
    ASSERT_TRUE(writer.flush());
  }
  ASSERT_TRUE(file.seek(0));

  serialization::BufferedFileReader reader(file);
  const auto restored = TextBlock::deserialize(reader);
  ASSERT_NE(restored, nullptr);
  ASSERT_EQ(restored->wordCount(), 3u);
  EXPECT_EQ(std::string(restored->wordText(0)), "");
  EXPECT_EQ(restored->wordTextLen(0), 0u);
  EXPECT_EQ(std::string(restored->wordText(1)), "x");
  EXPECT_EQ(std::string(restored->wordText(2)), "");
}

// A zero-word block carries no arena; it must round-trip as a valid empty block.
TEST(WordSizeSerialization, EmptyBlockRoundTrips) {
  TextBlock original({}, {}, {}, BlockStyle());
  ASSERT_TRUE(original.valid());
  EXPECT_TRUE(original.isEmpty());

  FsFile file = HalFile::forReadWrite();
  {
    serialization::BufferedFileWriter writer(file);
    ASSERT_TRUE(original.serialize(writer));
    ASSERT_TRUE(writer.flush());
  }
  ASSERT_TRUE(file.seek(0));

  serialization::BufferedFileReader reader(file);
  const auto restored = TextBlock::deserialize(reader);
  ASSERT_NE(restored, nullptr);
  EXPECT_EQ(restored->wordCount(), 0u);
  EXPECT_TRUE(restored->isEmpty());
}

// ---------------------------------------------------------------------------
// FontSizeLadder: snapping an effective block size to real sibling fonts
// ---------------------------------------------------------------------------

namespace {
// A size `pct` percent of the body's, as the parser hands one to the ladder; and a scale as a number, to compare.
TextScale pct(const int64_t percent, const int64_t per = 1) { return TextScale::ratio(percent, 100 * per); }
float value(const TextScale s) { return static_cast<float>(s.raw()) / TextScale::kOne; }

// Serif body at 14 pt: rungs 10/12/14/16/18 pt as percent of the body.
FontSizeLadder serif14Ladder() {
  FontSizeLadder ladder;
  ladder.addRung(101, 71);   // 10 pt
  ladder.addRung(102, 85);   // 12 pt
  ladder.addRung(103, 100);  // 14 pt (body)
  ladder.addRung(104, 114);  // 16 pt
  ladder.addRung(105, 128);  // 18 pt
  return ladder;
}
}  // namespace

TEST(FontSizeLadderTest, EmptyLadderKeepsScaleFallback) {
  const FontSizeLadder empty;
  const auto r = empty.resolve(pct(160));
  EXPECT_EQ(r.fontId, 0);
  EXPECT_NEAR(value(r.residual), 1.6f, 1e-5f);
}

TEST(FontSizeLadderTest, SnapsToNearestRungWithResidual) {
  const auto ladder = serif14Ladder();
  // h1 default 160% → nearest rung is 18 pt (128%), residual 160/128.
  const auto h1 = ladder.resolve(pct(160));
  EXPECT_EQ(h1.fontId, 105);
  EXPECT_NEAR(value(h1.residual), 160.0f / 128.0f, 1e-5f);
  // 80% (footnote) → nearest rung is 12 pt (85%), residual < 1.
  const auto small = ladder.resolve(pct(80));
  EXPECT_EQ(small.fontId, 102);
  EXPECT_NEAR(value(small.residual), 80.0f / 85.0f, 1e-5f);
  // Exact rung hit → residual 1.0.
  const auto exact = ladder.resolve(pct(114));
  EXPECT_EQ(exact.fontId, 104);
  EXPECT_NEAR(value(exact.residual), 1.0f, 1e-5f);
}

TEST(FontSizeLadderTest, NearBodySizesStayOnBodyFont) {
  const auto ladder = serif14Ladder();
  // 105% is nearest the 100% body rung → fontId 0, pure scale (legacy path).
  const auto near = ladder.resolve(pct(105));
  EXPECT_EQ(near.fontId, 0);
  EXPECT_NEAR(value(near.residual), 1.05f, 1e-5f);
}

TEST(FontSizeLadderTest, ResidualDeadZoneSnapsToNativeGlyphs) {
  const auto ladder = serif14Ladder();
  // 87% → 12 pt rung (85%), residual 1.024 — inside the 3% zone → native 12 pt.
  const auto near12 = ladder.resolve(pct(87));
  EXPECT_EQ(near12.fontId, 102);
  EXPECT_NEAR(value(near12.residual), 1.0f, 1e-5f);
  // 98% → body rung, residual 0.98 — snaps to plain unscaled body text.
  const auto nearBody = ladder.resolve(pct(98));
  EXPECT_EQ(nearBody.fontId, 0);
  EXPECT_NEAR(value(nearBody.residual), 1.0f, 1e-5f);
  // 80% → 12 pt rung, residual 0.941 — OUTSIDE the zone, stays scaled.
  const auto scaled = ladder.resolve(pct(80));
  EXPECT_EQ(scaled.fontId, 102);
  EXPECT_NEAR(value(scaled.residual), 80.0f / 85.0f, 1e-5f);
  // Empty ladder (SD fonts): the zone applies to the pure-scale residual too.
  const FontSizeLadder empty;
  EXPECT_NEAR(value(empty.resolve(pct(102)).residual), 1.0f, 1e-5f);
  EXPECT_NEAR(value(empty.resolve(pct(95)).residual), 0.95f, 1e-5f);
}

// A TTF family: every size its own face, at whole pixels per em.
namespace {
constexpr int32_t kNativeBase = 0x12345600;
constexpr uint32_t kBody14pt = (14 * 64 * 150 + 36) / 72;  // 29.17 px per em, 26.6

FontSizeLadder nativeLadder() {
  FontSizeLadder ladder;
  ladder.setNative(kNativeBase, kBody14pt, 10, 120);
  return ladder;
}
}  // namespace

TEST(FontSizeLadderTest, ANativeLadderGivesEachSizeItsOwnWholePixelFace) {
  const auto ladder = nativeLadder();
  // h1 160%: 46.7 px, drawn at 47 px; the 0.7% left over is inside the dead zone.
  const auto h1 = ladder.resolve(pct(160));
  EXPECT_EQ(kNativeBase | 47, h1.fontId);
  EXPECT_NEAR(1.0f, value(h1.residual), 1e-5f);
  const auto h2 = ladder.resolve(pct(140));
  EXPECT_EQ(kNativeBase | 41, h2.fontId);
  EXPECT_NEAR(1.0f, value(h2.residual), 1e-5f);
  // A footnote at 80%: 23.3 px at 23 px.
  const auto small = ladder.resolve(pct(80));
  EXPECT_EQ(kNativeBase | 23, small.fontId);
  EXPECT_NEAR(1.0f, value(small.residual), 1e-5f);
}

TEST(FontSizeLadderTest, ANativeLadderKeepsTheBodyFaceNearTheBodySize) {
  const auto ladder = nativeLadder();
  for (const TextScale size : {pct(975, 10), pct(100), pct(1025, 10)}) {
    const auto r = ladder.resolve(size);
    EXPECT_EQ(0, r.fontId) << size.raw();
    EXPECT_TRUE(r.residual.isOne()) << size.raw();
  }
  // 96%: 28.0 px is a face of its own, not the body's 29.17.
  EXPECT_EQ(kNativeBase | 28, ladder.resolve(pct(96)).fontId);
}

TEST(FontSizeLadderTest, ANativeLadderScalesTheLargestFaceBeyondIt) {
  const auto ladder = nativeLadder();
  // A 5x drop cap: 145.8 px, the 120 px face scaled by the rest.
  const auto cap = ladder.resolve(pct(500));
  EXPECT_EQ(kNativeBase | 120, cap.fontId);
  EXPECT_NEAR(145.83f / 120.0f, value(cap.residual), 0.001f);
  // Tiny text: the smallest face, scaled down.
  const auto tiny = ladder.resolve(pct(30));
  EXPECT_EQ(kNativeBase | 10, tiny.fontId);
  EXPECT_NEAR(8.75f / 10.0f, value(tiny.residual), 0.001f);
}

TEST(FontSizeLadderTest, ANativeLadderClampsAbsurdSizesBeforeConvertingThem) {
  // A book's CSS can ask for any size (font-size: 1e12%): the scale saturates, and the largest face serves, scaled.
  const auto ladder = nativeLadder();
  EXPECT_EQ(kNativeBase | 120, ladder.resolve(pct(1000000000000)).fontId);
  EXPECT_EQ(kNativeBase | 120, ladder.resolve(TextScale::fromRaw(UINT32_MAX)).fontId);
  EXPECT_EQ(kNativeBase | 10, ladder.resolve(TextScale::fromRaw(1)).fontId);
}

TEST(FontSizeLadderTest, AnIncompleteNativeLadderIsIgnored) {
  FontSizeLadder ladder;
  ladder.setNative(0, kBody14pt, 10, 120);
  ladder.setNative(kNativeBase, 0, 10, 120);
  ladder.setNative(kNativeBase, kBody14pt, 20, 10);
  EXPECT_FALSE(ladder.native());
  EXPECT_NEAR(1.6f, value(ladder.resolve(pct(160)).residual), 1e-5f);  // the scale fallback
}

// scaleOf undoes resolve: the chosen font's size times the residual is the size asked for, which
// is how the chapter parser puts a body-relative (rem) span into an already resolved block.
TEST(FontSizeLadderTest, ScaleOfTimesResidualIsTheResolvedSize) {
  for (const auto& ladder : {serif14Ladder(), nativeLadder(), FontSizeLadder{}}) {
    for (const int percent : {60, 80, 100, 114, 160, 240}) {
      const auto r = ladder.resolve(pct(percent));
      const float size = value(ladder.scaleOf(r.fontId) * r.residual);
      // Within the residual dead zone: resolve snaps a residual that close to 1.0.
      EXPECT_NEAR(percent / 100.0f, size, percent / 100.0f * FontSizeLadder::kResidualDeadZonePct / 100.0f) << percent;
    }
  }
  EXPECT_TRUE(serif14Ladder().scaleOf(0).isOne());
  EXPECT_TRUE(serif14Ladder().scaleOf(12345).isOne());  // not a font of the ladder
}

// ---------------------------------------------------------------------------
// ParsedText::foldUniformWordSizes — whole-paragraph spans join the block channel
// ---------------------------------------------------------------------------

TEST(WordSizeFolding, UniformNonDefaultFoldsIntoBlockMultiplier) {
  ParsedText text(false, false, noIndentStyle());
  for (const char* w : {"all", "words", "small"}) text.addWord(w, EpdFontFamily::REGULAR, false, false, 70);

  ASSERT_TRUE(text.foldUniformWordSizes());
  EXPECT_EQ(text.getBlockStyle().fontSizeMultiplier, TextScale::percent(70));

  // Per-word sizes were reset to 100 — the emitted line normalizes to the empty
  // (zero-cost) vector, and measurement now runs off the block multiplier.
  GfxRenderer renderer;
  const auto result = layout(text, renderer, 400);
  ASSERT_EQ(result.lines.size(), 1u);
  EXPECT_FALSE(result.lines[0]->hasWordSizes());
  EXPECT_EQ(result.lines[0]->getRenderStyle().fontSizeMultiplier, TextScale::percent(70));
}

TEST(WordSizeFolding, MixedOrDefaultSizesDoNotFold) {
  ParsedText mixed(false, false, noIndentStyle());
  mixed.addWord("normal", EpdFontFamily::REGULAR);
  mixed.addWord("small", EpdFontFamily::REGULAR, false, false, 70);
  EXPECT_FALSE(mixed.foldUniformWordSizes());
  EXPECT_TRUE(mixed.getBlockStyle().fontSizeMultiplier.isOne());

  ParsedText uniform100(false, false, noIndentStyle());
  uniform100.addWord("plain", EpdFontFamily::REGULAR);
  EXPECT_FALSE(uniform100.foldUniformWordSizes());
}

TEST(WordSizeFolding, FoldComposesWithExistingBlockMultiplier) {
  BlockStyle bs = noIndentStyle();
  bs.fontSizeMultiplier = TextScale::percent(140);  // e.g. an h2 whose text sits in a 50% span
  ParsedText text(false, false, bs);
  text.addWord("word", EpdFontFamily::REGULAR, false, false, 50);

  ASSERT_TRUE(text.foldUniformWordSizes());
  EXPECT_EQ(text.getBlockStyle().fontSizeMultiplier, TextScale::percent(70));
}

// ---------------------------------------------------------------------------
// Render: baseline alignment of mixed-size words
// ---------------------------------------------------------------------------

TEST(WordSizeRender, MixedSizesBaselineAlign) {
  GfxRenderer renderer;
  // 200% word (ascender 32) next to 100% word (ascender 16): the smaller word's
  // glyph top must shift DOWN by the ascender difference so baselines meet.
  TextBlock line({"BIG", "small"}, {0, 70}, {EpdFontFamily::REGULAR, EpdFontFamily::REGULAR}, BlockStyle(), {200, 100});
  line.render(renderer, kFontId, 0, 100);

  ASSERT_EQ(renderer.drawCalls.size(), 2u);
  const auto& big = renderer.drawCalls[0];
  const auto& small = renderer.drawCalls[1];
  EXPECT_EQ(big.scale, TextScale::ratio(2, 1));
  EXPECT_TRUE(small.scale.isOne());
  EXPECT_EQ(big.y, 100);                                                          // tallest word sits at line top
  EXPECT_EQ(small.y, 100 + (2 * GfxRenderer::ASCENDER - GfxRenderer::ASCENDER));  // shifted to shared baseline
}

TEST(WordSizeRender, UniformLineRendersAtLineTop) {
  GfxRenderer renderer;
  TextBlock line({"a", "b"}, {0, 15}, {EpdFontFamily::REGULAR, EpdFontFamily::REGULAR}, BlockStyle());
  line.render(renderer, kFontId, 0, 50);

  ASSERT_EQ(renderer.drawCalls.size(), 2u);
  EXPECT_EQ(renderer.drawCalls[0].y, 50);
  EXPECT_EQ(renderer.drawCalls[1].y, 50);
  EXPECT_TRUE(renderer.drawCalls[0].scale.isOne());
}

// ---------------------------------------------------------------------------
// Interaction with the block-level multiplier (headings, block font-size)
// ---------------------------------------------------------------------------

// Sup/sub words carry an explicit size (parser default 50%) and the SUP/SUB bits shift
// the baseline relative to the BLOCK ascender. With ASCENDER=16: a 50% sup word on a
// 100% line baseline-aligns (+8) then raises by 16*2/5=6 → net +2 from line top. Its
// baseline lands at wordY + 16*0.5 = lineTop + 10, i.e. 6 px above the line baseline —
// exactly where the old hardwired-50% drawText path put it.
TEST(WordSizeRender, SupSubBaselineMatchesLegacyPositions) {
  GfxRenderer renderer;
  const auto sup = static_cast<EpdFontFamily::Style>(EpdFontFamily::REGULAR | EpdFontFamily::SUP);
  const auto sub = static_cast<EpdFontFamily::Style>(EpdFontFamily::REGULAR | EpdFontFamily::SUB);
  TextBlock line({"ref", "42", "x"}, {0, 40, 60}, {EpdFontFamily::REGULAR, sup, sub}, BlockStyle(), {100, 50, 50});
  line.render(renderer, kFontId, 0, 100);

  ASSERT_EQ(renderer.drawCalls.size(), 3u);
  EXPECT_EQ(renderer.drawCalls[0].y, 100);  // full-size word at line top
  EXPECT_EQ(renderer.drawCalls[1].scale, TextScale::percent(50));
  EXPECT_EQ(renderer.drawCalls[1].y, 100 + 8 - (16 * 2 / 5));  // baseline-align +8, SUP raise -6
  EXPECT_EQ(renderer.drawCalls[2].scale, TextScale::percent(50));
  EXPECT_EQ(renderer.drawCalls[2].y, 100 + 8 + (16 / 4));  // baseline-align +8, SUB lower +4
}

TEST(WordSizeRender, BlockMultiplierComposesWithWordSize) {
  GfxRenderer renderer;
  BlockStyle heading;
  heading.fontSizeMultiplier = TextScale::ratio(3, 2);
  TextBlock line({"word", "small"}, {0, 60}, {EpdFontFamily::REGULAR, EpdFontFamily::REGULAR}, heading, {100, 50});
  line.render(renderer, kFontId, 0, 0);

  ASSERT_EQ(renderer.drawCalls.size(), 2u);
  EXPECT_EQ(renderer.drawCalls[0].scale, TextScale::ratio(3, 2));  // block multiplier alone
  EXPECT_EQ(renderer.drawCalls[1].scale, TextScale::ratio(3, 4));  // 1.5 x 50%
}

// ---------------------------------------------------------------------------
// Guide dots (render-time reading aid; idea from CrossInk)
// ---------------------------------------------------------------------------

// setGuideDots is a process-wide render option: always reset it so a failing
// test can't leak the enabled state into unrelated render tests.
class GuideDotsRender : public ::testing::Test {
 protected:
  void SetUp() override { TextBlock::setGuideDots(true); }
  void TearDown() override { TextBlock::setGuideDots(false); }
};

TEST_F(GuideDotsRender, DotCenteredInEachGapOnlyBetweenWords) {
  GfxRenderer renderer;
  // Fixed-width metrics: "aa"/"bb"/"cc" are 20 px wide, laid out with 5 px gaps.
  TextBlock line({"aa", "bb", "cc"}, {0, 25, 50},
                 {EpdFontFamily::REGULAR, EpdFontFamily::REGULAR, EpdFontFamily::REGULAR}, noIndentStyle());
  line.render(renderer, kFontId, 0, 100);

  // 3 words -> exactly 2 dots: none before the first word, none after the last.
  ASSERT_EQ(renderer.fillRectCalls.size(), 2u);
  // ASCENDER=16 -> dotSize 2. Gap [20,25): centered dot at 20 + (5-2)/2 = 21.
  EXPECT_EQ(renderer.fillRectCalls[0].x, 21);
  EXPECT_EQ(renderer.fillRectCalls[1].x, 46);
  // A third of the ascender above the baseline: 100 + 16 - 16/3 - 2/2 = 110.
  EXPECT_EQ(renderer.fillRectCalls[0].y, 110);
  EXPECT_EQ(renderer.fillRectCalls[0].w, 2);
  EXPECT_EQ(renderer.fillRectCalls[0].h, 2);
  EXPECT_TRUE(renderer.fillRectCalls[0].state);
}

TEST_F(GuideDotsRender, DisabledDrawsNoDots) {
  TextBlock::setGuideDots(false);
  GfxRenderer renderer;
  TextBlock line({"aa", "bb"}, {0, 25}, {EpdFontFamily::REGULAR, EpdFontFamily::REGULAR}, noIndentStyle());
  line.render(renderer, kFontId, 0, 100);

  EXPECT_EQ(renderer.fillRectCalls.size(), 0u);
  EXPECT_EQ(renderer.drawCalls.size(), 2u);  // words still render
}

TEST_F(GuideDotsRender, CrampedGapGetsNoDot) {
  GfxRenderer renderer;
  // Adjacent styled runs of one word: "a" ends at x=10 and "b" starts there,
  // so there is no empty space to mark.
  const auto bold = static_cast<EpdFontFamily::Style>(EpdFontFamily::BOLD);
  TextBlock line({"a", "b"}, {0, 10}, {bold, EpdFontFamily::REGULAR}, noIndentStyle());
  line.render(renderer, kFontId, 0, 100);

  EXPECT_EQ(renderer.fillRectCalls.size(), 0u);
}

TEST_F(GuideDotsRender, SingleWordLineGetsNoDot) {
  GfxRenderer renderer;
  TextBlock line({"alone"}, {0}, {EpdFontFamily::REGULAR}, noIndentStyle());
  line.render(renderer, kFontId, 0, 100);

  EXPECT_EQ(renderer.fillRectCalls.size(), 0u);
}

// The split search measures a kind of prefix (with an inserted hyphen, or without) only until one is too wide, since a
// longer prefix of that kind is no narrower. What it chooses is unchanged: at every column, the first line ends with
// the widest candidate of either kind that fits, a tie going to the shorter, as measuring every candidate chose.
TEST(HyphenationSearch, TheWidestFittingPrefixIsChosenAtEveryColumn) {
  GfxRenderer renderer;
  Hyphenator::setPreferredLanguage("de");
  for (const std::string word : {"Quadratkilometerstand", "Kilometer_Quadratwurzelrechnung"}) {
    const std::vector<Hyphenator::BreakInfo> breaks = Hyphenator::breakOffsets(word, /*includeFallback=*/true);
    ASSERT_GE(breaks.size(), 3u) << word;
    for (int column = 30; column < static_cast<int>(word.size()) * GfxRenderer::GLYPH_W; column += 5) {
      // The oracle: every candidate measured, as the shim measures (each code point a glyph, the hyphen one more).
      int bestWidth = -1;
      size_t bestOffset = 0;
      bool bestHyphen = false;
      for (const auto& info : breaks) {
        if (info.byteOffset == 0 || info.byteOffset >= word.size()) continue;
        const int width =
            static_cast<int>(info.byteOffset + (info.requiresInsertedHyphen ? 1 : 0)) * GfxRenderer::GLYPH_W;
        if (width <= column && width > bestWidth) {
          bestWidth = width;
          bestOffset = info.byteOffset;
          bestHyphen = info.requiresInsertedHyphen;
        }
      }
      ParsedText text(false, /*hyphenationEnabled=*/true, noIndentStyle());
      text.addWord(word, EpdFontFamily::REGULAR);
      const auto result = layout(text, renderer, static_cast<uint16_t>(column));
      ASSERT_FALSE(result.lines.empty()) << word << " at " << column;
      const std::string first = result.lines[0]->wordText(0);
      if (bestWidth < 0) {
        EXPECT_EQ(word.substr(0, first.size()), first) << word << " at " << column;  // not split at a candidate
        continue;
      }
      EXPECT_EQ(word.substr(0, bestOffset) + (bestHyphen ? "-" : ""), first) << word << " at " << column;
    }
  }
  Hyphenator::setPreferredLanguage("");
}

TEST(TextBlockUnderline, SupAndSubFollowShiftedBaselineAndScaleThickness) {
  GfxRenderer renderer;
  const auto regularUl = static_cast<EpdFontFamily::Style>(EpdFontFamily::UNDERLINE);
  const auto supUl = static_cast<EpdFontFamily::Style>(EpdFontFamily::SUP | EpdFontFamily::UNDERLINE);
  const auto subUl = static_cast<EpdFontFamily::Style>(EpdFontFamily::SUB | EpdFontFamily::UNDERLINE);
  TextBlock line({"base", "sup", "sub", "bigsup"}, {0, 50, 90, 130}, {regularUl, supUl, subUl, supUl}, noIndentStyle(),
                 {100, 50, 50, 80});
  line.render(renderer, kFontId, 0, 100);

  ASSERT_EQ(renderer.drawLineCalls.size(), 4u);
  const int blockAscender = renderer.getFontAscenderSize(kFontId);
  const int baseline = 100 + blockAscender;

  // Normal word: baseline + 3, thickness 2.
  EXPECT_EQ(renderer.drawLineCalls[0].y1, baseline + 3);
  EXPECT_EQ(renderer.drawLineCalls[0].width, 2);

  // 50% SUP: raised baseline + 2, thickness 1.
  EXPECT_EQ(renderer.drawLineCalls[1].y1, baseline - blockAscender * 2 / 5 + 2);
  EXPECT_LT(renderer.drawLineCalls[1].y1, renderer.drawLineCalls[0].y1);
  EXPECT_EQ(renderer.drawLineCalls[1].width, 1);

  // 50% SUB: lowered baseline + 2, thickness 1.
  EXPECT_EQ(renderer.drawLineCalls[2].y1, baseline + blockAscender / 4 + 2);
  EXPECT_GT(renderer.drawLineCalls[2].y1, renderer.drawLineCalls[0].y1);
  EXPECT_EQ(renderer.drawLineCalls[2].width, 1);

  // 80% SUP (>= 75%): raised baseline + 2, thickness 2.
  EXPECT_EQ(renderer.drawLineCalls[3].y1, baseline - blockAscender * 2 / 5 + 2);
  EXPECT_EQ(renderer.drawLineCalls[3].width, 2);
}
