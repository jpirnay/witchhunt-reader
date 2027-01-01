// The CSS on <b>, <i>, <u>, <s>, <sup>, <sub> and internal links.
//
//   <b class="sc">Chapter</b>          .sc { font-variant: small-caps }
//   <em class="upright">not</em>       .upright { font-style: normal }
//
// Each of these tags had a branch of its own in the chapter parser, and each copied another part of the
// element's CSS: none read font-variant, <b> skipped font-weight, <i> skipped font-style, and a tag's own bold
// or italic held to its end tag whatever the CSS on it or inside it said. A <span> with the same rule was right.
//
// What has to hold:
//   1. The element's own CSS wins over what the tag does by itself, as on a <span>.
//   2. An element inside a <b> or <i> can set normal weight or style; the tag's own returns after it.
//   3. An underline or a strikethrough goes through what is inside (CSS draws the line of the element that has it),
//      and only the element's own text-decoration takes it off.
//   4. A link stays underlined whatever its CSS says: that is how a reader sees it.
//   5. <sup> and <sub> stay raised and lowered under a stylesheet reset (vertical-align: baseline), which places
//      them by position instead, which we do not read.
//   6. Without CSS, every tag looks as it did.
#include <gtest/gtest.h>

#include <filesystem>
#include <map>
#include <string>

#include "EpdFontFamily.h"
#include "Epub.h"
#include "Epub/Page.h"
#include "Epub/Section.h"
#include "GfxRenderer.h"
#include "SyntheticBook.h"
#include "test/shims/HostTempDir.h"

namespace fs = std::filesystem;

namespace {

constexpr int kRegular = EpdFontFamily::REGULAR;
constexpr int kBold = EpdFontFamily::BOLD;
constexpr int kItalic = EpdFontFamily::ITALIC;
constexpr int kUnderline = EpdFontFamily::UNDERLINE;
constexpr int kStrike = EpdFontFamily::STRIKETHROUGH;
constexpr int kSup = EpdFontFamily::SUP;
constexpr int kSub = EpdFontFamily::SUB;
constexpr int kSmallCaps = EpdFontFamily::SMALL_CAPS;

constexpr const char* kCss =
    ".sc { font-variant: small-caps; }\n.light { font-weight: normal; }\n.heavy { font-weight: bold; }\n"
    ".upright { font-style: normal; }\n.slanted { font-style: italic; }\n.plain { text-decoration: none; }\n"
    ".struck { text-decoration: line-through; }\n.raised { vertical-align: super; }\n"
    ".inh { font-weight: inherit; font-style: inherit; }\n"
    ".reset { vertical-align: baseline; }\n";

struct InlineTagStyleFixture : testing::Test {
  fs::path work;
  int books = 0;

  void SetUp() override {
    work = hostTempDir() /
           (std::string("epub_inlinetag_") + testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  // The style bits of every word of the chapter, keyed by its text (each word is unique).
  std::map<std::string, int> styles(const std::string& body) {
    const std::string doc =
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>C"
        "</title><link rel=\"stylesheet\" type=\"text/css\" href=\"style.css\"/></head><body>\n" +
        body + "\n</body></html>\n";
    auto epub = syntheticBookFromDocument(work, books++, doc, {{"style.css", "text/css", kCss}});
    Section::BuildParams params;
    params.viewportWidth = 480;
    params.viewportHeight = 800;
    params.lineCompression = TextScale();
    params.embeddedStyle = true;
    GfxRenderer renderer;
    Section section(epub, 0, renderer);
    EXPECT_TRUE(section.createSectionFile(params, {}, /*skipEviction=*/true));
    EXPECT_TRUE(section.loadSectionFile(params));
    std::map<std::string, int> out;
    for (uint16_t p = 0; p < section.pageCount; ++p) {
      section.currentPage = p;
      const auto page = section.loadPageFromSectionFile();
      if (!page) continue;
      for (const auto& el : page->elements) {
        if (el->getTag() != TAG_PageLine) continue;
        const TextBlock& block = *static_cast<const PageLine&>(*el).getBlock();
        for (uint16_t w = 0; w < block.wordCount(); ++w) out[block.wordText(w)] = block.wordStyle(w);
      }
    }
    return out;
  }
};

}  // namespace

TEST_F(InlineTagStyleFixture, TagsWithoutCssLookAsTheyDid) {
  const auto s = styles(
      "<p>none <b>bold</b> <strong>strong</strong> <i>ital</i> <em>emph</em> <u>under</u> <ins>insert</ins> "
      "<s>strike</s> <del>delete</del> <sup>raise</sup> <sub>lower</sub> <b>outer <i>both</i> again</b> rest</p>");
  EXPECT_EQ(s.at("none"), kRegular);
  EXPECT_EQ(s.at("bold"), kBold);
  EXPECT_EQ(s.at("strong"), kBold);
  EXPECT_EQ(s.at("ital"), kItalic);
  EXPECT_EQ(s.at("emph"), kItalic);
  EXPECT_EQ(s.at("under"), kUnderline);
  EXPECT_EQ(s.at("insert"), kUnderline);
  EXPECT_EQ(s.at("strike"), kStrike);
  EXPECT_EQ(s.at("delete"), kStrike);
  EXPECT_EQ(s.at("raise"), kSup);
  EXPECT_EQ(s.at("lower"), kSub);
  EXPECT_EQ(s.at("outer"), kBold);
  EXPECT_EQ(s.at("both"), kBold | kItalic);
  EXPECT_EQ(s.at("again"), kBold);
  EXPECT_EQ(s.at("rest"), kRegular);
}

TEST_F(InlineTagStyleFixture, SmallCapsReachEveryTag) {
  const auto s = styles(
      "<p><span class=\"sc\">span</span> <b class=\"sc\">bold</b> <i class=\"sc\">ital</i> <u class=\"sc\">under</u> "
      "<s class=\"sc\">strike</s> <sup class=\"sc\">raise</sup> <a class=\"sc\" href=\"#n\">link</a> rest</p>"
      "<p id=\"n\">note</p>");
  EXPECT_EQ(s.at("span"), kSmallCaps);
  EXPECT_EQ(s.at("bold"), kSmallCaps | kBold);
  EXPECT_EQ(s.at("ital"), kSmallCaps | kItalic);
  EXPECT_EQ(s.at("under"), kSmallCaps | kUnderline);
  EXPECT_EQ(s.at("strike"), kSmallCaps | kStrike);
  EXPECT_EQ(s.at("raise"), kSmallCaps | kSup);
  EXPECT_EQ(s.at("link"), kSmallCaps | kUnderline);
  EXPECT_EQ(s.at("rest"), kRegular);
}

TEST_F(InlineTagStyleFixture, TheElementsOwnWeightAndStyleWin) {
  const auto s = styles(
      "<p><b class=\"light\">bold</b> <strong class=\"light slanted\">strong</strong> <i class=\"upright\">ital</i> "
      "<em class=\"upright heavy\">emph</em> <sup class=\"heavy\">raise</sup> "
      "<a class=\"heavy slanted\" href=\"#n\">link</a></p><p id=\"n\">note</p>");
  EXPECT_EQ(s.at("bold"), kRegular);
  EXPECT_EQ(s.at("strong"), kItalic);
  EXPECT_EQ(s.at("ital"), kRegular);
  EXPECT_EQ(s.at("emph"), kBold);
  EXPECT_EQ(s.at("raise"), kSup | kBold);
  EXPECT_EQ(s.at("link"), kUnderline | kBold | kItalic);
}

TEST_F(InlineTagStyleFixture, AnElementInsideATagCanSetItBack) {
  const auto s = styles(
      "<p><b>one <span class=\"light\">two</span> three</b> <i>four <span class=\"upright\">five</span> six</i> "
      "<i>seven <b class=\"upright\">eight</b> nine</i></p>");
  EXPECT_EQ(s.at("one"), kBold);
  EXPECT_EQ(s.at("two"), kRegular);
  EXPECT_EQ(s.at("three"), kBold);
  EXPECT_EQ(s.at("four"), kItalic);
  EXPECT_EQ(s.at("five"), kRegular);
  EXPECT_EQ(s.at("six"), kItalic);
  EXPECT_EQ(s.at("seven"), kItalic);
  EXPECT_EQ(s.at("eight"), kBold);
  EXPECT_EQ(s.at("nine"), kItalic);
}

TEST_F(InlineTagStyleFixture, AnElementInsideAHeadingCanSetItsWeight) {
  const auto s = styles(
      "<h1>one <span class=\"light\">two</span> <i>three</i> <b>four</b></h1>"
      "<h1 class=\"light\">five <b>six</b> <i>seven</i> <span class=\"heavy\">eight</span></h1><p>nine</p>");
  EXPECT_EQ(s.at("one"), kBold);
  EXPECT_EQ(s.at("two"), kRegular);
  EXPECT_EQ(s.at("three"), kBold | kItalic);
  EXPECT_EQ(s.at("four"), kBold);
  EXPECT_EQ(s.at("five"), kRegular);
  EXPECT_EQ(s.at("six"), kBold);
  EXPECT_EQ(s.at("seven"), kItalic);
  EXPECT_EQ(s.at("eight"), kBold);
  EXPECT_EQ(s.at("nine"), kRegular);
}

// `inherit` asks for what is around the element instead of what the tag does by itself.
TEST_F(InlineTagStyleFixture, InheritTakesTheTagsOwnWeightAndStyleOff) {
  const auto s = styles(
      "<p>one <b class=\"inh\">two</b> <em class=\"inh\">three</em> <b>four <i class=\"inh\">five</i></b> "
      "<i>six <strong class=\"inh\">seven</strong></i></p>");
  EXPECT_EQ(s.at("two"), kRegular);
  EXPECT_EQ(s.at("three"), kRegular);
  EXPECT_EQ(s.at("four"), kBold);
  EXPECT_EQ(s.at("five"), kBold);
  EXPECT_EQ(s.at("six"), kItalic);
  EXPECT_EQ(s.at("seven"), kItalic);
}

TEST_F(InlineTagStyleFixture, OnlyTheElementItselfTakesItsLineOff) {
  const auto s = styles(
      "<p><u class=\"plain\">under</u> <s class=\"plain\">strike</s> <u class=\"struck\">other</u> "
      "<u>one <span class=\"plain\">two</span></u> <s>three <b class=\"plain\">four</b></s> "
      "<a class=\"plain\" href=\"#n\">link</a></p><p id=\"n\">note</p>");
  EXPECT_EQ(s.at("under"), kRegular);
  EXPECT_EQ(s.at("strike"), kRegular);
  EXPECT_EQ(s.at("other"), kStrike);
  EXPECT_EQ(s.at("one"), kUnderline);
  EXPECT_EQ(s.at("two"), kUnderline);
  EXPECT_EQ(s.at("three"), kStrike);
  EXPECT_EQ(s.at("four"), kStrike | kBold);
  EXPECT_EQ(s.at("link"), kUnderline);
}

TEST_F(InlineTagStyleFixture, VerticalAlignOnATagButNoResetOfSup) {
  const auto s = styles(
      "<p><i class=\"raised\">ital</i> <b class=\"raised\">bold</b> <sup class=\"reset\">raise</sup> "
      "<sub class=\"reset\">lower</sub></p>");
  EXPECT_EQ(s.at("ital"), kItalic | kSup);
  EXPECT_EQ(s.at("bold"), kBold | kSup);
  EXPECT_EQ(s.at("raise"), kSup);
  EXPECT_EQ(s.at("lower"), kSub);
}
