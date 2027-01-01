// A book whose HTML is written in capitals: <P CLASS="x">, <BR>, <H2>.
//
// XHTML names are small letters, but converters that started from HTML 4 pages left capitals in books, and the other
// readers fold them. The parser compares names byte for byte, so <P> was an unknown inline element: a chapter's
// paragraphs ran into one, its title element was drawn as text, and no class, link or picture was found. An end tag in
// the other case than its start tag, or <!doctype html> in small letters, kept the chapter from opening at all.
#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <vector>

#include "Epub.h"
#include "Epub/Page.h"
#include "Epub/Section.h"
#include "GfxRenderer.h"
#include "SyntheticBook.h"
#include "test/shims/HostTempDir.h"

namespace fs = std::filesystem;

namespace {

struct CapitalTagsFixture : testing::Test {
  fs::path work;

  void SetUp() override {
    work =
        hostTempDir() / (std::string("epub_capitals_") + testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  // Every line of the chapter: where it stands, and its words with their style bits.
  std::vector<std::string> layout(const std::string& name, const std::string& document) {
    fs::create_directories(work / name);
    const auto epub = syntheticBookFromDocument(
        work / name, 0, document,
        {{"style.css", "text/css",
          "p { margin: 0; text-indent: 0; }\n.in { margin-left: 60px; }\nh2 { margin: 0; }\n"}});
    Section::BuildParams params;
    params.viewportWidth = 480;
    params.viewportHeight = 800;
    params.lineCompression = TextScale();
    params.embeddedStyle = true;
    params.paragraphAlignment = static_cast<uint8_t>(CssTextAlign::Left);
    GfxRenderer renderer;
    Section section(epub, 0, renderer);
    if (!section.createSectionFile(params, {}, /*skipEviction=*/true)) return {"the chapter did not build"};
    if (!section.loadSectionFile(params)) return {"the chapter did not load"};
    std::vector<std::string> lines;
    section.currentPage = 0;
    const auto page = section.loadPageFromSectionFile();
    if (!page) return {"no page"};
    for (const auto& el : page->elements) {
      if (el->getTag() != TAG_PageLine) {
        lines.push_back("element " + std::to_string(static_cast<int>(el->getTag())) + " at " +
                        std::to_string(el->xPos) + "," + std::to_string(el->yPos));
        continue;
      }
      const TextBlock& block = *static_cast<const PageLine&>(*el).getBlock();
      std::string line = std::to_string(el->xPos) + "," + std::to_string(el->yPos) + ":";
      for (uint16_t w = 0; w < block.wordCount(); ++w) {
        line += ' ' + std::string(block.wordText(w)) + '/' + std::to_string(static_cast<int>(block.wordStyle(w)));
      }
      lines.push_back(line);
    }
    return lines;
  }
};

const std::string kSmall =
    "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>Page title</title>"
    "<link rel=\"stylesheet\" type=\"text/css\" href=\"style.css\"/></head><body>\n"
    "<h2>A heading</h2><p>First <b>bold</b> and <i>slanted</i> words.</p><p class=\"in\">Second<br/>line.</p>"
    "<ul><li>One</li><li>Two</li></ul><hr/><table><tr><td>Cell</td><td>Next</td></tr></table>\n</body></html>\n";
const std::string kCapitals =
    "<HTML xmlns=\"http://www.w3.org/1999/xhtml\"><HEAD><TITLE>Page title</TITLE>"
    "<LINK REL=\"stylesheet\" TYPE=\"text/css\" HREF=\"style.css\"></HEAD><BODY>\n"
    "<H2>A heading</H2><P>First <B>bold</B> and <I>slanted</I> words.</P><P CLASS=\"in\">Second<BR>line.</P>"
    "<UL><LI>One</LI><LI>Two</LI></UL><HR><TABLE><TR><TD>Cell</TD><TD>Next</TD></TR></TABLE>\n</BODY></HTML>\n";

}  // namespace

TEST_F(CapitalTagsFixture, AChapterInCapitalsIsLaidOutAsItsSmallLetterTwin) {
  const auto small = layout("small", kSmall);
  ASSERT_GT(small.size(), 6u);
  EXPECT_EQ(layout("capitals", kCapitals), small);
}

// The two ends of an element need not agree: HTML 4 did not ask for it.
TEST_F(CapitalTagsFixture, AnEndTagInTheOtherCaseClosesItsElement) {
  std::string mixed = kSmall;
  const std::vector<std::pair<std::string, std::string>> swaps = {{"<p>", "<P>"}, {"</li>", "</LI>"}, {"</b>", "</B>"}};
  for (const auto& [from, to] : swaps) {
    for (size_t at = mixed.find(from); at != std::string::npos; at = mixed.find(from, at)) {
      mixed.replace(at, from.size(), to);
    }
  }
  EXPECT_EQ(layout("mixed", mixed), layout("small", kSmall));
}

// HTML 5 pages are written with it either way.
TEST_F(CapitalTagsFixture, ASmallLetterDoctypeOpensTheChapter) {
  EXPECT_EQ(layout("doctype", "<!doctype html>\n" + kSmall), layout("small", kSmall));
}
