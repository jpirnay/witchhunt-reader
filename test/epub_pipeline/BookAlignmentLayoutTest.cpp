// How far the reader's Paragraph Alignment setting reaches into a book's own text-align.
//
// Project Hail Mary marks its section breaks with a centered em dash:
//
//   .transition1 { text-align: center; ... }
//   <div class="transition1">—</div>
//
// Under Justified, the default, the setting replaced every block's alignment, so the dash sat at the left margin.
//
// What has to hold:
//   1. The setting decides running text: a book's left and justify give way to it.
//   2. What the book centers, or sets to the end side, stays there.
//   3. The end side follows the text's direction: right is how Arabic and Hebrew text runs, so there it gives way.
//   4. Under the book's own alignment, all of it stands, as before.
//   5. With the book's styles off, none of it does.
//   6. text-align is inherited: a block takes it from what it stands in, never from the block before it.
#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <vector>

#include "Epub.h"
#include "Epub/Page.h"
#include "Epub/Section.h"
#include "GfxRenderer.h"
#include "StoredZipWriter.h"
#include "test/shims/HostTempDir.h"

namespace fs = std::filesystem;

namespace {

constexpr uint8_t kJustified = 0;
constexpr uint8_t kLeft = 1;
constexpr uint8_t kBooksOwn = 4;

struct BookAlignmentFixture : testing::Test {
  fs::path work;

  void SetUp() override {
    work = hostTempDir() /
           (std::string("epub_bookalign_") + testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  std::string makeBook(const std::string& css, const std::string& body, const std::string& language) {
    test_zip::StoredZipWriter zip;
    zip.add("mimetype", "application/epub+zip");
    zip.add("META-INF/container.xml",
            "<?xml version=\"1.0\"?>\n<container version=\"1.0\" "
            "xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">\n<rootfiles><rootfile "
            "full-path=\"content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles>\n</container>\n");
    zip.add("content.opf",
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<package xmlns=\"http://www.idpf.org/2007/opf\" "
            "version=\"3.0\" unique-identifier=\"id\">\n<metadata "
            "xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:identifier id=\"id\">bookalign</dc:identifier>"
            "<dc:title>Book alignment</dc:title><dc:language>" +
                language +
                "</dc:language></metadata>\n<manifest>\n"
                "<item id=\"c\" href=\"chapter.xhtml\" media-type=\"application/xhtml+xml\"/>\n"
                "<item id=\"s\" href=\"style.css\" media-type=\"text/css\"/>\n"
                "</manifest>\n<spine><itemref idref=\"c\"/></spine>\n</package>\n");
    zip.add("style.css", css);
    zip.add("chapter.xhtml",
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\">"
            "<head><title>C</title><link rel=\"stylesheet\" type=\"text/css\" href=\"style.css\"/></head><body>\n" +
                body + "\n</body></html>\n");
    const std::string path = (work / "bookalign.epub").string();
    zip.write(path);
    return path;
  }

  // How many rules the chapter draws, through the rule cache a real book goes through.
  int rulesDrawn(const std::string& css, const std::string& body, const bool embeddedStyle = true) {
    auto epub = std::make_shared<Epub>(makeBook(css, body, "en"), (work / "cache").string());
    EXPECT_TRUE(epub->load(true));
    Section::BuildParams params;
    params.viewportWidth = 480;
    params.viewportHeight = 800;
    params.lineCompression = TextScale();
    params.embeddedStyle = embeddedStyle;
    GfxRenderer renderer;
    Section section(epub, 0, renderer);
    EXPECT_TRUE(section.createSectionFile(params, {}, /*skipEviction=*/true));
    EXPECT_TRUE(section.loadSectionFile(params));
    int rules = 0;
    for (uint16_t p = 0; p < section.pageCount; ++p) {
      section.currentPage = p;
      const auto page = section.loadPageFromSectionFile();
      if (!page) continue;
      for (const auto& el : page->elements) rules += el->getTag() == TAG_PageHR ? 1 : 0;
    }
    return rules;
  }

  // How far the chapter's second text line sits below its first, on the first page.
  int lineGap(const std::string& css, const std::string& body) {
    auto epub = std::make_shared<Epub>(makeBook(css, body, "en"), (work / "cache").string());
    EXPECT_TRUE(epub->load(true));
    Section::BuildParams params;
    params.viewportWidth = 480;
    params.viewportHeight = 800;
    params.lineCompression = TextScale();
    params.embeddedStyle = true;
    GfxRenderer renderer;
    Section section(epub, 0, renderer);
    EXPECT_TRUE(section.createSectionFile(params, {}, /*skipEviction=*/true));
    EXPECT_TRUE(section.loadSectionFile(params));
    section.currentPage = 0;
    const auto page = section.loadPageFromSectionFile();
    EXPECT_TRUE(page);
    std::vector<int> tops;
    for (const auto& el : page->elements) {
      if (el->getTag() != TAG_PageLine) continue;
      if (static_cast<const PageLine&>(*el).getBlock()->wordCount() != 0) tops.push_back(el->yPos);
    }
    EXPECT_EQ(2u, tops.size());
    return tops.size() == 2 ? tops[1] - tops[0] : 0;
  }

  struct Line {
    std::string word;  // its first
    CssTextAlign alignment;
    bool bodySize;
    int x;
  };

  // The text lines of the chapter's first page.
  std::vector<Line> lines(const std::string& body, const uint8_t paragraphAlignment = kJustified,
                          const std::string& css = "", const bool embeddedStyle = true) {
    auto epub = std::make_shared<Epub>(makeBook(css, body, "en"), (work / "cache").string());
    EXPECT_TRUE(epub->load(true));
    Section::BuildParams params;
    params.viewportWidth = 480;
    params.viewportHeight = 800;
    params.lineCompression = TextScale();
    params.embeddedStyle = embeddedStyle;
    params.paragraphAlignment = paragraphAlignment;
    GfxRenderer renderer;
    Section section(epub, 0, renderer);
    EXPECT_TRUE(section.createSectionFile(params, {}, /*skipEviction=*/true));
    EXPECT_TRUE(section.loadSectionFile(params));
    section.currentPage = 0;
    std::vector<Line> out;
    const auto page = section.loadPageFromSectionFile();
    EXPECT_TRUE(page);
    if (!page) return out;
    for (const auto& el : page->elements) {
      if (el->getTag() != TAG_PageLine) continue;
      const TextBlock& block = *static_cast<const PageLine&>(*el).getBlock();
      if (block.wordCount() == 0) continue;
      const auto style = block.getRenderStyle();
      out.push_back({block.wordText(0), style.alignment, style.fontSizeMultiplier.isOne() && style.headingFontId == 0,
                     el->xPos + block.wordXpos(0)});
    }
    return out;
  }

  // The one line that starts with `word`.
  static Line lineOf(const std::vector<Line>& lines, const std::string& word) {
    for (const Line& line : lines) {
      if (line.word == word) return line;
    }
    ADD_FAILURE() << "no line starts with " << word;
    return {};
  }

  // The alignment of the chapter's first text line.
  CssTextAlign firstLine(const std::string& css, const std::string& body, const uint8_t paragraphAlignment,
                         const bool embeddedStyle = true, const std::string& language = "en") {
    auto epub = std::make_shared<Epub>(makeBook(css, body, language), (work / "cache").string());
    EXPECT_TRUE(epub->load(true));
    Section::BuildParams params;
    params.viewportWidth = 480;
    params.viewportHeight = 800;
    params.lineCompression = TextScale();
    params.embeddedStyle = embeddedStyle;
    params.paragraphAlignment = paragraphAlignment;
    GfxRenderer renderer;
    Section section(epub, 0, renderer);
    EXPECT_TRUE(section.createSectionFile(params, {}, /*skipEviction=*/true));
    EXPECT_TRUE(section.loadSectionFile(params));
    section.currentPage = 0;
    const auto page = section.loadPageFromSectionFile();
    EXPECT_TRUE(page);
    for (const auto& el : page->elements) {
      if (el->getTag() != TAG_PageLine) continue;
      const TextBlock& block = *static_cast<const PageLine&>(*el).getBlock();
      if (block.wordCount() != 0) return block.getRenderStyle().alignment;
    }
    ADD_FAILURE() << "no text line";
    return CssTextAlign::None;
  }
};

}  // namespace

TEST_F(BookAlignmentFixture, TheBooksCenteredBlockStaysCenteredUnderJustified) {
  EXPECT_EQ(CssTextAlign::Center, firstLine(".brk { text-align: center; }", "<div class=\"brk\">—</div>", kJustified));
}

TEST_F(BookAlignmentFixture, TheBooksCenteredBlockStaysCenteredUnderLeft) {
  EXPECT_EQ(CssTextAlign::Center, firstLine(".brk { text-align: center; }", "<p class=\"brk\">Alpha</p>", kLeft));
}

TEST_F(BookAlignmentFixture, TheBooksRightAlignedBlockStaysThere) {
  EXPECT_EQ(CssTextAlign::Right, firstLine(".sig { text-align: right; }", "<p class=\"sig\">Alpha</p>", kJustified));
}

TEST_F(BookAlignmentFixture, RunningTextFollowsTheSetting) {
  EXPECT_EQ(CssTextAlign::Justify, firstLine("p { text-align: left; }", "<p>Alpha</p>", kJustified));
  EXPECT_EQ(CssTextAlign::Left, firstLine("p { text-align: justify; }", "<p>Alpha</p>", kLeft));
}

TEST_F(BookAlignmentFixture, RightIsRunningTextInARightToLeftBook) {
  EXPECT_EQ(CssTextAlign::Justify,
            firstLine("p { text-align: right; }", "<p>\xD7\x90\xD7\x91</p>", kJustified, true, "he"));
}

TEST_F(BookAlignmentFixture, LeftIsTheEndSideInARightToLeftBook) {
  EXPECT_EQ(CssTextAlign::Left,
            firstLine("p { text-align: left; }", "<p>\xD7\x90\xD7\x91</p>", kJustified, true, "he"));
}

TEST_F(BookAlignmentFixture, UnderTheBooksOwnAlignmentAllOfItStands) {
  EXPECT_EQ(CssTextAlign::Left, firstLine("p { text-align: left; }", "<p>Alpha</p>", kBooksOwn));
  EXPECT_EQ(CssTextAlign::Center, firstLine("p { text-align: center; }", "<p>Alpha</p>", kBooksOwn));
}

TEST_F(BookAlignmentFixture, WithTheBooksStylesOffNoneOfItStands) {
  EXPECT_EQ(CssTextAlign::Justify, firstLine(".brk { text-align: center; }", "<div class=\"brk\">—</div>", kJustified,
                                             /*embeddedStyle=*/false));
}

// A rule or a table lays the block before it out and keeps it, empty, for the paragraph after it to merge into. That
// paragraph took the heading's alignment, after a rule its size too, and a paragraph's text-indent.
TEST_F(BookAlignmentFixture, AParagraphAfterARuleOrATableTakesNothingFromTheBlockBefore) {
  for (const char* between : {"<hr/>", "<hr/><hr/>", "<table><tr><td>a</td><td>b</td></tr></table>"}) {
    for (const char* before :
         {"<h2>Title</h2>", "<h2 style=\"text-align: left\">Title</h2>", "<p style=\"text-align: center\">Title</p>",
          "<div style=\"text-align: right\"><p>Title</p></div>", "<p style=\"font-size: 1.5em\">Title</p>",
          "<p style=\"text-indent: 3em\">Title</p>"}) {
      SCOPED_TRACE(std::string(before) + between);
      const auto page = lines(std::string(before) + between + "<p>Alpha</p><p>Bravo</p>");
      const Line alpha = lineOf(page, "Alpha");
      const Line bravo = lineOf(page, "Bravo");
      EXPECT_EQ(CssTextAlign::Justify, alpha.alignment);
      EXPECT_TRUE(alpha.bodySize);
      EXPECT_EQ(bravo.x, alpha.x);
    }
  }
}

TEST_F(BookAlignmentFixture, AParagraphAfterARuleOrATableKeepsTheAlignmentAroundIt) {
  for (const char* between : {"<hr/>", "<table><tr><td>a</td><td>b</td></tr></table>"}) {
    for (const char* open : {"<div style=\"text-align: center\">", "<center>"}) {
      SCOPED_TRACE(std::string(open) + between);
      const std::string close = open[1] == 'd' ? "</div>" : "</center>";
      const auto page = lines(std::string(open) + "<p>Title</p>" + between + "<p>Alpha</p>" + close + "<p>Bravo</p>");
      EXPECT_EQ(CssTextAlign::Center, lineOf(page, "Alpha").alignment);
      EXPECT_EQ(CssTextAlign::Justify, lineOf(page, "Bravo").alignment);
      // Loose text too, which no block of its own starts.
      const auto loose = lines(std::string(open) + "Title" + between + "Alpha" + close + "<p>Bravo</p>");
      EXPECT_EQ(CssTextAlign::Center, lineOf(loose, "Alpha").alignment);
      EXPECT_EQ(CssTextAlign::Justify, lineOf(loose, "Bravo").alignment);
    }
  }
}

TEST_F(BookAlignmentFixture, TextAfterARuleInAHeadingIsStillTheHeadings) {
  const auto page = lines("<h2>Title<hr/>Alpha</h2><p>Bravo</p>");
  EXPECT_EQ(CssTextAlign::Center, lineOf(page, "Alpha").alignment);
  EXPECT_FALSE(lineOf(page, "Alpha").bodySize);
  EXPECT_EQ(CssTextAlign::Justify, lineOf(page, "Bravo").alignment);
  EXPECT_TRUE(lineOf(page, "Bravo").bodySize);
}

// Only the first block did: it merged into the empty block of the element around it.
TEST_F(BookAlignmentFixture, EveryBlockInACenteredElementIsCentered) {
  const auto page = lines(
      "<div "
      "class=\"c\"><p>Alpha</p><p>Bravo</p><div><p>Charlie</p><p>Delta</p></div><blockquote>Echo</blockquote></div>"
      "<p>Foxtrot</p><section class=\"c\"><p>Golf</p><p>Hotel</p></section><p>India</p>",
      kJustified, ".c { text-align: center; }");
  for (const char* word : {"Alpha", "Bravo", "Charlie", "Delta", "Echo", "Golf", "Hotel"}) {
    EXPECT_EQ(CssTextAlign::Center, lineOf(page, word).alignment) << word;
  }
  for (const char* word : {"Foxtrot", "India"}) {
    EXPECT_EQ(CssTextAlign::Justify, lineOf(page, word).alignment) << word;
  }
}

TEST_F(BookAlignmentFixture, ABlocksOwnAlignmentBeatsTheOneAroundIt) {
  const char* body = "<div style=\"text-align: center\"><p>Alpha</p><p style=\"text-align: left\">Bravo</p></div>";
  EXPECT_EQ(CssTextAlign::Left, lineOf(lines(body, kBooksOwn), "Bravo").alignment);
  EXPECT_EQ(CssTextAlign::Justify, lineOf(lines(body, kJustified), "Bravo").alignment);
}

TEST_F(BookAlignmentFixture, AnInheritedLeftOrJustifyGivesWayToTheSetting) {
  const char* body = "<div style=\"text-align: justify\"><p>Alpha</p><p>Bravo</p></div>";
  EXPECT_EQ(CssTextAlign::Left, lineOf(lines(body, kLeft), "Bravo").alignment);
  EXPECT_EQ(CssTextAlign::Justify, lineOf(lines(body, kBooksOwn), "Bravo").alignment);
  EXPECT_EQ(
      CssTextAlign::Left,
      lineOf(lines("<div style=\"text-align: left\"><p>Alpha</p><p>Bravo</p></div>", kBooksOwn), "Bravo").alignment);
}

TEST_F(BookAlignmentFixture, AHeadingTakesNoAlignmentFromAround) {
  const auto page = lines("<div style=\"text-align: right\"><h2>Alpha</h2><p>Bravo</p></div>");
  EXPECT_EQ(CssTextAlign::Center, lineOf(page, "Alpha").alignment);
  EXPECT_EQ(CssTextAlign::Right, lineOf(page, "Bravo").alignment);
}

// As in a browser, whatever stands before the table. It was centered below a heading only, whose alignment it took.
TEST_F(BookAlignmentFixture, ATablesCaptionIsCenteredUnlessTheBookSaysOtherwise) {
  const std::string table = "<table><caption>Alpha</caption><tr><td>x</td></tr></table><p>Bravo</p>";
  for (const char* before : {"<h2>H</h2>", "<p>P</p>", ""}) {
    const auto page = lines(before + table);
    EXPECT_EQ(CssTextAlign::Center, lineOf(page, "Alpha").alignment) << before;
    EXPECT_EQ(CssTextAlign::Justify, lineOf(page, "Bravo").alignment) << before;
  }
  const char* css = "caption { text-align: left; }";
  EXPECT_EQ(CssTextAlign::Left, lineOf(lines(table, kBooksOwn, css), "Alpha").alignment);
  EXPECT_EQ(CssTextAlign::Justify, lineOf(lines(table, kJustified, css), "Alpha").alignment);
}

// Project Hail Mary's section break: the <hr> is structure, the dash is what shows.
TEST_F(BookAlignmentFixture, ARuleTheBookStripsOfItsBorderIsNotDrawn) {
  const char* css =
      ".transition { color: gray; display: block; height: 2px; margin: 0; border: currentColor none medium; }";
  EXPECT_EQ(0, rulesDrawn(css, "<p>Alpha</p><hr class=\"transition\"/><p>Bravo</p>"));
}

TEST_F(BookAlignmentFixture, APlainRuleIsDrawn) { EXPECT_EQ(1, rulesDrawn("", "<p>Alpha</p><hr/><p>Bravo</p>")); }

TEST_F(BookAlignmentFixture, ARuleThatALaterSelectorPaintsIsDrawn) {
  EXPECT_EQ(1, rulesDrawn("hr { border: 0; } hr.sep { height: 1px; background: #000; }",
                          "<p>Alpha</p><hr class=\"sep\"/><p>Bravo</p>"));
}

TEST_F(BookAlignmentFixture, WithTheBooksStylesOffTheRuleIsDrawn) {
  EXPECT_EQ(1, rulesDrawn("hr { border: none; }", "<p>Alpha</p><hr/><p>Bravo</p>", /*embeddedStyle=*/false));
}

// A rule the book strips of its border still has its box: a scene break that is a blank as tall as the book makes it
// (issue #1081). The stub's em is 18 px.
namespace {
constexpr const char* kResetCss =
    "address, blockquote, dd, div, dl, dt, h1, h2, h3, h4, h5, h6, hr, li, ol, p, pre, ul { font-size: 1em; "
    "font-style: inherit; font-weight: inherit; line-height: inherit; margin: 0; padding: 0; text-indent: 0; }\n";
constexpr const char* kTwoParagraphs = "<p>Alpha</p><p>Bravo</p>";
constexpr const char* kSceneBreak = "<p>Alpha</p><hr/><p>Bravo</p>";
}  // namespace

TEST_F(BookAlignmentFixture, ABorderlessRuleKeepsTheHeightTheBookGivesIt) {
  const std::string reset = kResetCss;
  const int noBreak = lineGap(reset, kTwoParagraphs);
  const std::string css = reset + "hr { width: 0; margin: 0; height: 2.5em; border: none; background: none; }";
  EXPECT_EQ(0, rulesDrawn(css, kSceneBreak));
  EXPECT_EQ(noBreak + 45, lineGap(css, kSceneBreak));
}

TEST_F(BookAlignmentFixture, ABorderlessRuleKeepsItsMarginsAndPadding) {
  const std::string reset = kResetCss;
  const int noBreak = lineGap(reset, kTwoParagraphs);
  EXPECT_EQ(noBreak + 18 + 9 + 18 + 9 + 18,
            lineGap(reset + "hr { border: none; height: 1em; padding: 0.5em 0; margin: 1em 0; }", kSceneBreak));
}

// Its margins meet the paragraphs' as a browser's do: each side the larger of the two that touch.
TEST_F(BookAlignmentFixture, ABorderlessRulesMarginsCollapseWithTheParagraphs) {
  const std::string css = std::string(kResetCss) + "p { margin: 2em 0; }\n";
  const int noBreak = lineGap(css, kTwoParagraphs);  // the paragraphs' 36 px margins collapse into one
  EXPECT_EQ(noBreak - 36 + 36 + 18 + 36,
            lineGap(css + "hr { border: none; height: 1em; margin: 1em 0; }", kSceneBreak));
}

// With no height its two margins touch, and collapse into one with the paragraphs' too.
TEST_F(BookAlignmentFixture, AnEmptyBorderlessRulesMarginsCollapseThroughIt) {
  const std::string reset = kResetCss;
  EXPECT_EQ(lineGap(reset, kTwoParagraphs) + 18, lineGap(reset + "hr { border: none; margin: 1em 0; }", kSceneBreak));
  const std::string spaced = reset + "p { margin: 2em 0; }\n";
  EXPECT_EQ(lineGap(spaced, kTwoParagraphs), lineGap(spaced + "hr { border: none; margin: 1em 0; }", kSceneBreak));
}

TEST_F(BookAlignmentFixture, ABorderlessRuleTheBookGivesNoRoomTakesNone) {
  const std::string reset = kResetCss;
  EXPECT_EQ(lineGap(reset, kTwoParagraphs), lineGap(reset + "hr { border: none; }", kSceneBreak));
}
