// The layout's style for code (Section::BuildParams::codeStyle): off for every book, on where the reader asks for it.
//
// The stub renderer: a line is 24 px high, a space 6 px wide, a letter 6 + (code point % 7) px, a font's ascender
// 18 px. Every layout test runs in heap mode and again in a lent arena, which must give the same pages.
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <ostream>
#include <string>
#include <vector>

#include "BuildArena.h"
#include "Epub.h"
#include "Epub/Page.h"
#include "Epub/Section.h"
#include "Epub/blocks/TextBlock.h"
#include "GfxRenderer.h"
#include "SyntheticBook.h"

namespace fs = std::filesystem;

namespace {

struct Word {
  std::string text;
  int x;  // on the page; in a table cell, in the cell
  bool operator==(const Word&) const = default;
};
struct Box {
  int x, y, w, h;
  int widths[4];  // top, right, bottom, left
  CssBorderStyle leftStyle;
  bool shaded;
  bool operator==(const Box&) const = default;
};
struct Line {
  int x, y;  // a table cell's lines: x -1 for the first cell, -2 for the second
  std::vector<Word> words;
  bool operator==(const Line&) const = default;
};
struct PageView {
  std::vector<Box> boxes;
  std::vector<Line> lines;
  bool operator==(const PageView&) const = default;
};

std::ostream& operator<<(std::ostream& os, const Word& w) { return os << "'" << w.text << "'@" << w.x; }
std::ostream& operator<<(std::ostream& os, const PageView& page) {
  for (const Box& b : page.boxes) {
    os << "\n  box " << b.x << "," << b.y << " " << b.w << "x" << b.h << " edges " << b.widths[0] << b.widths[1]
       << b.widths[2] << b.widths[3];
  }
  for (const Line& line : page.lines) {
    os << "\n  line " << line.x << "," << line.y << ":";
    for (const Word& w : line.words) os << " " << w;
  }
  return os;
}

constexpr int kLine = 24;  // the stub's line height
constexpr int kSpace = 6;  // and its space
// Nothing around the blocks but what the code style adds.
const char* const kReset = "p, ul, li, table { margin: 0; padding: 0; text-indent: 0; } pre { margin: 0; }\n";

class CodeStyleLayout : public testing::Test {
 protected:
  fs::path work;
  int books = 0;
  bool codeStyle = true;
  bool embeddedStyle = true;
  bool hyphenation = false;
  int width = 400;
  std::string language = "en";
  VerticalText verticalText = VerticalText::Off;

  void SetUp() override {
    work = fs::temp_directory_path() / ("epub_code_" + std::to_string(getpid()) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  // A book of one chapter: `body`, under the stylesheet `css`.
  std::shared_ptr<Epub> book(const std::string& body, const std::string& css = "", const std::string& language = "en") {
    const std::string doc =
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>C"
        "</title><link rel=\"stylesheet\" type=\"text/css\" href=\"style.css\"/></head><body>" +
        body + "</body></html>\n";
    return syntheticBookFromDocument(work, books++, doc, {{"style.css", "text/css", css}}, language);
  }

  static Section::BuildParams params(const bool codeStyle) {
    Section::BuildParams p;
    p.viewportWidth = 400;
    p.viewportHeight = 600;
    p.lineCompression = TextScale();
    p.embeddedStyle = true;
    p.codeStyle = codeStyle;
    return p;
  }

  std::vector<PageView> layoutOnce(const std::string& body, const std::string& css, const bool arena) {
    const auto epub = book(body, css, language);
    Section::BuildParams p = params(codeStyle);
    p.viewportWidth = static_cast<uint16_t>(width);
    p.embeddedStyle = embeddedStyle;
    p.hyphenationEnabled = hyphenation;
    p.verticalText = verticalText;
    GfxRenderer renderer;
    Section section(epub, 0, renderer);
    std::unique_ptr<BuildArena> lent;
    if (arena) {
      lent = std::make_unique<BuildArena>(52272);
      section.setExternalBuildScratch(lent.get());
    }
    EXPECT_TRUE(section.createSectionFile(p, {}, /*skipEviction=*/true));
    EXPECT_TRUE(section.loadSectionFile(p));
    std::vector<PageView> pages;
    for (uint16_t i = 0; i < section.pageCount; ++i) {
      section.currentPage = i;
      const auto page = section.loadPageFromSectionFile();
      PageView view;
      if (page) {
        view = viewOf(*page);
      } else {
        ADD_FAILURE() << "page " << i << " did not load";
      }
      pages.push_back(std::move(view));
    }
    return pages;
  }

  static PageView viewOf(const Page& page) {
    PageView view;
    const auto add = [&view](const TextBlock& block, const int x, const int y, const int textX) {
      Line line{x, y, {}};
      for (uint16_t w = 0; w < block.wordCount(); ++w) {
        line.words.push_back({block.wordText(w), textX + block.wordXpos(w)});
      }
      view.lines.push_back(std::move(line));
    };
    for (const auto& el : page.elements) {
      if (el->getTag() == TAG_PageBox) {
        const auto& box = static_cast<const PageBox&>(*el);
        Box b{box.xPos, box.yPos, box.getWidth(), box.getHeight(), {}, box.getEdge(CssBox::Left).style, box.isShaded()};
        for (uint8_t side = 0; side < 4; ++side) b.widths[side] = box.getEdge(static_cast<CssBox::Side>(side)).width;
        view.boxes.push_back(b);
      } else if (el->getTag() == TAG_PageLine) {
        add(*static_cast<const PageLine&>(*el).getBlock(), el->xPos, el->yPos, el->xPos);
      } else if (el->getTag() == TAG_PageTable) {
        int cell = 0;
        for (const TableRow& row : static_cast<const PageTableFragment&>(*el).getRows()) {
          for (const TableCell& c : row.cells) {
            --cell;
            for (const auto& block : c.lines) add(*block, cell, el->yPos, 0);
          }
        }
      }
    }
    return view;
  }

  // Laid out in heap mode, and again in a lent arena, which must give the same pages.
  std::vector<PageView> layout(const std::string& body, const std::string& css = kReset) {
    std::vector<PageView> heap = layoutOnce(body, css, false);
    EXPECT_EQ(heap, layoutOnce(body, css, true)) << "the lent-arena build";
    return heap;
  }
  // The one page `body` fills.
  PageView page(const std::string& body, const std::string& css = kReset) {
    const std::vector<PageView> pages = layout(body, css);
    EXPECT_EQ(1u, pages.size());
    return pages.empty() ? PageView{} : pages.front();
  }

  static int widthOf(const std::string& text) { return GfxRenderer().getTextWidth(0, text.c_str()); }
  // Where a line's rightmost word ends.
  static int endOf(const Line& line) {
    int end = 0;
    for (const Word& w : line.words) end = std::max(end, w.x + widthOf(w.text));
    return end;
  }
  // `count` words, a space between.
  static std::string words(const char* stem, const int count) {
    std::string out;
    for (int i = 0; i < count; ++i) out += (i ? " " : "") + std::string(stem) + std::to_string(i);
    return out;
  }

  // The chapter's section files, by name.
  std::vector<fs::path> sectionFiles() const {
    std::vector<fs::path> files;
    for (const auto& entry : fs::recursive_directory_iterator(work / "cache")) {
      const std::string name = entry.path().filename().string();
      if (name.rfind("0_", 0) == 0 && entry.path().extension() == ".bin") files.push_back(entry.path());
    }
    return files;
  }
};

}  // namespace

// ---- The section cache ----

TEST_F(CodeStyleLayout, IsAVariantOfItsOwn) {
  EXPECT_NE(Section::layoutFingerprintFor(params(true)), Section::layoutFingerprintFor(params(false)));

  const auto epub = book("<p>text</p>");
  GfxRenderer renderer;
  Section plain(epub, 0, renderer);
  ASSERT_TRUE(plain.createSectionFile(params(false), {}, /*skipEviction=*/true));
  Section styled(epub, 0, renderer);
  EXPECT_FALSE(styled.loadSectionFile(params(true))) << "the layout without the style is not the one with it";
  ASSERT_TRUE(styled.createSectionFile(params(true), {}, /*skipEviction=*/true));
  EXPECT_TRUE(styled.loadSectionFile(params(true)));
  EXPECT_EQ(2u, sectionFiles().size());
}

// The header records it as well: a file under another variant's name is refused, as for the other layout inputs.
TEST_F(CodeStyleLayout, TheHeaderRecordsIt) {
  const auto epub = book("<p>text</p>");
  GfxRenderer renderer;
  Section plain(epub, 0, renderer);
  ASSERT_TRUE(plain.createSectionFile(params(false), {}, /*skipEviction=*/true));
  ASSERT_EQ(1u, sectionFiles().size());
  const fs::path plainFile = sectionFiles().front();
  const fs::path kept = work / "plain.bin";
  fs::copy_file(plainFile, kept);

  Section styled(epub, 0, renderer);
  ASSERT_TRUE(styled.createSectionFile(params(true), {}, /*skipEviction=*/true));
  fs::path styledFile;
  for (const fs::path& file : sectionFiles()) {
    if (file != plainFile) styledFile = file;
  }
  ASSERT_FALSE(styledFile.empty());
  EXPECT_EQ(fs::file_size(plainFile), fs::file_size(styledFile)) << "the text has no code: the same page";

  fs::copy_file(kept, styledFile, fs::copy_options::overwrite_existing);
  Section wrong(epub, 0, renderer);
  EXPECT_FALSE(wrong.loadSectionFile(params(true)));
}

// ---- The bar beside a <pre> ----

TEST_F(CodeStyleLayout, APreGetsABarOnItsStartSide) {
  const PageView view = page("<p>before</p><pre>one\ntwo</pre><p>after</p>");
  ASSERT_EQ(4u, view.lines.size());
  ASSERT_EQ(1u, view.boxes.size());
  const Box& bar = view.boxes[0];
  EXPECT_EQ(0, bar.x);
  EXPECT_EQ(400, bar.w);
  EXPECT_EQ(view.lines[1].y, bar.y) << "from the top of the first line";
  EXPECT_EQ(2 * kLine, bar.h) << "to the bottom of the last";
  EXPECT_EQ(0, bar.widths[CssBox::Top] + bar.widths[CssBox::Right] + bar.widths[CssBox::Bottom]);
  EXPECT_EQ(2, bar.widths[CssBox::Left]);
  EXPECT_EQ(CssBorderStyle::Solid, bar.leftStyle);
  EXPECT_FALSE(bar.shaded);
  EXPECT_EQ(8, view.lines[1].words[0].x) << "2 px and a padding of 6";
  EXPECT_EQ(8, view.lines[2].words[0].x);
  EXPECT_EQ(0, view.lines[3].words[0].x) << "the paragraph after it is not set in";
}

// It is the reader's style, not the book's: turning the book's off keeps it.
TEST_F(CodeStyleLayout, TheBarStaysWithTheBooksStyleOff) {
  embeddedStyle = false;
  const PageView view = page("<p>before</p><pre>one\ntwo</pre>");
  ASSERT_EQ(1u, view.boxes.size());
  EXPECT_EQ(2, view.boxes[0].widths[CssBox::Left]);
  ASSERT_EQ(3u, view.lines.size());
  EXPECT_EQ(8, view.lines[1].words[0].x);
}

TEST_F(CodeStyleLayout, TheBarIsOnTheRightInRightToLeftText) {
  const PageView view = page("<pre dir=\"rtl\">\u05d0\u05d1\u05d2</pre>");
  ASSERT_EQ(1u, view.boxes.size());
  EXPECT_EQ(2, view.boxes[0].widths[CssBox::Right]);
  EXPECT_EQ(0, view.boxes[0].widths[CssBox::Left]);
}

// What the book's CSS says of that side wins, as it does of a <fieldset>'s outline; its other sides are its own.
TEST_F(CodeStyleLayout, TheBooksOwnBorderWins) {
  const PageView dotted =
      page("<pre>one</pre>", std::string(kReset) + "pre { border: 1px dotted; padding-left: 20px }");
  ASSERT_EQ(1u, dotted.boxes.size());
  for (const int side : dotted.boxes[0].widths) EXPECT_EQ(1, side);
  EXPECT_EQ(CssBorderStyle::Dotted, dotted.boxes[0].leftStyle);
  EXPECT_EQ(21, dotted.lines.at(0).words[0].x);

  const PageView none = page("<pre>one</pre>", std::string(kReset) + "pre { border: none; padding-left: 20px }");
  EXPECT_EQ(0u, none.boxes.size());
  EXPECT_EQ(20, none.lines.at(0).words[0].x);
}

TEST_F(CodeStyleLayout, ABarGoesOnOverAPageBreak) {
  std::string text;
  for (int i = 0; i < 40; ++i) text += (i ? "\nline" : "line") + std::to_string(i);
  const std::vector<PageView> pages = layout("<pre>" + text + "</pre>");
  ASSERT_EQ(2u, pages.size());
  for (const PageView& view : pages) {
    ASSERT_EQ(1u, view.boxes.size());
    EXPECT_EQ(2, view.boxes[0].widths[CssBox::Left]);
    EXPECT_EQ(static_cast<int>(view.lines.size()) * kLine, view.boxes[0].h);
  }
}

// A cell has no place for a box of its own (planBox), and its text keeps its room.
TEST_F(CodeStyleLayout, NoBarInATableCell) {
  const PageView view = page("<table><tr><td><pre>one</pre></td><td>two</td></tr></table>");
  codeStyle = false;
  EXPECT_EQ(page("<table><tr><td><pre>one</pre></td><td>two</td></tr></table>"), view);
  EXPECT_EQ(0u, view.boxes.size());
}

// ---- The wrapped rows of a line that keeps its spaces ----

// A row the wrap made starts deeper than the line it belongs to, by the line's own leading spaces and 8 more, so it
// does not pass for a line. The next line starts afresh. Both breakers: the greedy one lays out with hyphenation on.
TEST_F(CodeStyleLayout, AWrappedLineOfCodeHangsIn) {
  for (const bool greedy : {false, true}) {
    SCOPED_TRACE(greedy);
    hyphenation = greedy;
    const PageView view = page("<pre>    " + words("word", 20) + "\n" + words("next", 12) + "\nlast</pre>");
    ASSERT_GE(view.lines.size(), 6u);
    EXPECT_EQ((Word{"    ", 8}), view.lines[0].words[0]);
    EXPECT_EQ((Word{"word0", 8 + 4 * kSpace}), view.lines[0].words[1]);
    int hang = 0;  // of the line the row belongs to
    for (size_t i = 1; i < view.lines.size(); ++i) {
      const Line& row = view.lines[i];
      SCOPED_TRACE("row " + std::to_string(i));
      if (row.words[0].text == "next0" || row.words[0].text == "last") {
        EXPECT_EQ(8, row.words[0].x);
        hang = 8 * kSpace;
      } else {
        if (hang == 0) hang = 12 * kSpace;
        EXPECT_EQ(8 + hang, row.words[0].x);
      }
      EXPECT_LE(endOf(row) - (row.words.back().text == " " ? kSpace : 0), 400);
    }
    EXPECT_EQ("last", view.lines.back().words[0].text);
  }
}

TEST_F(CodeStyleLayout, ADeepLineHangsAtMostHalfTheWidth) {
  const PageView view = page("<pre>" + std::string(40, ' ') + words("word", 20) + "</pre>");
  ASSERT_GE(view.lines.size(), 3u);
  EXPECT_EQ(8 + 40 * kSpace, view.lines[0].words[1].x);
  for (size_t i = 1; i < view.lines.size(); ++i) EXPECT_EQ(8 + 392 / 2, view.lines[i].words[0].x);
}

// A token wider than the row is cut to what the hang leaves of it.
TEST_F(CodeStyleLayout, ATokenWiderThanTheRowIsCutToTheHungRow) {
  const std::string token(200, 'b');  // 6 px each
  for (const bool greedy : {false, true}) {
    SCOPED_TRACE(greedy);
    hyphenation = greedy;
    const PageView view = page("<pre>" + token + "</pre>");
    ASSERT_GE(view.lines.size(), 4u);
    std::string joined;
    for (size_t i = 0; i < view.lines.size(); ++i) {
      for (const Word& w : view.lines[i].words) joined += w.text;
      EXPECT_EQ(i == 0 ? 8 : 8 + 8 * kSpace, view.lines[i].words[0].x);
      EXPECT_LE(endOf(view.lines[i]), 400);
    }
    EXPECT_EQ(token, joined);
  }
}

// A line longer than the parser holds at once is laid out in parts (its long-block split): every part but the first
// starts in the middle of the line, at its hang.
TEST_F(CodeStyleLayout, ALineLaidOutInPartsKeepsItsHang) {
  for (const bool greedy : {false, true}) {
    SCOPED_TRACE(greedy);
    hyphenation = greedy;
    const PageView view = page("<pre>  " + words("i", 160) + "\nlast</pre>");
    ASSERT_GE(view.lines.size(), 5u);
    EXPECT_EQ(8, view.lines[0].words[0].x);
    for (size_t i = 1; i + 1 < view.lines.size(); ++i) EXPECT_EQ(8 + 10 * kSpace, view.lines[i].words[0].x) << i;
    EXPECT_EQ((Word{"last", 8}), view.lines.back().words[0]);
  }
}

// On a wide screen a row can hold more tokens than the split waits for: a part that gave no row yet has not begun the
// line, whose first row still starts at its own indent.
TEST_F(CodeStyleLayout, APartWithoutARowDoesNotBeginTheLine) {
  width = 920;
  std::string line = "    i";
  for (int i = 0; i < 200; ++i) line += " i";
  const PageView view = page("<pre>" + line + "</pre>");
  ASSERT_GE(view.lines.size(), 3u);
  ASSERT_GT(view.lines[0].words.size(), 110u) << "more tokens in a row than the parser's threshold";
  EXPECT_EQ((Word{"    ", 8}), view.lines[0].words[0]);
  for (size_t i = 1; i < view.lines.size(); ++i) EXPECT_EQ(8 + 12 * kSpace, view.lines[i].words[0].x);
}

TEST_F(CodeStyleLayout, ARightToLeftLineHangsOnTheRight) {
  std::string line = "  ";
  for (int i = 0; i < 40; ++i) line += (i ? " " : "") + std::string("\u05d0\u05d1\u05d2");
  const PageView view = page("<pre dir=\"rtl\">" + line + "</pre>");
  ASSERT_GE(view.lines.size(), 3u);
  const auto textEnd = [](const Line& row) {  // the right edge of its rightmost word, without its spaces
    int end = 0;
    for (const Word& w : row.words) {
      if (w.text[0] != ' ') end = std::max(end, w.x + widthOf(w.text));
    }
    return end;
  };
  EXPECT_EQ(392 - 2 * kSpace, textEnd(view.lines[0]));
  for (size_t i = 1; i < view.lines.size(); ++i) EXPECT_EQ(392 - 10 * kSpace, textEnd(view.lines[i])) << i;
}

// Text that keeps its spaces, by any tag; not running text, nor lines centred by the book.
TEST_F(CodeStyleLayout, OnlyStartAlignedTextThatKeepsItsSpacesHangs) {
  const std::string css = std::string(kReset) + ".w { white-space: pre-wrap } .c { text-align: center }";
  const PageView kept = page("<p class=\"w\">" + words("word", 20) + "</p>", css);
  ASSERT_GE(kept.lines.size(), 2u);
  EXPECT_EQ(0, kept.lines[0].words[0].x);
  EXPECT_EQ(8 * kSpace, kept.lines[1].words[0].x);

  const std::string others = "<p>" + words("word", 20) + "</p><p class=\"w c\">" + words("word", 20) + "</p>";
  const PageView hung = page(others, css);
  codeStyle = false;
  EXPECT_EQ(page(others, css), hung);
}
