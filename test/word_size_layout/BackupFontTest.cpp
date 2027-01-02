// BackupFontTest.cpp
//
// The characters a word's font lacks, drawn in a backup font (BackupFont, ParsedText::setBackupFont, discussion #1248),
// on the real ParsedText against the fixed-width renderer shim, whose WIDE_FONT stands for the backup and whose `lacks`
// says which font has what.

#include <gtest/gtest.h>

#include <initializer_list>
#include <memory>
#include <string>
#include <vector>

#include "Epub/BackupFont.h"
#include "Epub/ParsedText.h"
#include "Epub/TypographyProfile.h"
#include "Epub/blocks/TextBlock.h"
#include "GfxRenderer.h"

namespace {

constexpr int kBody = 1;    // the reader's font
constexpr int kAccent = 2;  // one of the book's own families
constexpr int kBackup = GfxRenderer::WIDE_FONT;
constexpr int kBackupLarge = 28;
constexpr int kChosen = 40;  // the family chosen for the missing characters (Backup Font), asked before kBackup
constexpr int kChosenLarge = 41;
constexpr auto kRegular = EpdFontFamily::REGULAR;
constexpr uint8_t kSlot = BackupFont::slotOf(0);

// What the shim's fonts lack, for the test that runs.
struct Missing {
  std::vector<uint32_t> body, accent, backup;
  std::vector<uint32_t> chosenHas = {' '};  // the chosen font has little beside its script
  bool bodyUnloaded = false;
} missing;

bool among(const std::vector<uint32_t>& set, const uint32_t cp) {
  return std::find(set.begin(), set.end(), cp) != set.end();
}

bool lacks(const int fontId, const uint32_t cp) {
  if (fontId == kBody) return missing.bodyUnloaded || among(missing.body, cp);
  if (fontId == kAccent) return among(missing.accent, cp);
  if (fontId == kChosen) return !among(missing.chosenHas, cp);
  return among(missing.backup, cp);
}

struct BackupFontFixture : testing::Test {
  GfxRenderer renderer;
  BlockFontFamilies families;
  std::unique_ptr<BackupFont> backup;

  static FontSizeLadder sizes(const int body, const int large) {
    FontSizeLadder ladder;
    ladder.addRung(body, 100);
    ladder.addRung(large, 200);
    return ladder;
  }
  void useBackups(const std::initializer_list<int> fontIds) {
    BackupFontSet set;
    for (const int id : fontIds)
      set.add(id, id == kChosen ? sizes(kChosen, kChosenLarge) : sizes(kBackup, kBackupLarge));
    backup = std::make_unique<BackupFont>(renderer, kBody, &families, set);
  }
  void SetUp() override {
    missing = {};
    GfxRenderer::lacks = lacks;
    families.add(/*key=*/0x100, kAccent, {});
    useBackups({kBackup});
  }
  void TearDown() override { GfxRenderer::lacks = nullptr; }

  static BlockStyle style() {
    BlockStyle bs;
    bs.textIndent = 0;
    bs.textIndentDefined = true;
    return bs;
  }

  struct Token {
    std::string text;
    int fontId;  // kBody for the block's font
    bool glued;
    bool operator==(const Token&) const = default;
  };
  friend std::ostream& operator<<(std::ostream& out, const Token& t) {
    return out << '\'' << t.text << "' in " << t.fontId << (t.glued ? " glued" : "");
  }

  // The words as one paragraph's lines, each word in the slot it was drawn in.
  std::vector<std::vector<Token>> lines(ParsedText& text, const uint16_t width) {
    text.setFontSlot(1, {kAccent, TextScale()});
    for (uint8_t n = 0; n < backup->count(); ++n) text.setFontSlot(BackupFont::slotOf(n), backup->at(n, TextScale()));
    std::vector<std::vector<Token>> out;
    text.layoutAndExtractLines(
        renderer, kBody, width,
        [&out](std::unique_ptr<TextBlock> line, bool, bool) {
          out.emplace_back();
          for (uint16_t w = 0; w < line->wordCount(); ++w) {
            const TextBlock::WordFont* font = line->wordFont(w);
            out.back().push_back({std::string(line->wordText(w)), font ? font->fontId : kBody, line->wordContinues(w)});
          }
          return ParsedText::LineProcessResult::Accepted;
        },
        /*includeLastLine=*/true);
    return out;
  }

  // One word on a wide line.
  std::vector<Token> tokensOf(const std::string& word, const uint8_t fontSlot = 0) {
    ParsedText text(false, false, style());
    text.setBackupFont(backup.get());
    text.addWord(word, kRegular, false, false, 100, 0, fontSlot);
    const auto out = lines(text, 2000);
    return out.empty() ? std::vector<Token>{} : out[0];
  }
};

using Tokens = std::vector<BackupFontFixture::Token>;

}  // namespace

TEST_F(BackupFontFixture, AWordItsFontCoversStaysWhole) {
  EXPECT_EQ((Tokens{{"naïve", kBody, false}}), tokensOf("naïve"));
}

TEST_F(BackupFontFixture, AsciiIsNeverAskedAbout) {
  missing.body = {'x'};
  renderer.hasGlyphCalls = 0;
  EXPECT_EQ((Tokens{{"text,", kBody, false}}), tokensOf("text,"));
  EXPECT_EQ(0, renderer.hasGlyphCalls);
}

TEST_F(BackupFontFixture, OnlyTheMissingCharacterChangesFont) {
  missing.body = {0xEF};  // ï
  EXPECT_EQ((Tokens{{"na", kBody, false}, {"ï", kBackup, true}, {"ve", kBody, true}}), tokensOf("naïve"));
}

TEST_F(BackupFontFixture, NeighbouringMissingCharactersAreOneRun) {
  missing.body = {0x41C, 0x438, 0x440};  // М и р
  EXPECT_EQ((Tokens{{"Мир", kBackup, false}, {"!", kBody, true}}), tokensOf("Мир!"));
  EXPECT_EQ((Tokens{{"Мир", kBackup, false}}), tokensOf("Мир"));
}

TEST_F(BackupFontFixture, TheRunsKeepTheirPlaceInTheText) {
  // KOSync positions and footnote anchors: the offset of each piece is where its bytes are in the source.
  missing.body = {0xEF};
  ParsedText text(false, false, style());
  text.setBackupFont(backup.get());
  text.addWord("naïve", kRegular, false, false, 100, /*visibleOffset=*/40);
  text.addWord("x", kRegular, false, false, 100, /*visibleOffset=*/47);
  text.setFontSlot(kSlot, backup->at(0, TextScale()));
  std::vector<uint32_t> offsets;
  // Too narrow for two tokens: hyphenation is off and the word is glued, so it takes one line, then x.
  text.layoutAndExtractLines(
      renderer, kBody, 60,
      [&](std::unique_ptr<TextBlock>, bool, bool) {
        offsets.push_back(text.lastLineVisibleOffset());
        return ParsedText::LineProcessResult::Accepted;
      },
      true);
  EXPECT_EQ((std::vector<uint32_t>{40, 47}), offsets);
  EXPECT_EQ(0u, text.size());
}

TEST_F(BackupFontFixture, NoLineEndsWhereTheFontChanges) {
  missing.body = {0xEF};
  ParsedText text(false, false, style());
  text.setBackupFont(backup.get());
  text.addWord("aaaa", kRegular);
  text.addWord("naïve", kRegular);
  // "aaaa na" would fit on the first line (4 + 2 glyphs of 10 and a space of 5 in 70 px).
  const auto out = lines(text, 70);
  ASSERT_EQ(2u, out.size());
  EXPECT_EQ((Tokens{{"aaaa", kBody, false}}), out[0]);
  EXPECT_EQ((Tokens{{"na", kBody, false}, {"ï", kBackup, true}, {"ve", kBody, true}}), out[1]);
}

TEST_F(BackupFontFixture, AMarkStaysWithItsLetter) {
  // q with a combining circumflex has no composed form. The font has q and not the mark: both go to the backup.
  missing.body = {0x302};
  EXPECT_EQ((Tokens{{"a", kBody, false}, {"q\u0302", kBackup, true}, {"b", kBody, true}}), tokensOf("aq\u0302b"));
  // The backup lacks the letter's mark as well: nothing is gained, the letter stays.
  missing.backup = {0x302};
  EXPECT_EQ((Tokens{{"aq\u0302b", kBody, false}}), tokensOf("aq\u0302b"));
}

TEST_F(BackupFontFixture, WhatIsNotDrawnStaysInTheRunItIsIn) {
  missing.body = {0x41C, 0x438, 0xAD, 0x200D, 0x2009};
  EXPECT_EQ((Tokens{{"М\u200Dи", kBackup, false}}), tokensOf("М\u200Dи"));
  EXPECT_EQ((Tokens{{"a\u2009b", kBody, false}}), tokensOf("a\u2009b"));  // a blank is the font's word space
  EXPECT_EQ(1u, tokensOf("so\u00ADda").size());
}

TEST_F(BackupFontFixture, AMarkItsFontLacksDoesNotCutAHebrewOrArabicWord) {
  // Neither font has the point: a U+FFFD in the middle of the word would say less than the word without it.
  missing.body = missing.backup = {0x5B0, 0x615};
  missing.body.push_back(0xFFFD);
  EXPECT_EQ(1u, tokensOf("\u05E9\u05B0\u05DC").size());
  EXPECT_EQ(1u, tokensOf("\u0628\u0615\u062A").size());
}

TEST_F(BackupFontFixture, AWordThatOpensWithAnInvisibleCharacterIsNotCutThere) {
  missing.body = {0x41C};
  EXPECT_EQ((Tokens{{"\u200DМ", kBackup, false}}), tokensOf("\u200DМ"));
  EXPECT_EQ((Tokens{{"\u200Da", kBody, false}, {"М", kBackup, true}}), tokensOf("\u200DaМ"));
}

TEST_F(BackupFontFixture, ALookalikeIsTakenOnlyWhenTheBackupLacksTheCharacterToo) {
  missing.body = {0x259};  // ə, whose lookalike is e
  EXPECT_EQ((Tokens{{"ə", kBackup, false}}), tokensOf("ə"));
  missing.backup = {0x259};
  EXPECT_EQ((Tokens{{"ə", kBody, false}}), tokensOf("ə"));  // drawn as the font's own e, as before
}

TEST_F(BackupFontFixture, ACharacterNoFontHasIsABoxAndNotNothing) {
  missing.body = {0x531};  // Armenian Ayb
  missing.backup = {0x531};
  EXPECT_EQ((Tokens{{"\u0531", kBody, false}}), tokensOf("\u0531"));  // the font has a U+FFFD of its own
  missing.body = {0x531, 0xFFFD};
  EXPECT_EQ((Tokens{{"\u0531", kBackup, false}}), tokensOf("\u0531"));  // the backup's
}

TEST_F(BackupFontFixture, AFontThatIsNotLoadedKeepsItsWords) {
  // Every question is answered with no, the space's too: that says nothing about the font.
  missing.bodyUnloaded = true;
  EXPECT_EQ((Tokens{{"naïve", kBody, false}}), tokensOf("naïve"));
}

TEST_F(BackupFontFixture, AWordInOneOfTheBooksFamiliesIsJudgedByThatFamily) {
  missing.accent = {0xEF};
  EXPECT_EQ((Tokens{{"na", kAccent, false}, {"ï", kBackup, true}, {"ve", kAccent, true}}), tokensOf("naïve", 1));
  EXPECT_EQ((Tokens{{"naïve", kBody, false}}), tokensOf("naïve"));
}

TEST_F(BackupFontFixture, ALineMayStillEndAfterADashFromTheBackup) {
  missing.body = {0x2014};
  ParsedText text(false, false, style());
  text.setBackupFont(backup.get());
  text.addWord("aaaa—bbbb", kRegular);
  const auto out = lines(text, 60);
  ASSERT_EQ(2u, out.size());
  EXPECT_EQ((Tokens{{"aaaa", kBody, false}, {"—", kBackup, true}}), out[0]);
  ASSERT_EQ(1u, out[1].size());
  EXPECT_EQ("bbbb", out[1][0].text);
}

TEST_F(BackupFontFixture, TheBackupOutlivesTheParagraph) {
  missing.body = {0xEF};
  ParsedText text(false, false, style());
  text.setBackupFont(backup.get());
  text.addWord("a", kRegular);
  lines(text, 400);
  text.reset(style());
  text.addWord("ï", kRegular);
  EXPECT_NE(0, text.fontSlotsUsed() & (1u << kSlot));
}

TEST_F(BackupFontFixture, TheBackupsSizeIsTheTextsSize) {
  EXPECT_EQ(kBackup, backup->at(0, TextScale()).fontId);
  EXPECT_EQ(TextScale(), backup->at(0, TextScale()).scale);
  EXPECT_EQ(kBackupLarge, backup->at(0, TextScale::percent(200)).fontId);
  EXPECT_EQ(TextScale(), backup->at(0, TextScale::percent(200)).scale);
  const TextBlock::WordFont small = backup->at(0, TextScale::percent(50));
  EXPECT_EQ(kBackup, small.fontId);
  EXPECT_EQ(TextScale::percent(50), small.scale);
}

// --- The family chosen with the Backup Font setting, asked before the built-in one ---

TEST_F(BackupFontFixture, TheChosenFamilyIsAskedFirstAndTheBuiltInOneForTheRest) {
  useBackups({kChosen, kBackup});
  missing.body = {0x3B1, 0x3B2, 0x416};  // α, β, Ж
  missing.chosenHas = {' ', 0x3B1, 0x3B2};
  EXPECT_EQ((Tokens{{"αβ", kChosen, false}}), tokensOf("αβ"));
  EXPECT_EQ((Tokens{{"Ж", kBackup, false}}), tokensOf("Ж"));
  EXPECT_EQ((Tokens{{"a", kBody, false}, {"α", kChosen, true}, {"Ж", kBackup, true}, {"b", kBody, true}}),
            tokensOf("aαЖb"));
}

TEST_F(BackupFontFixture, WhatTheWordsFontHasIsNotTakenFromTheChosenFamily) {
  useBackups({kChosen, kBackup});
  missing.chosenHas = {' ', 0xEF};
  EXPECT_EQ((Tokens{{"naïve", kBody, false}}), tokensOf("naïve"));
}

TEST_F(BackupFontFixture, ALetterAndItsMarkComeFromTheFirstFontWithBoth) {
  useBackups({kChosen, kBackup});
  missing.body = {0x302};
  missing.chosenHas = {' ', 'q'};
  EXPECT_EQ((Tokens{{"q\u0302", kBackup, false}}), tokensOf("q\u0302"));
  missing.chosenHas = {' ', 'q', 0x302};
  EXPECT_EQ((Tokens{{"q\u0302", kChosen, false}}), tokensOf("q\u0302"));
}

TEST_F(BackupFontFixture, ACharacterNoneOfThemHasIsTheBuiltInFontsBox) {
  useBackups({kChosen, kBackup});
  missing.body = {0x531, 0xFFFD};
  missing.backup = {0x531};
  EXPECT_EQ((Tokens{{"\u0531", kBackup, false}}), tokensOf("\u0531"));
}

TEST_F(BackupFontFixture, TheChosenFamilyAloneServesABuiltInFont) {
  // A built-in reading font has no built-in backup. What neither has is the reading font's own box.
  useBackups({kChosen});
  missing.body = {0x3B1, 0x531};
  missing.chosenHas = {' ', 0x3B1};
  EXPECT_EQ((Tokens{{"α", kChosen, false}}), tokensOf("α"));
  EXPECT_EQ((Tokens{{"\u0531", kBody, false}}), tokensOf("\u0531"));
}

TEST_F(BackupFontFixture, EachBackupHasItsOwnSizes) {
  useBackups({kChosen, kBackup});
  EXPECT_EQ(2, backup->count());
  EXPECT_EQ(kChosenLarge, backup->at(0, TextScale::percent(200)).fontId);
  EXPECT_EQ(kBackupLarge, backup->at(1, TextScale::percent(200)).fontId);
}

TEST(BackupFontSet, HoldsItsFontsInOrderAndNoFontThatIsNotLoaded) {
  BackupFontSet set;
  set.add(0, {});  // a chosen family that is not loaded has no font ID
  EXPECT_EQ(0, set.count);
  set.add(7, {});
  set.add(8, {});
  set.add(9, {});  // full
  ASSERT_EQ(2, set.count);
  EXPECT_EQ(7, set.fonts[0].fontId);
  EXPECT_EQ(8, set.fonts[1].fontId);
}

TEST_F(BackupFontFixture, NativeItalicFallsBackBeforeTheExternalFaceAndKeepsDecorations) {
  renderer.compactFont = kBody;
  for (const auto requested : {EpdFontFamily::ITALIC, EpdFontFamily::BOLD_ITALIC}) {
    ParsedText text(false, false, style());
    text.setBackupFont(backup.get());
    text.addWord("AV臺ffi", requested, true);
    std::vector<int> actual;
    std::string joined;
    text.layoutAndExtractLines(
        renderer, kBody, 1000,
        [&](std::unique_ptr<TextBlock> line, bool, bool) {
          for (uint16_t i = 0; i < line->wordCount(); ++i) {
            EXPECT_EQ(nullptr, line->wordFont(i));
            actual.push_back(line->wordStyle(i));
            joined += line->wordText(i);
          }
          return ParsedText::LineProcessResult::Accepted;
        },
        true);
    const int decorated = requested | EpdFontFamily::UNDERLINE;
    EXPECT_EQ((std::vector<int>{decorated, decorated & ~EpdFontFamily::ITALIC, decorated}), actual);
    EXPECT_EQ("AV臺ffi", joined);
  }
}

TEST_F(BackupFontFixture, UprightRunTakesTheBaseAndMarkTogether) {
  renderer.compactFont = kBody;
  const auto runs = backup->runsOf("Ae\u0301B", EpdFontFamily::ITALIC, 0);
  ASSERT_EQ(3u, runs.size());
  EXPECT_EQ(1u, runs[1].at);
  EXPECT_EQ(4u, runs[2].at);
  EXPECT_EQ(0, runs[1].slot);
  EXPECT_EQ(kRegular, runs[1].style);
}

TEST_F(BackupFontFixture, BothFacesMissingKeepsTheOriginalBackupStyle) {
  renderer.compactFont = kBody;
  missing.body = {U'臺'};
  const auto runs = backup->runsOf("臺", EpdFontFamily::BOLD_ITALIC, 0);
  ASSERT_EQ(1u, runs.size());
  EXPECT_EQ(kSlot, runs[0].slot);
  EXPECT_EQ(EpdFontFamily::BOLD_ITALIC, runs[0].style);
}

TEST_F(BackupFontFixture, CoveredTextKeepsTheRequestedStyle) {
  EXPECT_TRUE(backup->runsOf("臺A", EpdFontFamily::ITALIC, 0).empty());
  renderer.compactFont = kBody;
  EXPECT_TRUE(backup->runsOf("臺A", EpdFontFamily::BOLD, 0).empty());
  EXPECT_TRUE(backup->runsOf("AVffi", EpdFontFamily::ITALIC, 0).empty());
}

TEST_F(BackupFontFixture, UprightRunsPreserveMixedLineBreaksAndPunctuation) {
  const auto layout = [&](bool partial, int width) {
    renderer.compactFont = partial ? kBody : -1;
    ParsedText text(false, false, style());
    text.setBackupFont(backup.get());
    text.addWord("臺灣AV，漢字「ffi」閱讀。", EpdFontFamily::BOLD_ITALIC);
    return lines(text, width);
  };
  for (int width : {40, 60, 80, 200}) {
    const auto reference = layout(false, width);
    EXPECT_FALSE(reference.empty());
    EXPECT_EQ(reference, layout(true, width));
  }
}

TEST_F(BackupFontFixture, UprightPrecedesChosenBackupAndMissingInBothKeepsItalic) {
  renderer.compactFont = kBody;
  missing.chosenHas = {' ', U'臺', U'漢'};
  missing.body = {U'漢'};
  useBackups({kChosen, kBackup});
  const auto runs = backup->runsOf("臺漢A", EpdFontFamily::BOLD_ITALIC, 0);
  ASSERT_EQ(3u, runs.size());
  EXPECT_EQ(0, runs[0].slot);
  EXPECT_EQ(EpdFontFamily::BOLD, runs[0].style);
  EXPECT_EQ(BackupFont::slotOf(0), runs[1].slot);
  EXPECT_EQ(EpdFontFamily::BOLD_ITALIC, runs[1].style);
  EXPECT_EQ(0, runs[2].slot);
  EXPECT_EQ(EpdFontFamily::BOLD_ITALIC, runs[2].style);
}

TEST_F(BackupFontFixture, CompactBackupUsesItsUprightFaceBeforeTheNextBackup) {
  renderer.compactFont = kChosen;
  missing.body = {U'臺', U'漢'};
  missing.chosenHas = {' ', U'臺'};
  useBackups({kChosen, kBackup});
  for (const auto requested : {EpdFontFamily::ITALIC, EpdFontFamily::BOLD_ITALIC}) {
    const auto runs = backup->runsOf("A臺漢B", requested, 0);
    ASSERT_EQ(4u, runs.size());
    EXPECT_EQ(BackupFont::slotOf(0), runs[1].slot);
    EXPECT_EQ(requested & ~EpdFontFamily::ITALIC, runs[1].style);
    EXPECT_EQ(BackupFont::slotOf(1), runs[2].slot);
    EXPECT_EQ(requested, runs[2].style);
    EXPECT_EQ(0, runs[3].slot);
    EXPECT_EQ(requested, runs[3].style);
  }
}

// A mark is taken for full-width punctuation by the advance of 一 in its own style, which an italic that leaves Han to
// the upright face has not: the upright one's counts, or the marks of an italic passage keep their blank halves.
TEST_F(BackupFontFixture, ItalicPunctuationSitsTheSameWhateverTheItalicLeavesToTheUprightFace) {
  const std::string text = "「臺灣」，「漢字」。「閱讀」、臺";
  enum class Italic { Full, LatinOnly, LatinAndMarks };
  const auto positions = [&](const char* language, const int drawnBy, const Italic italic,
                             const EpdFontFamily::Style requested, const CssTextAlign alignment, const uint16_t width) {
    renderer.compactFont = italic == Italic::Full ? -1 : drawnBy;
    renderer.compactKeepsMarks = italic == Italic::LatinAndMarks;
    BlockStyle bs = style();
    bs.alignment = alignment;
    ParsedText paragraph(false, false, bs);
    paragraph.setBackupFont(backup.get());
    paragraph.setTypography(TypographyProfile::forLanguage(language));
    paragraph.setFontSlot(kSlot, backup->at(0, TextScale()));
    paragraph.addWord(text, requested);
    std::vector<std::vector<int>> out;
    paragraph.layoutAndExtractLines(
        renderer, kBody, width,
        [&out](std::unique_ptr<TextBlock> line, bool, bool) {
          out.emplace_back();
          for (uint16_t w = 0; w < line->wordCount(); ++w) out.back().push_back(line->wordXpos(w));
          return ParsedText::LineProcessResult::Accepted;
        },
        /*includeLastLine=*/true);
    return out;
  };

  for (const int drawnBy : {kBody, kBackup}) {
    missing.body.clear();
    if (drawnBy == kBackup) {
      missing.body = {U'「', U'」', U'，', U'。', U'、', U'臺', U'灣', U'漢', U'字', U'閱', U'讀', U'一'};
    }
    const int advance = drawnBy == kBackup ? GfxRenderer::WIDE_GLYPH_W : GfxRenderer::GLYPH_W;
    for (const char* language : {"zh-Hans", "ja", "zh-Hant"}) {
      for (const auto requested : {EpdFontFamily::ITALIC, EpdFontFamily::BOLD_ITALIC}) {
        SCOPED_TRACE(testing::Message() << language << " font " << drawnBy << " style " << static_cast<int>(requested));
        // On one line the full italic's marks are tightened in Simplified Chinese and Japanese and not in Traditional
        // Chinese, or the comparison below proves nothing.
        const auto line = positions(language, drawnBy, Italic::Full, requested, CssTextAlign::Left, 2000);
        ASSERT_EQ(1u, line.size());
        ASSERT_EQ(16u, line[0].size());
        if (std::string(language) == "zh-Hant") {
          EXPECT_EQ(15 * advance, line[0].back());
        } else {
          EXPECT_LT(line[0].back(), 13 * advance);
        }
        for (const auto alignment : {CssTextAlign::Left, CssTextAlign::Justify}) {
          for (const int width : {5 * advance + 3, 8 * advance + 1, 2000}) {
            const auto full = positions(language, drawnBy, Italic::Full, requested, alignment, width);
            EXPECT_EQ(full, positions(language, drawnBy, Italic::LatinAndMarks, requested, alignment, width)) << width;
            EXPECT_EQ(full, positions(language, drawnBy, Italic::LatinOnly, requested, alignment, width)) << width;
          }
        }
      }
    }
  }
}
