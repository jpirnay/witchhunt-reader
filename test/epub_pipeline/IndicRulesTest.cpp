// Upstream's rules for Indic words on the page, which Arabic and Myanmar words follow too: bionic reading does not
// split one (each half would shape on its own), and no drop cap is captured from such text (it draws codepoint by
// codepoint, which would split the cluster). Each case lays a one-chapter book out through the host pipeline and reads
// the first page back.
#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include "Epub/Page.h"
#include "Epub/Section.h"
#include "Epub/blocks/TextBlock.h"
#include "GfxRenderer.h"
#include "PipelineRunner.h"
#include "SyntheticBook.h"
#include "test/shims/HostTempDir.h"

namespace fs = std::filesystem;

namespace {

struct Word {
  std::string text;
  bool bold;
};

struct FirstPage {
  std::vector<Word> words;  // every word of every line, in order
  int dropCaps = 0;
};

struct IndicRules : testing::Test {
  fs::path work;

  void SetUp() override {
    work =
        hostTempDir() / (std::string("indic_rules_") + testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  FirstPage firstPage(const std::string& body, const bool bionic) {
    syntheticBook(work, 0, body);
    pipeline_harness::Profile profile;
    profile.viewportWidth = 1600;
    profile.bionicReadingEnabled = bionic;
    FirstPage result;
    bool seen = false;
    const bool ok = pipeline_harness::forEachPage(
        (work / "book0.epub").string(), (work / "pages0").string(), profile,
        [&](int, const Section&, const Page& page, GfxRenderer&) {
          if (seen) return;
          seen = true;
          for (const auto& element : page.elements) {
            if (element->getTag() != TAG_PageLine) continue;
            const TextBlock& block = *static_cast<const PageLine&>(*element).getBlock();
            // A drop cap is a line of its own, set larger than the text.
            if (block.getRenderStyle().fontSizeMultiplier > TextScale()) ++result.dropCaps;
            for (uint16_t i = 0; i < block.wordCount(); ++i) {
              result.words.push_back({block.wordText(i), (block.wordStyle(i) & EpdFontFamily::BOLD) != 0});
            }
          }
        });
    EXPECT_TRUE(ok);
    return result;
  }
};

// Each page's words and its footnotes' numbers, for a one-chapter book of `body`.
struct PageText {
  std::vector<std::string> words;
  std::vector<std::string> footnotes;
};

std::vector<PageText> pagesOf(const fs::path& work, const int index, const std::string& body) {
  syntheticBook(work, index, body);
  pipeline_harness::Profile profile;
  std::vector<PageText> pages;
  const std::string tag = std::to_string(index);
  const bool ok =
      pipeline_harness::forEachPage((work / ("book" + tag + ".epub")).string(), (work / ("pages" + tag)).string(),
                                    profile, [&](int, const Section&, const Page& page, GfxRenderer&) {
                                      PageText& text = pages.emplace_back();
                                      for (const auto& element : page.elements) {
                                        if (element->getTag() != TAG_PageLine) continue;
                                        const TextBlock& block = *static_cast<const PageLine&>(*element).getBlock();
                                        for (uint16_t i = 0; i < block.wordCount(); ++i)
                                          text.words.emplace_back(block.wordText(i));
                                      }
                                      for (const auto& footnote : page.footnotes)
                                        text.footnotes.emplace_back(footnote.number);
                                    });
  EXPECT_TRUE(ok);
  return pages;
}

const std::string kFiller =
    " of this opening paragraph wraps beside a drop cap, line after line, until the cap is passed and the text "
    "goes on for a good while longer so that two full lines are filled before the paragraph ends.";

}  // namespace

TEST_F(IndicRules, BionicReadingLeavesAShapedScriptWordWhole) {
  // A pure Indic word has no Latin span to bold; the third word does, and is the one bionic reading would cut.
  const FirstPage page = firstPage("<p>हिन्दी reading readingहिन्दी</p>", true);
  ASSERT_EQ(4u, page.words.size());
  EXPECT_EQ("हिन्दी", page.words[0].text);
  EXPECT_FALSE(page.words[0].bold);
  EXPECT_EQ("read", page.words[1].text);
  EXPECT_TRUE(page.words[1].bold);
  EXPECT_EQ("ing", page.words[2].text);
  EXPECT_FALSE(page.words[2].bold);
  EXPECT_EQ("readingहिन्दी", page.words[3].text);
  EXPECT_FALSE(page.words[3].bold);
}

TEST_F(IndicRules, NoDropCapIsCapturedIntoAnIndicLetter) {
  const FirstPage indic =
      firstPage("<p><span style=\"float: left; font-size: 3em\">हि</span>न्दी" + kFiller + "</p>", false);
  EXPECT_EQ(0, indic.dropCaps);
  ASSERT_FALSE(indic.words.empty());
  EXPECT_EQ("हिन्दी", indic.words[0].text);

  // The same markup over a Latin letter still takes its drop cap.
  fs::remove_all(work);
  fs::create_directories(work);
  const FirstPage latin =
      firstPage("<p><span style=\"float: left; font-size: 3em\">T</span>his" + kFiller + "</p>", false);
  EXPECT_EQ(1, latin.dropCaps);
}

TEST_F(IndicRules, AFootnoteAfterMergedWordsStaysOnItsAnchorsPage) {
  // A style change inside a syllable (हिन्द<b>ी</b>) cuts the parser's word in two, and layout merges the parts back
  // (deviation 7). A footnote's anchor is placed by the tokens the parser added, so a line counts a merged token as
  // its parts: the same text unsplit pages the same, footnotes included, and each footnote is on the page that draws
  // its anchor, the last line of a page as well.
  const auto body = [](const bool split) {
    std::string paragraph = "<p>";
    for (int i = 1; i <= 600; ++i) {
      paragraph += split ? "हिन्द<b>ी</b>" : "हिन्दी";
      if (i % 5 == 0) paragraph += " <a href=\"#f" + std::to_string(i) + "\">" + std::to_string(i) + "</a>";
      paragraph += " ";
    }
    return paragraph + "</p>";
  };
  const std::vector<PageText> whole = pagesOf(work, 0, body(false));
  const std::vector<PageText> split = pagesOf(work, 1, body(true));
  ASSERT_GT(whole.size(), 2u);
  ASSERT_EQ(whole.size(), split.size());
  for (size_t p = 0; p < whole.size(); ++p) {
    EXPECT_EQ(whole[p].words, split[p].words) << "page " << p;
    EXPECT_EQ(whole[p].footnotes, split[p].footnotes) << "page " << p;
    for (const std::string& number : split[p].footnotes) {
      EXPECT_NE(std::find(split[p].words.begin(), split[p].words.end(), number), split[p].words.end())
          << "footnote " << number << " on page " << p;
    }
  }
}

// Arabic, PR 4b: the same rules.
TEST_F(IndicRules, BionicReadingLeavesAnArabicWordWhole) {
  const FirstPage page = firstPage("<p>\u0643\u062A\u0627\u0628\u0627\u0646 reading</p>", true);
  ASSERT_EQ(3u, page.words.size());
  EXPECT_EQ("\u0643\u062A\u0627\u0628\u0627\u0646", page.words[0].text);
  EXPECT_FALSE(page.words[0].bold);
  EXPECT_EQ("read", page.words[1].text);
  EXPECT_TRUE(page.words[1].bold);
}

TEST_F(IndicRules, ADropCapOverAnArabicLetterIsAbandoned) {
  const FirstPage arabic = firstPage(
      "<p><span style=\"float: left; font-size: 3em\">\u0643</span>\u062A\u0627\u0628" + kFiller + "</p>", false);
  EXPECT_EQ(0, arabic.dropCaps);
  ASSERT_FALSE(arabic.words.empty());
  EXPECT_EQ("\u0643\u062A\u0627\u0628", arabic.words[0].text);
}

// Myanmar, the Myanmar design's PR 2: the same rules. A Myanmar word mixed with Latin is not cut either.
TEST_F(IndicRules, BionicReadingLeavesAMyanmarWordWhole) {
  const FirstPage page = firstPage("<p>မြန်မာ reading readingမာ</p>", true);
  ASSERT_EQ(4u, page.words.size());
  EXPECT_EQ("မြန်မာ", page.words[0].text);
  EXPECT_FALSE(page.words[0].bold);
  EXPECT_EQ("read", page.words[1].text);
  EXPECT_TRUE(page.words[1].bold);
  EXPECT_EQ("readingမာ", page.words[3].text);
  EXPECT_FALSE(page.words[3].bold);
}

TEST_F(IndicRules, ADropCapOverAMyanmarLetterIsAbandoned) {
  // Its e is drawn before the ka a drop cap would take alone.
  const FirstPage myanmar =
      firstPage("<p><span style=\"float: left; font-size: 3em\">က</span>ောင်း" + kFiller + "</p>", false);
  EXPECT_EQ(0, myanmar.dropCaps);
  ASSERT_FALSE(myanmar.words.empty());
  EXPECT_EQ("ကောင်း", myanmar.words[0].text);
}

// The SAX parser flushes its text every 256 bytes. A letter cut there is read whole, so no drop cap is captured from
// its first bytes: the leading line breaks, which a drop cap skips, move the cut through the Arabic letter's 2 bytes
// and the Myanmar one's 3.
TEST_F(IndicRules, NoDropCapIsCapturedFromALetterCutByAChunkBoundary) {
  const struct {
    std::string cap;
    std::string rest;
  } words[] = {{"\u0643", "\u062A\u0627\u0628"}, {"က", "ောင်း"}};
  for (const auto& word : words) {
    for (int n = 253; n <= 256; ++n) {
      const std::string breaks(static_cast<size_t>(n), '\n');
      const FirstPage page = firstPage("<p><span style=\"float: left; font-size: 3em\">" + breaks + word.cap +
                                           "</span>" + word.rest + kFiller + "</p>",
                                       false);
      EXPECT_EQ(0, page.dropCaps) << word.cap << " n=" << n;
      ASSERT_FALSE(page.words.empty());
      EXPECT_EQ(word.cap + word.rest, page.words[0].text) << word.cap << " n=" << n;
      fs::remove_all(work);
      fs::create_directories(work);
    }
  }
}
