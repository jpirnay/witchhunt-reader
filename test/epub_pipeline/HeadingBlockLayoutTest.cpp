// Blocks laid out inside a heading, and <span>s the book's CSS turns into blocks (issue #388).
//
// St. Martin's chapter openers put the number and the title in two spans styled display:block
// inside one <h1>:
//
//   <h1 class="CHAPTER"><span class="CN">10</span><span class="CT">The Tempest</span></h1>
//
// Every reader stacks them, centered. The parser used to decide block-ness by tag name alone,
// so both spans flowed into one line, "10 The Tempest". Laying them out as blocks exposed a
// second gap: only the FIRST block inside a heading inherited its centering and size (it merges
// into the heading's still-empty block); the next started over with the reader's paragraph
// alignment, Justified by default.
//
// What has to hold:
//   1. Every block inside a heading keeps the heading's centering and size, unless the book sets
//      an alignment or a size for the block itself.
//   2. The heading's scope ends with it: the paragraph after it is aligned as a paragraph.
//   3. A <span> styled display:block is a block: its own line, its own margins.
//   4. Its font size is applied once, by its block, not again per word.
//   5. Text after it in the same element resumes on a new line, in that element's style.
//   6. A <span> styled display:inline (or inline-block) stays inline.
//   7. With Hyphenation on, no heading line ends in a hyphen, however its blocks start; the
//      paragraphs around it still hyphenate.
//   8. A heading is bold unless the book gives it another weight. With Embedded Style off it is bold again,
//      whatever the book's sheets and style attributes say.
//   9. A text-align the book sets for a heading stands whatever the reader's Paragraph Alignment: a
//      heading is no running text. A heading without one is centered.
#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "EpdFontFamily.h"
#include "Epub.h"
#include "Epub/Page.h"
#include "Epub/Section.h"
#include "GfxRenderer.h"
#include "PipelineRunner.h"
#include "StoredZipWriter.h"
#include "test/shims/HostTempDir.h"

namespace fs = std::filesystem;

namespace {

struct Line {
  int y;
  CssTextAlign align;
  float mult;
  std::string text;  // the line's words joined by single spaces
  uint8_t firstWordStyle;
  uint8_t firstWordSizePct;
};

struct HeadingBlockLayoutFixture : testing::Test {
  fs::path work;
  bool embeddedStyle = true;  // the reader's Embedded Style setting

  void SetUp() override {
    work = hostTempDir() /
           (std::string("epub_headblock_") + testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  std::string makeBook(const std::string& css, const std::string& body) {
    test_zip::StoredZipWriter zip;
    zip.add("mimetype", "application/epub+zip");
    zip.add("META-INF/container.xml",
            "<?xml version=\"1.0\"?>\n<container version=\"1.0\" "
            "xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">\n<rootfiles><rootfile "
            "full-path=\"content.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles>\n</container>\n");
    zip.add("content.opf",
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<package xmlns=\"http://www.idpf.org/2007/opf\" "
            "version=\"3.0\" unique-identifier=\"id\">\n<metadata "
            "xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:identifier id=\"id\">headblock</dc:identifier>"
            "<dc:title>Heading blocks</dc:title><dc:language>en</dc:language></metadata>\n<manifest>\n"
            "<item id=\"c\" href=\"chapter.xhtml\" media-type=\"application/xhtml+xml\"/>\n"
            "<item id=\"s\" href=\"style.css\" media-type=\"text/css\"/>\n"
            "</manifest>\n<spine><itemref idref=\"c\"/></spine>\n</package>\n");
    zip.add("style.css", "p, h1, h2 { margin: 0; text-indent: 0; }\n" + css);
    zip.add("chapter.xhtml",
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\">"
            "<head><title>C</title><link rel=\"stylesheet\" type=\"text/css\" href=\"style.css\"/></head><body>\n" +
                body + "\n</body></html>\n");
    const std::string path = (work / "headblock.epub").string();
    zip.write(path);
    return path;
  }

  // Every text line of the chapter, in page order. `paragraphAlignment` is the reader setting:
  // 0 = Justified (the default), 4 = the book's own alignment.
  std::vector<Line> layout(const std::string& css, const std::string& body, const uint8_t paragraphAlignment = 0,
                           const bool hyphenation = false, const uint16_t viewportWidth = 480) {
    auto epub = std::make_shared<Epub>(makeBook(css, body), (work / "cache").string());
    EXPECT_TRUE(epub->load(true));
    Section::BuildParams params;
    params.viewportWidth = viewportWidth;
    params.viewportHeight = 800;
    params.lineCompression = TextScale();
    params.embeddedStyle = embeddedStyle;
    params.paragraphAlignment = paragraphAlignment;
    params.hyphenationEnabled = hyphenation;
    GfxRenderer renderer;
    Section section(epub, 0, renderer);
    EXPECT_TRUE(section.createSectionFile(params, {}, /*skipEviction=*/true));
    EXPECT_TRUE(section.loadSectionFile(params));
    std::vector<Line> lines;
    for (uint16_t p = 0; p < section.pageCount; ++p) {
      section.currentPage = p;
      const auto page = section.loadPageFromSectionFile();
      if (!page) continue;
      for (const auto& el : page->elements) {
        if (el->getTag() != TAG_PageLine) continue;
        const TextBlock& block = *static_cast<const PageLine&>(*el).getBlock();
        if (block.wordCount() == 0) continue;
        Line line{el->yPos,
                  block.getRenderStyle().alignment,
                  pipeline_harness::scaleValue(block.getRenderStyle().fontSizeMultiplier),
                  {},
                  static_cast<uint8_t>(block.wordStyle(0)),
                  block.wordSizePct(0)};
        for (uint16_t w = 0; w < block.wordCount(); ++w) {
          if (w > 0) line.text += ' ';
          line.text += block.wordText(w);
        }
        lines.push_back(line);
      }
    }
    return lines;
  }
};

const char* alignName(const CssTextAlign a) {
  switch (a) {
    case CssTextAlign::Justify:
      return "justify";
    case CssTextAlign::Left:
      return "left";
    case CssTextAlign::Center:
      return "center";
    case CssTextAlign::Right:
      return "right";
    case CssTextAlign::None:
      return "none";
    case CssTextAlign::Inherit:
    case CssTextAlign::Start:
    case CssTextAlign::End:
      break;  // markers of the cascade: a laid-out line never carries them
  }
  return "?";
}

}  // namespace

TEST_F(HeadingBlockLayoutFixture, EveryBlockInAHeadingIsCentered) {
  const auto lines = layout("", "<h1><div>Alpha</div><div>Bravo</div></h1><p>Body text</p>");
  ASSERT_EQ(lines.size(), 3u);
  EXPECT_EQ(lines[0].text, "Alpha");
  EXPECT_STREQ(alignName(lines[0].align), "center");
  EXPECT_EQ(lines[1].text, "Bravo");
  EXPECT_STREQ(alignName(lines[1].align), "center") << "the second block in the heading lost its centering";
  EXPECT_EQ(lines[2].text, "Body text");
  EXPECT_STREQ(alignName(lines[2].align), "justify") << "the heading's centering leaked past </h1>";
}

// Under the Justified setting a book's text-align is overridden for paragraphs. A block in a
// heading is heading text, so it stays centered rather than taking the paragraph setting.
TEST_F(HeadingBlockLayoutFixture, BookAlignedBlockInAHeadingStaysCenteredUnderJustified) {
  const auto lines =
      layout("div.cn { text-align: center; }\n", "<h1><div class=\"cn\">Alpha</div><div class=\"cn\">Bravo</div></h1>");
  ASSERT_EQ(lines.size(), 2u);
  EXPECT_STREQ(alignName(lines[0].align), "center");
  EXPECT_STREQ(alignName(lines[1].align), "center");
}

// With the "Book's style" setting the book's own text-align on the block wins, as it does for
// the heading itself.
TEST_F(HeadingBlockLayoutFixture, BooksStyleSettingKeepsTheBlocksOwnAlignment) {
  const auto lines = layout("div.left { text-align: left; }\n",
                            "<h1><div class=\"left\">Alpha</div><div class=\"left\">Bravo</div></h1>",
                            /*paragraphAlignment=*/4);
  ASSERT_EQ(lines.size(), 2u);
  EXPECT_STREQ(alignName(lines[0].align), "left");
  EXPECT_STREQ(alignName(lines[1].align), "left");
}

TEST_F(HeadingBlockLayoutFixture, EveryBlockInAHeadingKeepsTheHeadingSize) {
  const auto lines = layout("", "<h2><div>Alpha</div><div>Bravo</div></h2>");
  ASSERT_EQ(lines.size(), 2u);
  EXPECT_GT(lines[0].mult, 1.0f) << "an h2 without a CSS size should get the default heading size";
  EXPECT_EQ(lines[1].mult, lines[0].mult) << "the second block in the heading lost the heading size";
}

// A size the block sets for itself wins over the heading's.
TEST_F(HeadingBlockLayoutFixture, BlockInAHeadingKeepsItsOwnSize) {
  const auto lines = layout("div.big { font-size: 2em; }\n", "<h2><div>Alpha</div><div class=\"big\">Bravo</div></h2>");
  ASSERT_EQ(lines.size(), 2u);
  EXPECT_GT(lines[1].mult, lines[0].mult);
}

namespace {
// The #388 book's chapter-head rules, trimmed to what layout reads.
constexpr const char* kChapterHeadCss =
    "h1.CHAPTER { font-size: 100%; display: inline; }\n"
    "span.CN { display: block; font-size: 1.2em; font-weight: bold; text-align: center; }\n"
    "span.CT { display: block; font-size: 1.4em; font-weight: bold; text-align: center; }\n"
    "span.gap { margin-bottom: 2em; }\n";
}  // namespace

TEST_F(HeadingBlockLayoutFixture, BlockSpansInAHeadingStackCentered) {
  const auto lines = layout(kChapterHeadCss,
                            "<h1 class=\"CHAPTER\">\n"
                            "<span class=\"CN\"><a href=\"#t\"><span>10</span></a></span>\n"
                            "<span class=\"CT\"><a href=\"#t\"><span>The Tempest</span></a></span>\n"
                            "</h1>\n<p id=\"t\">They struggled along</p>");
  ASSERT_EQ(lines.size(), 3u);
  EXPECT_EQ(lines[0].text, "10");
  EXPECT_STREQ(alignName(lines[0].align), "center");
  EXPECT_EQ(lines[1].text, "The Tempest");
  EXPECT_STREQ(alignName(lines[1].align), "center");
  EXPECT_EQ(lines[2].text, "They struggled along");
  EXPECT_STREQ(alignName(lines[2].align), "justify");
  EXPECT_EQ(lines[2].mult, 1.0f) << "the heading's size leaked into the paragraph after it";
}

TEST_F(HeadingBlockLayoutFixture, BlockSpanKeepsItsMargin) {
  const std::string body = "<h1 class=\"CHAPTER\"><span class=\"CN %s\">10</span><span class=\"CT\">Title</span></h1>";
  auto withClass = [&](const char* extra) {
    std::string b = body;
    b.replace(b.find("%s"), 2, extra);
    return layout(kChapterHeadCss, b);
  };
  const auto plain = withClass("");
  const auto spaced = withClass("gap");
  ASSERT_EQ(plain.size(), 2u);
  ASSERT_EQ(spaced.size(), 2u);
  EXPECT_GT(spaced[1].y - spaced[0].y, plain[1].y - plain[0].y) << "the span's margin-bottom was dropped";
}

TEST_F(HeadingBlockLayoutFixture, BlockSpanSizeIsAppliedOnce) {
  const auto lines =
      layout("span.big { display: block; font-size: 2em; }\n", "<p>Body <span class=\"big\">Large</span></p>");
  ASSERT_EQ(lines.size(), 2u);
  EXPECT_EQ(lines[1].text, "Large");
  EXPECT_NEAR(lines[1].mult * lines[1].firstWordSizePct / 100.0f, 2.0f, 0.01f)
      << "mult=" << lines[1].mult << " word size=" << int(lines[1].firstWordSizePct) << "%";
}

TEST_F(HeadingBlockLayoutFixture, TextAfterABlockSpanResumesOnItsOwnLine) {
  const auto lines = layout("p.it { font-style: italic; } span.blk { display: block; font-weight: bold; }\n",
                            "<p class=\"it\">Before <span class=\"blk\">middle</span> after</p>");
  ASSERT_EQ(lines.size(), 3u);
  EXPECT_EQ(lines[0].text, "Before");
  EXPECT_EQ(lines[1].text, "middle");
  EXPECT_EQ(lines[2].text, "after");
  EXPECT_EQ(lines[2].firstWordStyle, EpdFontFamily::ITALIC) << "the paragraph's italic did not resume after the span";
}

TEST_F(HeadingBlockLayoutFixture, InlineSpanStaysInline) {
  const auto lines = layout("span.a { display: inline; font-weight: bold; } span.b { display: inline-block; }\n",
                            "<p>One <span class=\"a\">two</span> <span class=\"b\">three</span> four</p>");
  ASSERT_EQ(lines.size(), 1u);
  EXPECT_EQ(lines[0].text, "One two three four");
}

// A title split mid-word reads badly: headings are never hyphenated, whichever way their blocks
// start (the heading's own, one it merges into from an enclosing <div>, one after a <br/> in it, a
// block inside it). The paragraphs before and after it hyphenate as before. Ported from
// crosspoint-reader PR #4442 (kanavnet).
TEST_F(HeadingBlockLayoutFixture, HeadingsAreNotHyphenatedButTheTextAroundThemIs) {
  const std::string words =
      "Incomprehensibilities notwithstanding, extraordinarily characteristically "
      "internationalization uncharacteristically";
  const auto lines = layout("",
                            "<p>" + words + "</p>\n<h2>" + words + "</h2>\n<div><h2>" + words + "<br/>" + words +
                                "<div>" + words + "</div></h2></div>\n<p>" + words + "</p>",
                            /*paragraphAlignment=*/0, /*hyphenation=*/true, /*viewportWidth=*/400);
  int paragraphHyphens = 0;
  int headingLines = 0;
  bool afterHeading = false;
  int hyphensAfterHeading = 0;
  for (const Line& line : lines) {
    const bool hyphenated = !line.text.empty() && line.text.back() == '-';
    if (line.align == CssTextAlign::Center) {
      ++headingLines;
      afterHeading = true;
      EXPECT_FALSE(hyphenated) << "heading line hyphenated: " << line.text;
    } else {
      paragraphHyphens += hyphenated ? 1 : 0;
      if (afterHeading) hyphensAfterHeading += hyphenated ? 1 : 0;
    }
  }
  EXPECT_GT(headingLines, 8);
  EXPECT_GT(paragraphHyphens, 0) << "the paragraphs must hyphenate, or the test proves nothing";
  EXPECT_GT(hyphensAfterHeading, 0) << "the paragraph after a heading hyphenates again";
}

// A heading was bold to its end tag whatever the book said: its weight was a mark of its own beside the style stack.
TEST_F(HeadingBlockLayoutFixture, AHeadingTakesTheBooksWeight) {
  const std::string css =
      ".normal { font-weight: normal; }\n.w300 { font-weight: 300; }\n.w600 { font-weight: 600; }\n"
      ".bold { font-weight: bold; }\n.inherit { font-weight: inherit; }\n";
  const std::string body =
      "<h1>Plain</h1><h1 class=\"normal\">Normal</h1><h2 class=\"w300\">Light</h2><h2 class=\"w600\">Semi</h2>"
      "<h3 class=\"bold\">Bold</h3><h3 style=\"font-weight: normal\">Attribute</h3>"
      "<h4 class=\"inherit\">Inherits</h4><div class=\"bold\"><h4 class=\"inherit\">Within</h4></div>"
      "<div class=\"normal\"><h5>Default</h5></div><h6 class=\"normal\"><div>Inner</div></h6><p>Body</p>";
  const auto expectBold = [](const std::vector<Line>& lines, const std::vector<std::pair<std::string, bool>>& want) {
    ASSERT_EQ(lines.size(), want.size());
    for (size_t i = 0; i < want.size(); ++i) {
      EXPECT_EQ(lines[i].text, want[i].first);
      EXPECT_EQ((lines[i].firstWordStyle & EpdFontFamily::BOLD) != 0, want[i].second) << want[i].first;
    }
  };
  expectBold(layout(css, body), {{"Plain", true},
                                 {"Normal", false},
                                 {"Light", false},
                                 {"Semi", true},
                                 {"Bold", true},
                                 {"Attribute", false},
                                 {"Inherits", false},
                                 {"Within", true},
                                 {"Default", true},
                                 {"Inner", false},
                                 {"Body", false}});
  embeddedStyle = false;
  expectBold(layout(css, body), {{"Plain", true},
                                 {"Normal", true},
                                 {"Light", true},
                                 {"Semi", true},
                                 {"Bold", true},
                                 {"Attribute", true},
                                 {"Inherits", true},
                                 {"Within", true},
                                 {"Default", true},
                                 {"Inner", true},
                                 {"Body", false}});
}

// The reader's setting took the place of a heading's own text-align as if it were running text, and the heading was
// then centered: under Justified, the default, a title the book sets at the left stood in the middle.
TEST_F(HeadingBlockLayoutFixture, AHeadingsOwnAlignmentStandsUnderEverySetting) {
  const std::string css =
      ".left { text-align: left; }\n.right { text-align: right; }\n.just { text-align: justify; }\n"
      ".center { text-align: center; }\n";
  const std::string body =
      "<h1>None</h1><h1 class=\"left\">Left</h1><h2 class=\"right\">Right</h2><h2 class=\"just\">Just</h2>"
      "<h2 class=\"center\">Center</h2><h3><div class=\"left\">Inner</div><div>Next</div></h3>"
      "<h3 class=\"left\"><div>First</div><div>Second</div></h3><p class=\"left\">Body</p>";
  const auto alignments = [&](const uint8_t setting) {
    std::string out;
    for (const Line& line : layout(css, body, setting)) out += line.text + "=" + alignName(line.align) + " ";
    return out;
  };
  const std::string headings =
      "None=center Left=left Right=right Just=justify Center=center Inner=left Next=center First=left Second=left ";
  EXPECT_EQ(headings + "Body=justify ", alignments(0));  // Justified
  EXPECT_EQ(headings + "Body=left ", alignments(1));     // Left
  EXPECT_EQ(headings + "Body=center ", alignments(2));   // Center
  EXPECT_EQ(headings + "Body=right ", alignments(3));    // Right
  EXPECT_EQ(headings + "Body=left ", alignments(4));     // the book's own
  embeddedStyle = false;
  EXPECT_EQ(
      "None=center Left=center Right=center Just=center Center=center Inner=center Next=center First=center "
      "Second=center Body=justify ",
      alignments(0));
}
