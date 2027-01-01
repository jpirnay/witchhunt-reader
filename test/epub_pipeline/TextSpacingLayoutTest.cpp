// Word Spacing and Character Spacing through the real pipeline: built by the parser, laid out by ParsedText, read back
// from the section files. A line has to be drawn with the gaps and letters it was broken for, in every script, and the
// two settings leave alone what sets its own columns or joins its letters. The host stub's font has a 6 px space and an
// 18 px em, and its letter spacing is rounded once a word.
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <numeric>
#include <sstream>
#include <string>
#include <vector>

#include "Epub/Page.h"
#include "Epub/TextSpacing.h"
#include "Epub/blocks/TextBlock.h"
#include "GfxRenderer.h"
#include "PipelineRunner.h"
#include "SyntheticBook.h"

namespace fs = std::filesystem;

namespace {

constexpr uint8_t kWord = kDefaultWordSpacingStep;
constexpr uint8_t kLetter = kDefaultLetterSpacingStep;
constexpr uint8_t kLeft = 1;     // CssTextAlign::Left
constexpr uint8_t kJustify = 0;  // CssTextAlign::Justify
constexpr const char* kNbsp = "\xC2\xA0";

struct Word {
  std::string text;
  int x = 0;
  int width = 0;  // TextBlock::wordBox
  int end() const { return x + width; }
};
struct Line {
  std::vector<Word> words;
  int8_t letterSpacing = 0;
  const Word* find(const std::string& text) const {
    for (const Word& word : words) {
      if (word.text == text) return &word;
    }
    return nullptr;
  }
};

struct TextSpacingLayout : testing::Test {
  fs::path work;
  int books = 0;

  void SetUp() override {
    work = fs::temp_directory_path() / ("epub_text_spacing_" + std::to_string(getpid()) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  static pipeline_harness::Profile with(const uint8_t word, const uint8_t letter, const uint8_t alignment = kLeft) {
    pipeline_harness::Profile p;
    p.textSpacing = TextSpacing::ofSteps(word, letter);
    p.paragraphAlignment = alignment;
    p.paragraphIndent = static_cast<uint8_t>(ParagraphIndent::None);
    return p;
  }

  std::string book(const std::string& body) { return syntheticBook(work, books++, body)->getPath(); }

  std::vector<Line> linesOf(const std::string& epub, const pipeline_harness::Profile& profile) {
    std::vector<Line> lines;
    const std::string cache = (work / ("cache" + std::to_string(books++))).string();
    EXPECT_TRUE(pipeline_harness::forEachPage(
        epub, cache, profile, [&lines](int, const Section&, const Page& page, GfxRenderer& renderer) {
          page.forEachTextLine(renderer, 1, 0, 0, [&](const PageTextLine& at) {
            Line& line = lines.emplace_back();
            line.letterSpacing = at.block.getRenderStyle().letterSpacing;
            for (uint16_t w = 0; w < at.block.wordCount(); ++w) {
              const TextBlock::WordBox box = at.block.wordBox(renderer, w, 1, at.x, at.y);
              line.words.push_back({at.block.wordText(w), box.x, box.width});
            }
          });
        }));
    return lines;
  }
  // Everything the page draws, as text: two layouts are the same when these are.
  std::string dump(const std::string& epub, const pipeline_harness::Profile& profile) {
    std::ostringstream out;
    const std::string cache = (work / ("cache" + std::to_string(books++))).string();
    EXPECT_TRUE(pipeline_harness::runAndDump(epub, cache, profile, out));
    return out.str();
  }
};

int letters(const std::string& text, const int8_t hundredths) {
  return stub_letter_spacing::width(text.c_str(), stub_letter_spacing::fp(18, hundredths));
}

}  // namespace

TEST(TextSpacingSteps, TheirRangesAndTheDefaultInTheMiddle) {
  EXPECT_TRUE(TextSpacing::ofSteps(kWord, kLetter).isDefault());
  EXPECT_TRUE(TextSpacing{}.isDefault());
  EXPECT_EQ(60, TextSpacing::ofSteps(0, kLetter).wordPercent);
  EXPECT_EQ(200, TextSpacing::ofSteps(kWordSpacingSteps - 1, kLetter).wordPercent);
  EXPECT_EQ(-10, TextSpacing::ofSteps(kWord, 0).letterHundredths);
  EXPECT_EQ(10, TextSpacing::ofSteps(kWord, kLetterSpacingSteps - 1).letterHundredths);
  EXPECT_TRUE(TextSpacing::ofSteps(kWordSpacingSteps, 200).isDefault()) << "a damaged setting is the default";
  EXPECT_STREQ("100%", wordSpacingLabel(kWord));
  EXPECT_STREQ("0", letterSpacingLabel(kLetter));
  EXPECT_EQ(nullptr, wordSpacingLabel(kWordSpacingSteps));
  EXPECT_EQ(nullptr, letterSpacingLabel(kLetterSpacingSteps));
}

TEST(TextSpacingSteps, AGapKeepsHalfOfTheSpace) {
  EXPECT_EQ(96, TextSpacing{}.gapFP(96, 0));
  EXPECT_EQ(57, (TextSpacing{60, 0}.gapFP(96, 0)));
  EXPECT_EQ(192, (TextSpacing{200, 0}.gapFP(96, 0)));
  EXPECT_EQ(48, (TextSpacing{60, -10}.gapFP(96, -58)));
}

TEST_F(TextSpacingLayout, AWordGapIsThePercentageOfTheFontsSpace) {
  const std::string epub = book("<p>alpha beta</p>");
  for (const auto& [step, gap] : {std::pair{0, 4}, {1, 4}, {2, 5}, {3, 5}, {4, 6}, {5, 8}, {6, 9}, {7, 11}, {8, 12}}) {
    const std::vector<Line> lines = linesOf(epub, with(static_cast<uint8_t>(step), kLetter));
    ASSERT_EQ(1u, lines.size());
    ASSERT_EQ(2u, lines[0].words.size());
    EXPECT_EQ(gap, lines[0].words[1].x - lines[0].words[0].end()) << wordSpacingLabel(static_cast<uint8_t>(step));
  }
}

TEST_F(TextSpacingLayout, LettersMoveAndTheGapTakesBothItsSides) {
  const std::string epub = book("<p>alpha beta</p>");
  const std::vector<Line> plain = linesOf(epub, with(kWord, kLetter));
  for (uint8_t step = 0; step < kLetterSpacingSteps; ++step) {
    const int8_t hundredths = TextSpacing::ofSteps(kWord, step).letterHundredths;
    const std::vector<Line> lines = linesOf(epub, with(kWord, step));
    ASSERT_EQ(1u, lines.size());
    ASSERT_EQ(2u, lines[0].words.size());
    EXPECT_EQ(hundredths, lines[0].letterSpacing);
    for (int w = 0; w < 2; ++w) {
      EXPECT_EQ(plain[0].words[w].width + letters(plain[0].words[w].text, hundredths), lines[0].words[w].width);
    }
    const int32_t sides = 2 * stub_letter_spacing::fp(18, hundredths);
    EXPECT_EQ((std::max(96 + sides, 48) + 8) >> 4, lines[0].words[1].x - lines[0].words[0].end())
        << letterSpacingLabel(step);
  }
}

// Arabic and Hindi letters take no spacing, the Latin stop and comma in such a text do: the gap behind one is as wide
// as the others. Between two Latin words in there it has the spacing of both.
TEST_F(TextSpacingLayout, AStopLeavesTheGapsOfAnUnspacedScriptAlike) {
  // يولد. وقد جميع, في / है, और हम. वे
  const std::string arabic =
      "\xD9\x8A\xD9\x88\xD9\x84\xD8\xAF. \xD9\x88\xD9\x82\xD8\xAF \xD8\xAC\xD9\x85\xD9\x8A\xD8\xB9, "
      "\xD9\x81\xD9\x8A";
  const std::string hindi =
      "\xE0\xA4\xB9\xE0\xA5\x88, \xE0\xA4\x94\xE0\xA4\xB0 \xE0\xA4\xB9\xE0\xA4\xAE. \xE0\xA4\xB5\xE0\xA5\x87";
  // The gaps of the one line, left to right; a stop in a token of its own stands right at its word.
  const auto gapsOf = [this](const std::string& body, const uint8_t step) {
    std::vector<Line> lines = linesOf(book("<p>" + body + "</p>"), with(kWord, step));
    std::vector<int> gaps;
    if (lines.size() != 1) return gaps;
    auto& words = lines[0].words;
    std::sort(words.begin(), words.end(), [](const auto& a, const auto& b) { return a.x < b.x; });
    for (size_t w = 1; w < words.size(); ++w) {
      if (const int gap = words[w].x - words[w - 1].end(); gap != 0) gaps.push_back(gap);
    }
    return gaps;
  };
  for (const uint8_t step : {uint8_t{0}, kLetter, static_cast<uint8_t>(kLetterSpacingSteps - 1)}) {
    EXPECT_EQ((std::vector<int>{6, 6, 6}), gapsOf(arabic, step)) << "Arabic, " << letterSpacingLabel(step);
    EXPECT_EQ((std::vector<int>{6, 6, 6}), gapsOf(hindi, step)) << "Hindi, " << letterSpacingLabel(step);
  }
  const std::vector<int> mixed = gapsOf(hindi + " one two", kLetterSpacingSteps - 1);
  ASSERT_EQ(5u, mixed.size());
  EXPECT_EQ(6, mixed[3]) << "between Hindi and Latin";
  EXPECT_LT(6, mixed[4]) << "between two Latin words";
}

// What a line is broken for is what it is drawn with: no word ends past the measure, and none stands on the one before
// it. Without full-width marks, which a line takes half of.
TEST_F(TextSpacingLayout, EveryLineFitsAndNoWordTouchesTheNext) {
  const std::string latin =
      "The committee\xE2\x80\x94sitting since Monday\xE2\x80\x94"
      "agreed: \xE2\x80\x9CNo more than 200" +
      std::string(kNbsp) +
      "km\xE2\x80\x9D, said the well-known chair-woman of the so-called extraordinary sub-committee. ";
  const std::string bidi =
      "Latin words, \xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D \xD7\xA2\xD7\x95\xD7\x9C\xD7\x9D 1984 and "
      "\xD7\xA2\xD7\x91\xD7\xA8\xD7\x99\xD7\xAA" +
      std::string(kNbsp) + "12 \xD7\x90 behind. ";
  const std::string mixed =
      "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE3\x81\xAE"
      "abc\xE3\x81\xA8"
      "123 \xEA\xB0\x80"
      "\xEB\x82\x98\xEB\x8B\xA4 \xEB\x9D\xBC\xEB\xA7\x88. ";
  std::string body;
  for (const std::string& text : {latin, bidi, mixed, latin + bidi + mixed}) {
    std::string paragraph;
    for (int i = 0; i < 4; ++i) paragraph += text;
    body += "<p>" + paragraph + "</p><p>b<b>ol</b>d <i>ital</i>ics " + paragraph + "</p>";
  }
  const std::string epub = book(body);
  for (const uint8_t alignment : {kLeft, kJustify}) {
    for (const uint8_t word : {uint8_t{0}, kWord, uint8_t{8}}) {
      for (const uint8_t letter : {uint8_t{0}, uint8_t{3}, kLetter, uint8_t{7}, uint8_t{10}}) {
        SCOPED_TRACE(std::string(wordSpacingLabel(word)) + " " + letterSpacingLabel(letter) +
                     (alignment == kLeft ? " left" : " justified"));
        pipeline_harness::Profile profile = with(word, letter, alignment);
        profile.viewportWidth = 300;
        const std::vector<Line> lines = linesOf(epub, profile);
        ASSERT_GT(lines.size(), 40u);
        for (const Line& line : lines) {
          ASSERT_FALSE(line.words.empty());
          EXPECT_LE(line.words.back().end(), 300) << line.words.front().text << " ... " << line.words.back().text;
          // A no-break space is a word of its own here, which the stub measures at another width than its space.
          const Word* before = nullptr;
          for (const Word& word : line.words) {
            if (word.text == " ") continue;
            if (before != nullptr) EXPECT_GE(word.x, before->end() - 2) << before->text << " | " << word.text;
            before = &word;
          }
        }
      }
    }
  }
}

// A right-to-left word in a left-to-right line: its gaps are counted by the breaker in logical order and placed in
// visual order. Both are the same gaps, so the line is as long as the paragraph set as one line says.
TEST_F(TextSpacingLayout, ALineOfTwoDirectionsIsAsLongAsItWasCounted) {
  const std::string hebrew = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D";
  const std::string arabic = "\xD8\xB3\xD9\x84\xD8\xA7\xD9\x85";
  for (const std::string& middle : {hebrew, arabic}) {
    const std::string text = "abc " + middle + " 123 " + middle + " xyz";
    const std::string epub = book("<p>" + text + "</p>");
    for (const uint8_t word : {uint8_t{0}, uint8_t{8}}) {
      for (const uint8_t letter : {uint8_t{0}, uint8_t{10}}) {
        SCOPED_TRACE(std::string(wordSpacingLabel(word)) + " " + letterSpacingLabel(letter) + " " + middle);
        const std::vector<Line> wide = linesOf(epub, with(word, letter));
        ASSERT_EQ(1u, wide.size());
        // One pixel less than it is long, and it is two lines; at its length, one.
        pipeline_harness::Profile profile = with(word, letter);
        profile.viewportWidth = static_cast<uint16_t>(wide[0].words.back().end());
        EXPECT_EQ(1u, linesOf(epub, profile).size());
        profile.viewportWidth -= 1;
        EXPECT_EQ(2u, linesOf(epub, profile).size());
      }
    }
  }
}

TEST_F(TextSpacingLayout, ANoBreakSpaceIsAsWideAsTheGapBetweenTwoWords) {
  const std::string spaced = book("<p>about 200 km away</p>");
  const std::string glued = book("<p>about 200" + std::string(kNbsp) + "km away</p>");
  for (const uint8_t word : {uint8_t{0}, kWord, uint8_t{8}}) {
    for (const uint8_t letter : {uint8_t{0}, kLetter, uint8_t{10}}) {
      SCOPED_TRACE(std::string(wordSpacingLabel(word)) + " " + letterSpacingLabel(letter));
      const std::vector<Line> a = linesOf(spaced, with(word, letter));
      const std::vector<Line> b = linesOf(glued, with(word, letter));
      ASSERT_TRUE(a.size() == 1 && b.size() == 1);
      ASSERT_TRUE(a[0].find("km") && b[0].find("km") && b[0].find("away"));
      EXPECT_EQ(a[0].find("km")->x, b[0].find("km")->x);
      EXPECT_EQ(a[0].find("away")->x, b[0].find("away")->x);
    }
  }
}

// A word the layout keeps in several pieces, for a change of style in it, is spaced across the cuts.
TEST_F(TextSpacingLayout, AWordInPiecesIsSpacedAcrossThem) {
  const std::string epub = book("<p>re<i>mark</i>able</p>");
  for (const uint8_t letter : {uint8_t{0}, uint8_t{10}}) {
    const int seam = letters("ab", TextSpacing::ofSteps(kWord, letter).letterHundredths);
    ASSERT_NE(0, seam);
    const std::vector<Line> lines = linesOf(epub, with(kWord, letter));
    ASSERT_EQ(1u, lines.size());
    ASSERT_EQ(3u, lines[0].words.size());
    EXPECT_EQ(seam, lines[0].words[1].x - lines[0].words[0].end());
    EXPECT_EQ(seam, lines[0].words[2].x - lines[0].words[1].end());
  }
}

// Arabic and Hindi letters join, and Chinese and Japanese fill a grid: none of them moves, nor do the gaps beside them.
TEST_F(TextSpacingLayout, CharacterSpacingLeavesJoiningAndCjkTextAlone) {
  const std::string epub = book(
      "<p>\xD8\xB3\xD9\x84\xD8\xA7\xD9\x85 \xD8\xB9\xD9\x84\xD9\x8A\xD9\x83\xD9\x85</p>"
      "<p>\xE0\xA4\xB9\xE0\xA4\xBF\xE0\xA4\xA8\xE0\xA5\x8D\xE0\xA4\xA6\xE0\xA5\x80 \xE0\xA4\xB9\xE0\xA5\x88</p>"
      "<p>\xE4\xB8\xAD\xE6\x96\x87\xEF\xBC\x8C\xE6\x97\xA5\xE6\x9C\xAC\xE3\x80\x82</p>");
  const std::string plain = dump(epub, with(kWord, kLetter));
  EXPECT_EQ(plain, dump(epub, with(kWord, 0)));
  EXPECT_EQ(plain, dump(epub, with(kWord, kLetterSpacingSteps - 1)));
  EXPECT_NE(plain, dump(epub, with(0, kLetter))) << "Word Spacing moves the words of Arabic and Hindi";
}

TEST_F(TextSpacingLayout, TextThatKeepsItsSpacesKeepsItsColumns) {
  const std::string epub =
      book("<pre>int  a = 1;\n    b += 22;</pre><p style=\"white-space: pre-wrap\">one  two   three</p>");
  const std::string plain = dump(epub, with(kWord, kLetter));
  EXPECT_EQ(plain, dump(epub, with(0, 0)));
  EXPECT_EQ(plain, dump(epub, with(kWordSpacingSteps - 1, kLetterSpacingSteps - 1)));
}

// A column's characters keep their cells; its word gaps follow Word Spacing.
TEST_F(TextSpacingLayout, DownAColumnOnlyTheWordGapsMove) {
  const std::string epub = book("<p>\xE7\xB8\xA6\xE6\x9B\xB8\xE3\x81\x8D one two \xE6\x96\x87</p>");
  const auto vertical = [](const uint8_t word, const uint8_t letter) {
    pipeline_harness::Profile p = with(word, letter);
    p.verticalText = VerticalText::On;
    return p;
  };
  const std::string plain = dump(epub, vertical(kWord, kLetter));
  EXPECT_EQ(plain, dump(epub, vertical(kWord, 0)));
  EXPECT_EQ(plain, dump(epub, vertical(kWord, kLetterSpacingSteps - 1)));
  EXPECT_NE(plain, dump(epub, vertical(kWordSpacingSteps - 1, kLetter)));
}

// Where a line may break after a dash, two letters meet all the same: they are spaced, and the space is not taken for
// the gap between a Chinese and a Latin character, which a full line may narrow.
TEST_F(TextSpacingLayout, TheLettersOnTheTwoSidesOfADashAreSpaced) {
  const std::string epub = book("<p>word\xE2\x80\x94word</p>");
  const std::vector<Line> plain = linesOf(epub, with(kWord, kLetter));
  const std::vector<Line> lines = linesOf(epub, with(kWord, kLetterSpacingSteps - 1));
  ASSERT_EQ(1u, lines.size());
  ASSERT_EQ(2u, lines[0].words.size());
  EXPECT_EQ(0, plain[0].words[1].x - plain[0].words[0].end());
  EXPECT_EQ(letters("ab", 10), lines[0].words[1].x - lines[0].words[0].end());
}

// The page draws each word with the space it was measured with.
TEST_F(TextSpacingLayout, TheWordsAreDrawnWithTheirSpace) {
  const std::string epub = book("<p>alpha <b>beta</b> <small>gamma</small></p>");
  const std::string cache = (work / "drawn").string();
  ASSERT_TRUE(pipeline_harness::forEachPage(epub, cache, with(kWord, kLetterSpacingSteps - 1),
                                            [](int, const Section&, const Page& page, GfxRenderer& r) {
                                              std::vector<GfxRenderer::TextDraw> draws;
                                              r.textDraws = &draws;
                                              page.render(r, 1, 0, 0);
                                              r.textDraws = nullptr;
                                              EXPECT_EQ(3u, draws.size());
                                              for (const GfxRenderer::TextDraw& draw : draws)
                                                EXPECT_EQ(stub_letter_spacing::fp(18, 10), draw.spacingFP);
                                            }));
}

// A table's columns are made for its words as the layout then sets them: at the widest settings no word of a table that
// has room for all of them is cut.
TEST_F(TextSpacingLayout, ATableColumnHoldsItsSpacedWords) {
  const std::string epub = book("<table><tr><td>extraordinary</td><td>a</td><td>200" + std::string(kNbsp) +
                                "km</td></tr><tr><td>re<b>mark</b>able</td><td>b</td><td>two words</td></tr></table>");
  for (const uint8_t letter : {uint8_t{0}, uint8_t{6}, uint8_t{10}}) {
    for (const uint8_t word : {uint8_t{0}, uint8_t{8}}) {
      SCOPED_TRACE(std::string(wordSpacingLabel(word)) + " " + letterSpacingLabel(letter));
      // The narrowest page on which the three columns fit: found from above, and every word whole there.
      pipeline_harness::Profile profile = with(word, letter);
      profile.hyphenationEnabled = true;
      profile.viewportWidth = 330;
      std::string all;
      for (const Line& line : linesOf(epub, profile)) {
        for (const Word& w : line.words) all += w.text + "|";
      }
      EXPECT_NE(all.find("extraordinary|"), std::string::npos) << all;
      EXPECT_NE(all.find("re|mark|able|"), std::string::npos) << all;
      EXPECT_NE(all.find("200| |km|"), std::string::npos) << all;
    }
  }
}
