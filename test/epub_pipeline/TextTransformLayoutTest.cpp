// CSS text-transform: the letters a book's stylesheet sets in capitals, in small letters, or with a capital to each
// word. It is drawn, not stored in the book: the text's visible offsets, which positions are kept in, do not move.
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "Epub.h"
#include "Epub/Page.h"
#include "Epub/Section.h"
#include "GfxRenderer.h"
#include "SyntheticBook.h"

namespace fs = std::filesystem;

namespace {

struct TextTransformFixture : testing::Test {
  fs::path work;
  int books = 0;

  void SetUp() override {
    work = fs::temp_directory_path() / ("epub_text_transform_" + std::to_string(getpid()) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  struct Layout {
    std::string text;                    // every line's words, joined by single spaces
    std::vector<uint32_t> pageStarts;    // each page's visible offset
    std::vector<std::string> pageWords;  // and the first word on it
    std::vector<std::string> links;      // the internal links' texts
  };

  Layout layout(const std::string& css, const std::string& body, const std::string& language = "en",
                const bool embeddedStyle = true) {
    const auto epub = syntheticBookFromDocument(
        work, books++,
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>C"
        "</title><link rel=\"stylesheet\" type=\"text/css\" href=\"style.css\"/></head><body>\n" +
            body + "\n</body></html>\n",
        {{"style.css", "text/css", css}}, language);
    Section::BuildParams params;
    params.viewportWidth = 480;
    params.viewportHeight = 200;
    params.lineCompression = TextScale();
    params.paragraphAlignment = static_cast<uint8_t>(CssTextAlign::Left);
    params.embeddedStyle = embeddedStyle;
    GfxRenderer renderer;
    Section section(epub, 0, renderer);
    EXPECT_TRUE(section.createSectionFile(params, {}, /*skipEviction=*/true));
    EXPECT_TRUE(section.loadSectionFile(params));
    Layout out;
    for (uint16_t p = 0; p < section.pageCount; ++p) {
      section.currentPage = p;
      const auto page = section.loadPageFromSectionFile();
      if (!page) break;
      out.pageStarts.push_back(section.getVisibleTextOffsetForPage(p).value_or(UINT32_MAX));
      out.pageWords.emplace_back();
      for (const auto& link : page->footnotes) out.links.emplace_back(link.number);
      for (const auto& el : page->elements) {
        if (el->getTag() != TAG_PageLine) continue;
        const TextBlock& block = *static_cast<const PageLine&>(*el).getBlock();
        for (uint16_t w = 0; w < block.wordCount(); ++w) {
          if (out.pageWords.back().empty()) out.pageWords.back() = block.wordText(w);
          const bool glued = w > 0 && block.wordXpos(w) == wordEnd(renderer, block, w - 1);
          if (!out.text.empty() && !glued) out.text += ' ';
          out.text += block.wordText(w);
        }
      }
    }
    return out;
  }

  // Where word `w` ends: the next one starts there when an inline element's edge, not a space, parts them.
  static int wordEnd(const GfxRenderer& renderer, const TextBlock& block, const uint16_t w) {
    return block.wordXpos(w) + renderer.getTextAdvanceX(1, std::string(block.wordText(w)).c_str(),
                                                        static_cast<EpdFontFamily::Style>(block.wordStyle(w)));
  }
};

}  // namespace

TEST_F(TextTransformFixture, SetsTheLettersAsTheBookAsks) {
  const struct {
    const char* what;
    const char* css;
    const char* body;
    const char* expected;
    const char* language = "en";
  } cases[] = {
      {"capitals", "p { text-transform: uppercase }", "<p>Chapter one, it's é ñ ж ω</p>", "CHAPTER ONE, IT'S É Ñ Ж Ω"},
      {"small letters", "p { text-transform: lowercase }", "<p>CHAPTER Ä Ж</p>", "chapter ä ж"},
      {"a capital to each word", "p { text-transform: capitalize }",
       "<p>don’t 'tis “well-known” 3rd (über) McDonald</p>", "Don’t 'Tis “Well-Known” 3rd (Über) McDonald"},
      {"a no-break space parts words", "p { text-transform: capitalize }", "<p>a&#xA0;b</p>", "A  B"},
      {"a word cut by an inline element", "p { text-transform: capitalize }", "<p>w<b>or</b>d a<i>n</i>d</p>",
       "Word And"},
      {"an inline element's own", ".u { text-transform: uppercase }", "<p>ab<span class=\"u\">cd</span>ef</p>",
       "abCDef"},
      {"inherited", "div { text-transform: uppercase }", "<div><p>one <i>two</i></p></div><p>three</p>",
       "ONE TWO three"},
      {"none ends it", "div { text-transform: uppercase } .n { text-transform: none }",
       "<div>one <span class=\"n\">two</span> three</div>", "ONE two THREE"},
      {"an unknown value leaves the one before it", "p { text-transform: uppercase; text-transform: full-width }",
       "<p>one</p>", "ONE"},
      {"an element's style attribute", "", "<p style=\"text-transform: uppercase\">one</p>", "ONE"},
      {"a letter with no capital of its own", "p { text-transform: uppercase }", "<p>straße</p>", "STRAßE"},
      {"a table's cell", "td { text-transform: uppercase }", "<table><tr><td>one</td></tr></table><p>two</p>", "two"},
      {"Turkish, capitals", "p { text-transform: uppercase }", "<p>birinci ışık</p>", "BİRİNCİ IŞIK", "tr"},
      {"Turkish, small letters", "p { text-transform: lowercase }", "<p>BİRİNCİ IŞIK</p>", "birinci ışık", "tr"},
      {"Greek capitals have no accent", "p { text-transform: uppercase }", "<p>κεφάλαιο ΐ Ώρα</p>", "ΚΕΦΑΛΑΙΟ Ϊ ΩΡΑ",
       "el"},
      {"a Greek word's capital keeps it", "p { text-transform: capitalize }", "<p>ώρα</p>", "Ώρα", "el"},
  };
  for (const auto& c : cases) EXPECT_EQ(layout(c.css, c.body, c.language).text, c.expected) << c.what;
}

TEST_F(TextTransformFixture, NotWithTheBooksCssOff) {
  EXPECT_EQ(layout("p { text-transform: uppercase }", "<p>one</p>", "en", /*embeddedStyle=*/false).text, "one");
}

// A drop cap is set apart from the word flow.
TEST_F(TextTransformFixture, ReachesADropCap) {
  EXPECT_EQ(layout("p { text-transform: uppercase } .d { float: left; font-size: 3em }",
                   "<p><span class=\"d\">t</span>here</p>")
                .text,
            "T HERE");
}

// The reader finds a link's place on the page by its text (LinkMarkerMatch), which is the page's then.
TEST_F(TextTransformFixture, ALinksTextIsThePages) {
  const std::string body = "<p><a href=\"#x\">Über uns, l'été 'x'</a></p><p id=\"x\">end</p>";
  EXPECT_EQ(layout("a { text-transform: uppercase }", body).links, std::vector<std::string>{"ÜBER UNS, L'ÉTÉ 'X'"});
  EXPECT_EQ(layout("a { text-transform: capitalize }", body).links, std::vector<std::string>{"Über Uns, L'été 'X'"});
  EXPECT_EQ(layout("", body).links, std::vector<std::string>{"Über uns, l'été 'x'"});
}

// The parser hands a link's text over in pieces, a nested tag ending one: each lost the spaces at its ends,
// "ChapterII", and the reader then found the link nowhere on the page.
TEST_F(TextTransformFixture, ALinksTextKeepsItsSpacesAcrossPieces) {
  const struct {
    const char* link;
    const char* expected;
  } cases[] = {
      {"Chapter <b>II</b>", "Chapter II"},
      {"<b>Chapter</b> <i>II</i>", "Chapter II"},
      {"Chap<b>ter</b>", "Chapter"},
      {"Tom &amp; Jerry", "Tom & Jerry"},
      {"turn\n    to  256", "turn to 256"},
      {" [ <sup>12</sup> ] ", "12"},
      {"page&#xA0;12", "page 12"},
      {"<b>The Adventure of</b> the Speckled Band", "The Adventure of the Speckled B"},
  };
  for (const auto& c : cases) {
    const std::string body = std::string("<p><a href=\"#x\">") + c.link + "</a></p><p id=\"x\">end</p>";
    EXPECT_EQ(layout("", body).links, std::vector<std::string>{c.expected}) << c.link;
  }
}

// A word over the buffer is cut where a character ends, also where the transform makes one longer (Turkish i).
TEST_F(TextTransformFixture, AWordOverTheBufferKeepsEveryLetter) {
  std::string word, capitals;
  for (int i = 0; i < 301; ++i) {
    word += "i";
    capitals += "İ";
  }
  std::string text = layout("p { text-transform: uppercase }", "<p>" + word + "</p>", "tr").text;
  std::erase(text, ' ');  // the word takes several lines
  std::erase(text, '-');
  EXPECT_EQ(text, capitals);
}

// Capitals are wider, so the pages end elsewhere: where a page starts is still counted in the book's own text.
TEST_F(TextTransformFixture, LeavesThePositionsAlone) {
  std::string body;
  std::vector<std::pair<std::string, uint32_t>> words;  // as set, and where it stands: the bytes before it that show
  uint32_t offset = 0;
  for (int i = 0; i < 400; ++i) {
    const std::string number = std::to_string(i);
    body += "wörd" + number + " ";
    words.emplace_back("WÖRD" + number, offset);
    offset += static_cast<uint32_t>(std::string("wörd" + number).size());
  }
  const auto capitals = layout("p { text-transform: uppercase }", "<p>" + body + "</p>");
  ASSERT_GT(capitals.pageStarts.size(), 3u);
  for (size_t p = 0; p < capitals.pageStarts.size(); ++p) {
    const auto it =
        std::find_if(words.begin(), words.end(), [&](const auto& w) { return w.first == capitals.pageWords[p]; });
    ASSERT_NE(it, words.end()) << capitals.pageWords[p];
    EXPECT_EQ(capitals.pageStarts[p], it->second) << capitals.pageWords[p];
  }
}
