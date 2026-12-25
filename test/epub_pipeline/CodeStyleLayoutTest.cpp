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
struct Frame {
  int x, w;  // x as a word's
  int firstWord, wordCount;
  bool operator==(const Frame&) const = default;
};
struct Line {
  int x, y;  // a table cell's lines: x -1 for the first cell, -2 for the second
  std::vector<Word> words;
  std::vector<Frame> frames;
  bool operator==(const Line&) const = default;
};
struct PageView {
  std::vector<Box> boxes;
  std::vector<Line> lines;
  bool operator==(const PageView&) const = default;
};

std::ostream& operator<<(std::ostream& os, const Word& w) { return os << "'" << w.text << "'@" << w.x; }
std::ostream& operator<<(std::ostream& os, const Frame& f) {
  return os << "[" << f.x << "+" << f.w << " words " << f.firstWord << "+" << f.wordCount << "]";
}
std::ostream& operator<<(std::ostream& os, const PageView& page) {
  for (const Box& b : page.boxes) {
    os << "\n  box " << b.x << "," << b.y << " " << b.w << "x" << b.h << " edges " << b.widths[0] << b.widths[1]
       << b.widths[2] << b.widths[3];
  }
  for (const Line& line : page.lines) {
    os << "\n  line " << line.x << "," << line.y << ":";
    for (const Word& w : line.words) os << " " << w;
    for (const Frame& f : line.frames) os << " " << f;
  }
  return os;
}

constexpr int kLine = 24;  // the stub's line height
constexpr int kSpace = 6;  // and its space
constexpr int kPad = 4;    // between a frame and the words in it
// Nothing around the blocks but what the code style adds.
const char* const kReset = "p, ul, li, table { margin: 0; padding: 0; text-indent: 0; } pre { margin: 0; }\n";

struct Rect {
  int x, y, w, h, lineWidth, radius;
  bool operator==(const Rect&) const = default;
};
std::ostream& operator<<(std::ostream& os, const Rect& r) {
  return os << r.x << "," << r.y << " " << r.w << "x" << r.h << " line " << r.lineWidth << " radius " << r.radius;
}
std::vector<Rect> drawn;  // what GfxRenderer::onRoundedRect saw

class CodeStyleLayout : public testing::Test {
 protected:
  fs::path work;
  int books = 0;
  bool codeStyle = true;
  bool embeddedStyle = true;
  bool hyphenation = false;
  bool bionic = false;
  CssTextAlign alignment = CssTextAlign::Justify;  // the reader's, which running text takes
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

  Section::BuildParams buildParams() const {
    Section::BuildParams p = params(codeStyle);
    p.viewportWidth = static_cast<uint16_t>(width);
    p.embeddedStyle = embeddedStyle;
    p.hyphenationEnabled = hyphenation;
    p.bionicReadingEnabled = bionic;
    p.paragraphAlignment = static_cast<uint8_t>(alignment);
    p.verticalText = verticalText;
    return p;
  }

  std::vector<PageView> layoutOnce(const std::string& body, const std::string& css, const bool arena) {
    const auto epub = book(body, css, language);
    const Section::BuildParams p = buildParams();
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
      Line line{x, y, {}, {}};
      for (uint16_t w = 0; w < block.wordCount(); ++w) {
        line.words.push_back({block.wordText(w), textX + block.wordXpos(w)});
      }
      for (uint16_t k = 0; k < block.annotationCount(); ++k) {
        const TextBlock::Annotation a = block.annotation(k);
        if (a.kind != TextBlock::AnnotationKind::Frame) continue;
        line.frames.push_back({textX + a.x, a.width, a.firstWord, a.wordCount});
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

  // Each frame `body`'s first page draws, the page drawn at (10, 20), in the pass `mode`.
  std::vector<Rect> drawnFrames(const std::string& body, const std::string& css = kReset,
                                const GfxRenderer::RenderMode mode = GfxRenderer::BW) {
    const auto epub = book(body, css, language);
    GfxRenderer renderer;
    Section section(epub, 0, renderer);
    EXPECT_TRUE(section.createSectionFile(buildParams(), {}, /*skipEviction=*/true));
    EXPECT_TRUE(section.loadSectionFile(buildParams()));
    const auto first = section.loadPageFromSectionFile();
    if (!first) {
      ADD_FAILURE() << "the page did not load";
      return {};
    }
    drawn.clear();
    GfxRenderer::onRoundedRect = [](const int x, const int y, const int w, const int h, const int line, const int r) {
      drawn.push_back({x, y, w, h, line, r});
    };
    renderer.setRenderMode(mode);
    first->render(renderer, /*fontId=*/1, 10, 20);
    GfxRenderer::onRoundedRect = nullptr;
    return drawn;
  }

  // What every frame of `view` is: 4 px wider at either end than the words it goes round, one for the words named
  // code* on a line, and inside the measure. Returns the frames seen.
  int expectWellFramed(const std::vector<PageView>& pages, const char* code = "code") const {
    int frames = 0;
    for (const PageView& view : pages) {
      for (const Line& line : view.lines) {
        SCOPED_TRACE("line at " + std::to_string(line.y));
        size_t first = line.words.size();
        size_t end = 0;
        for (size_t w = 0; w < line.words.size(); ++w) {
          if (line.words[w].text.rfind(code, 0) != 0) continue;
          first = std::min(first, w);
          end = w + 1;
        }
        if (first >= end) {
          EXPECT_TRUE(line.frames.empty());
          continue;
        }
        if (line.frames.size() != 1) {
          ADD_FAILURE() << line.frames.size() << " frames";
          continue;
        }
        const Frame& f = line.frames[0];
        ++frames;
        EXPECT_EQ(static_cast<int>(first), f.firstWord);
        EXPECT_EQ(static_cast<int>(end - first), f.wordCount);
        EXPECT_EQ(line.words[first].x - kPad, f.x);
        EXPECT_EQ(line.words[end - 1].x + widthOf(line.words[end - 1].text) + kPad, f.x + f.w);
        EXPECT_GE(f.x, 0);
        EXPECT_LE(f.x + f.w, width);
      }
    }
    return frames;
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

// ---- The frame around inline code ----

// The words of the run, with 4 px between them and the frame, and the word space outside it.
TEST_F(CodeStyleLayout, InlineCodeHasAFrame) {
  const PageView view = page("<p>aa <code>bb cc</code> dd</p>");
  ASSERT_EQ(1u, view.lines.size());
  const Line& line = view.lines[0];
  const int frame = widthOf("aa") + kSpace;
  const int inner = widthOf("bb") + kSpace + widthOf("cc");
  EXPECT_EQ((std::vector<Frame>{{frame, inner + 2 * kPad, 1, 2}}), line.frames);
  EXPECT_EQ((std::vector<Word>{{"aa", 0},
                               {"bb", frame + kPad},
                               {"cc", frame + kPad + widthOf("bb") + kSpace},
                               {"dd", frame + inner + 2 * kPad + kSpace}}),
            line.words);
}

TEST_F(CodeStyleLayout, AFrameStaysInsideTheLinesEdges) {
  const std::string css = std::string(kReset) + ".r { text-align: right }";
  const PageView view = page("<p><code>bb</code></p><p class=\"r\"><code>bb</code></p>", css);
  ASSERT_EQ(2u, view.lines.size());
  const int w = widthOf("bb") + 2 * kPad;
  EXPECT_EQ((std::vector<Frame>{{0, w, 0, 1}}), view.lines[0].frames);
  EXPECT_EQ(kPad, view.lines[0].words[0].x);
  EXPECT_EQ((std::vector<Frame>{{400 - w, w, 0, 1}}), view.lines[1].frames);
  EXPECT_EQ(400 - w + kPad, view.lines[1].words[0].x);
}

// Punctuation written against the code stands against its frame.
TEST_F(CodeStyleLayout, GluedPunctuationIsOutsideTheFrame) {
  const PageView view = page("<p>(<code>bb</code>).</p>");
  ASSERT_EQ(1u, view.lines.size());
  const Line& line = view.lines[0];
  const int frame = widthOf("(");
  const int w = widthOf("bb") + 2 * kPad;
  EXPECT_EQ((std::vector<Frame>{{frame, w, 1, 1}}), line.frames);
  EXPECT_EQ((std::vector<Word>{{"(", 0}, {"bb", frame + kPad}, {").", frame + w}}), line.words);
}

TEST_F(CodeStyleLayout, EachCodeElementHasItsOwnFrame) {
  const PageView apart = page("<p><code>aa</code> <code>bb</code><code>cc</code></p>");
  ASSERT_EQ(1u, apart.lines.size());
  const int aa = widthOf("aa") + 2 * kPad;
  const int bb = widthOf("bb") + 2 * kPad;
  const int cc = widthOf("cc") + 2 * kPad;
  EXPECT_EQ((std::vector<Frame>{{0, aa, 0, 1}, {aa + kSpace, bb, 1, 1}, {aa + kSpace + bb, cc, 2, 1}}),
            apart.lines[0].frames);

  // One inside another, or markup inside it, makes no frame of its own.
  const PageView nested = page("<p><code>aa <code>bb</code><i>cc</i>dd</code></p>");
  ASSERT_EQ(1u, nested.lines.size());
  const int inner = widthOf("aa") + kSpace + widthOf("bb") + widthOf("cc") + widthOf("dd");
  EXPECT_EQ((std::vector<Frame>{{0, inner + 2 * kPad, 0, 4}}), nested.lines[0].frames);
}

// A run the line break cuts has a closed frame on each line, both breakers, the lines justified or not.
TEST_F(CodeStyleLayout, ARunOverALineBreakHasAFrameOnEachLine) {
  for (const bool greedy : {false, true}) {
    for (const CssTextAlign align : {CssTextAlign::Left, CssTextAlign::Justify}) {
      SCOPED_TRACE(std::string(greedy ? "greedy" : "optimal") + (align == CssTextAlign::Left ? " left" : " justified"));
      hyphenation = greedy;
      alignment = align;
      const auto pages =
          layout("<p>" + words("lead", 5) + " <code>" + words("code", 40) + "</code> " + words("tail", 5) + "</p>");
      EXPECT_GE(expectWellFramed(pages), 4);
    }
  }
}

// The room of every frame on a line counts where the line is broken.
TEST_F(CodeStyleLayout, ALineOfManyFramesFitsTheMeasure) {
  std::string text;
  for (int i = 0; i < 80; ++i) text += "<code>i</code> aa ";
  for (const bool greedy : {false, true}) {
    SCOPED_TRACE(greedy);
    hyphenation = greedy;
    int frames = 0;
    for (const PageView& view : layout("<p>" + text + "</p>")) {
      for (const Line& line : view.lines) {
        frames += static_cast<int>(line.frames.size());
        const bool framedEnd = line.words.back().text == "i";
        EXPECT_LE(endOf(line) + (framedEnd ? kPad : 0), 400) << "line at " << line.y;
      }
    }
    EXPECT_EQ(80, frames);
  }
}

// The parser hands a long paragraph over in parts: a run that goes on in the next part is still one run.
TEST_F(CodeStyleLayout, ARunLaidOutInPartsHasAFrameOnEachLine) {
  for (const bool greedy : {false, true}) {
    SCOPED_TRACE(greedy);
    hyphenation = greedy;
    EXPECT_GE(expectWellFramed(layout("<p><code>" + words("code", 250) + "</code></p>")), 20);
  }
}

// A word wider than the line leaves room for the frame around each piece of it, and so does a hyphenated one.
TEST_F(CodeStyleLayout, ACutWordLeavesRoomForTheFrame) {
  std::string hyphenated;
  for (int i = 0; i < 30; ++i) hyphenated += std::string(i ? " " : "") + "hy\u00adphen\u00adation";
  for (const bool greedy : {false, true}) {
    SCOPED_TRACE(greedy);
    hyphenation = greedy;
    const auto cut = layout("<p><code>" + std::string(200, 'b') + "</code></p>");
    EXPECT_GE(expectWellFramed(cut, "b"), 3);
    const auto pages = layout("<p><code>" + hyphenated + "</code></p>");
    int hyphens = 0;
    for (const Line& line : pages.at(0).lines) {
      ASSERT_EQ(1u, line.frames.size());
      const Frame& f = line.frames[0];
      EXPECT_EQ(0, f.x);
      EXPECT_EQ(kPad, line.words[0].x);
      EXPECT_EQ(endOf(line) + kPad, f.w);
      EXPECT_LE(f.w, 400);
      if (line.words.back().text.back() == '-') ++hyphens;
    }
    EXPECT_EQ(greedy, hyphens > 0);
  }
}

// Spaces the text keeps are words of the run; those a line ends with hang past its end, outside the frame.
TEST_F(CodeStyleLayout, KeptSpacesAreInTheFrameButNotAtTheLinesEnd) {
  const std::string css = std::string(kReset) + ".w { white-space: pre-wrap }";
  std::string code;
  for (int i = 0; i < 40; ++i) code += (i ? "  code" : "code") + std::to_string(i);
  const PageView view = page("<p class=\"w\"><code>" + code + "</code></p>", css);
  ASSERT_GE(view.lines.size(), 5u);
  for (const Line& line : view.lines) {
    ASSERT_EQ(1u, line.frames.size());
    const Frame& f = line.frames[0];
    EXPECT_EQ(static_cast<int>(line.words.size()), f.wordCount);
    EXPECT_EQ(line.words[0].x - kPad, f.x);
    const Word& last = line.words[line.words.size() - (line.words.back().text == "  " ? 2 : 1)];
    EXPECT_EQ(last.x + widthOf(last.text) + kPad, f.x + f.w);
    EXPECT_LE(f.x + f.w, 400);
  }
}

// The halves Bionic Reading splits a word into are one word of the run.
TEST_F(CodeStyleLayout, BionicReadingKeepsTheFrame) {
  bionic = true;
  const PageView view = page("<p>before <code>reading bionic</code> after</p>");
  ASSERT_EQ(1u, view.lines.size());
  const Line& line = view.lines[0];
  ASSERT_EQ(8u, line.words.size()) << "two halves each";
  ASSERT_EQ(1u, line.frames.size());
  EXPECT_EQ(2, line.frames[0].firstWord);
  EXPECT_EQ(4, line.frames[0].wordCount);
  EXPECT_EQ(line.words[2].x - kPad, line.frames[0].x);
  EXPECT_EQ(line.words[6].x - kSpace, line.frames[0].x + line.frames[0].w);
}

TEST_F(CodeStyleLayout, AFrameInATableCell) {
  const PageView view = page("<table><tr><td>aa <code>bb</code></td><td><code>cc</code></td></tr></table>");
  ASSERT_EQ(2u, view.lines.size());
  EXPECT_EQ(-1, view.lines[0].x) << "the cells of a grid";
  const Line& aa = view.lines[0];
  const int bb = aa.words[0].x + widthOf("aa") + kSpace;
  EXPECT_EQ((std::vector<Frame>{{bb, widthOf("bb") + 2 * kPad, 1, 1}}), aa.frames);
  EXPECT_EQ(bb + kPad, aa.words[1].x);
  const Line& cc = view.lines[1];
  EXPECT_EQ((std::vector<Frame>{{aa.words[0].x, widthOf("cc") + 2 * kPad, 0, 1}}), cc.frames)
      << "from where the first cell's text starts";
  EXPECT_EQ(aa.words[0].x + kPad, cc.words[0].x);
}

// A word wider than its column is cut where the line ends, less the frame's padding: no frame runs into the next cell.
TEST_F(CodeStyleLayout, ACutWordsFramesStayInItsTableCell) {
  constexpr int kColumns = 8;
  std::string row;
  for (int i = 0; i < kColumns; ++i) row += "<td><code>Dehydrated</code></td>";
  for (const bool greedy : {false, true}) {
    for (const int pageWidth : {272, 460}) {  // 24 px inside a cell, the least a grid takes, and 47
      SCOPED_TRACE(std::to_string(pageWidth) + (greedy ? " greedy" : " optimal"));
      hyphenation = greedy;
      width = pageWidth;
      const PageView view = page("<table><tr>" + row + "</tr></table>");
      std::vector<std::string> cells(kColumns);
      for (const Line& line : view.lines) {
        ASSERT_LT(line.x, 0) << "the cells of a grid";
        ASSERT_EQ(1u, line.words.size());
        const std::string& text = line.words[0].text;
        cells.at(-line.x - 1) += text.back() == '-' ? text.substr(0, text.size() - 1) : text;
        EXPECT_EQ((std::vector<Frame>{{0, widthOf(text) + 2 * kPad, 0, 1}}), line.frames);
        EXPECT_LE(widthOf(text) + 2 * kPad, (width + kColumns - 1) / kColumns - 2 * TABLE_CELL_PADDING) << text;
      }
      EXPECT_EQ(std::vector<std::string>(kColumns, "Dehydrated"), cells);
    }
  }
}

// The last line of a page is laid out again without its hyphenation, and the word is whole again, in the same run.
TEST_F(CodeStyleLayout, AWordJoinedAtThePagesFootKeepsTheFrame) {
  hyphenation = true;
  std::string code;
  for (int i = 0; i < 1000; ++i) {
    code += std::string(i ? " " : "") + "hy\u00adphen" + std::string(i % 7, 'e') + "\u00adation";
  }
  const auto pages = layout("<p><code>" + code + "</code></p>");
  ASSERT_GE(pages.size(), 10u);  // about every third line ends in a hyphen, so some last lines were laid out again
  int hyphens = 0;
  for (const PageView& view : pages) {
    for (const Line& line : view.lines) {
      ASSERT_EQ(1u, line.frames.size());
      EXPECT_EQ((Frame{0, endOf(line) + kPad, 0, static_cast<int>(line.words.size())}), line.frames[0]);
      EXPECT_LE(line.frames[0].w, width);
      if (line.words.back().text.back() == '-') ++hyphens;
    }
    EXPECT_NE('-', view.lines.back().words.back().text.back()) << "a page ends inside a word";
  }
  EXPECT_GE(hyphens, 50);
}

// A <pre> has its bar, and the <code> most books put in it adds nothing; nor do other tags that mean code.
TEST_F(CodeStyleLayout, NoFrameInAPre) {
  const PageView view = page("<pre><code>one two</code></pre><p>a <kbd>b</kbd> <tt>c</tt></p>");
  EXPECT_EQ(1u, view.boxes.size());
  EXPECT_EQ(page("<pre>one two</pre><p>a b c</p>"), view);
  EXPECT_EQ(page("<pre>onetwo.</pre>"), page("<pre>one<code>two</code>.</pre>")) << "nor does it cut a word";
  const PageView cell = page("<table><tr><td><pre><code>one</code></pre></td></tr></table>");
  ASSERT_EQ(1u, cell.lines.size());
  EXPECT_TRUE(cell.lines[0].frames.empty());
}

TEST_F(CodeStyleLayout, TheFrameStaysWithTheBooksStyleOff) {
  embeddedStyle = false;
  const PageView view = page("<p>aa <code>bb</code></p>");
  ASSERT_EQ(1u, view.lines.size());
  const Line& line = view.lines[0];
  EXPECT_EQ((std::vector<Frame>{{line.words[1].x - kPad, widthOf("bb") + 2 * kPad, 1, 1}}), line.frames);
}

TEST_F(CodeStyleLayout, WithoutTheStyleInlineCodeIsPlainText) {
  codeStyle = false;
  EXPECT_EQ(page("<p>aa bb cc dd</p>"), page("<p>aa <code>bb cc</code> dd</p>"));
}

// A bidi line stores its words in the order they are read across the page, each named by its place there. A run of
// words that stay together on the line has its frame around them, whichever way they run.
TEST_F(CodeStyleLayout, AFrameInRightToLeftText) {
  const std::string word = "\u0643\u0644\u0645\u0629";
  const std::string other = "\u0623\u062e\u0631\u0649";
  for (const std::string& code : {std::string("git add"), other + " " + other}) {
    SCOPED_TRACE(code);
    const PageView view = page("<p dir=\"rtl\">" + word + " <code>" + code + "</code> " + word + "</p>");
    ASSERT_EQ(1u, view.lines.size());
    const Line& line = view.lines[0];
    ASSERT_EQ(4u, line.words.size());
    EXPECT_EQ(400, endOf(line));
    ASSERT_EQ(1u, line.frames.size());
    const Frame& f = line.frames[0];
    EXPECT_EQ(1, f.firstWord);
    EXPECT_EQ(2, f.wordCount);
    EXPECT_EQ(line.words[1].x - kPad, f.x);
    EXPECT_EQ(line.words[2].x + widthOf(line.words[2].text) + kPad, f.x + f.w);
    EXPECT_EQ(line.words[0].x + widthOf(line.words[0].text) + kSpace, f.x);
    EXPECT_EQ(line.words[3].x - kSpace, f.x + f.w);
  }
  // At the line's start side, and over a line break.
  const PageView start = page("<p dir=\"rtl\"><code>git</code> " + word + "</p>");
  ASSERT_EQ(1u, start.lines.size());
  EXPECT_EQ((std::vector<Frame>{{400 - widthOf("git") - 2 * kPad, widthOf("git") + 2 * kPad, 1, 1}}),
            start.lines[0].frames);
  EXPECT_GE(
      expectWellFramed(layout("<p dir=\"rtl\">" + word + " <code>" + words("code", 40) + "</code> " + word + "</p>")),
      4);
}

// The order of the line can put other text inside a run: "abc" written after two Hebrew words, the second with it in
// the code, stands to the right of both. One frame would go round the first word too, so there is none, and no room.
TEST_F(CodeStyleLayout, NoFrameAroundARunTheLineTakesApart) {
  const std::string body = "<p>\u05e2\u05d1\u05e8\u05d9\u05ea <code>\u05d0\u05d1\u05d2 abc</code> <code>de</code></p>";
  const PageView view = page(body);
  ASSERT_EQ(1u, view.lines.size());
  const Line& line = view.lines[0];
  ASSERT_EQ(4u, line.words.size());
  EXPECT_EQ("abc", line.words[2].text);
  EXPECT_EQ((std::vector<Frame>{{line.words[3].x - kPad, widthOf("de") + 2 * kPad, 3, 1}}), line.frames);
  codeStyle = false;
  const PageView plain = page(body);
  for (size_t w = 0; w < 3; ++w) EXPECT_EQ(plain.lines.at(0).words.at(w), line.words[w]);
}

// The frame is not made for a column: its padding would run down it, and its box stand across.
TEST_F(CodeStyleLayout, NoFrameInAVerticalSection) {
  verticalText = VerticalText::On;
  language = "ja";
  const std::string body = "<p>\u65e5\u672c <code>ab</code> \u8a9e</p>";
  const PageView view = page(body);
  codeStyle = false;
  EXPECT_EQ(page(body), view);
}

// Beside text whose gaps and marks give way to fit the line (push-in), the padding stays.
TEST_F(CodeStyleLayout, TheFrameKeepsItsRoomInChineseText) {
  language = "zh";
  std::string text;
  for (int i = 0; i < 40; ++i) text += "\u4e2d\u6587\uff0c<code>code" + std::to_string(i) + "</code>\u5b57\u3002";
  int frames = 0;
  for (const PageView& view : layout("<p>" + text + "</p>")) {
    for (const Line& line : view.lines) {
      for (const Frame& f : line.frames) {
        ++frames;
        ASSERT_EQ(1, f.wordCount);
        const Word& w = line.words[f.firstWord];
        EXPECT_EQ(w.x - kPad, f.x) << w;
        EXPECT_EQ(widthOf(w.text) + 2 * kPad, f.w) << w;
        EXPECT_GE(f.x, 0);
        EXPECT_LE(f.x + f.w, 400);
        if (f.firstWord + 1 < static_cast<int>(line.words.size())) {
          EXPECT_GE(line.words[f.firstWord + 1].x, f.x + f.w) << w;
        }
      }
    }
  }
  EXPECT_EQ(40, frames);
}

// The quarter em between Chinese and Latin text gives half of itself to a line that is a little too long; the padding
// beside it gives nothing.
TEST_F(CodeStyleLayout, PushInTakesNothingFromThePadding) {
  language = "zh";
  alignment = CssTextAlign::Left;
  hyphenation = true;  // the greedy breaker, which pushes a line in as far as it goes
  std::string text;
  for (int i = 0; i < 60; ++i) text += "\u4e2d\u6587<code>ab</code>";
  constexpr int kQuarterEm = 4;
  int narrowed = 0;
  for (width = 380; width < 396; width += 2) {
    SCOPED_TRACE(width);
    for (const PageView& view : layout("<p>" + text + "</p>")) {
      for (const Line& line : view.lines) {
        EXPECT_LE(endOf(line), width);
        for (const Frame& f : line.frames) {
          EXPECT_EQ(line.words[f.firstWord].x - kPad, f.x);
          if (f.firstWord == 0) continue;
          const Word& before = line.words[f.firstWord - 1];
          const int gap = f.x - (before.x + widthOf(before.text));
          EXPECT_GE(gap, kQuarterEm / 2);
          EXPECT_LE(gap, kQuarterEm);
          if (gap < kQuarterEm) ++narrowed;
        }
      }
    }
  }
  EXPECT_GT(narrowed, 0) << "no line was pushed in";
}

// ---- The frame drawn ----

// A rounded outline of 1 px, from 3 px under the line's top to 2 px into the next line, as the Markdown reader draws
// it. Around smaller words it is as much smaller, about their own height.
TEST_F(CodeStyleLayout, TheFrameIsDrawnAroundTheWordsHeight) {
  const int bb = widthOf("bb") + 2 * kPad;
  EXPECT_EQ((std::vector<Rect>{{10 + widthOf("aa") + kSpace, 20 + 3, bb, kLine - 1, 1, 4}}),
            drawnFrames("<p>aa <code>bb</code></p>"));

  const std::string css = std::string(kReset) + "code { font-size: 0.5em }";
  const std::vector<Rect> small = drawnFrames("<p>aa <code>bb</code></p>", css);
  ASSERT_EQ(1u, small.size());
  EXPECT_EQ(20 + 18 - 9 + 3, small[0].y) << "its ascender above the shared baseline";
  EXPECT_EQ(kLine / 2 - 1, small[0].h);
  // The run's tallest word counts.
  const std::vector<Rect> mixed =
      drawnFrames("<p>aa <code>bb <span style=\"font-size: 2em\">cc</span></code></p>", css);
  ASSERT_EQ(1u, mixed.size());
  EXPECT_EQ(20 + 3, mixed[0].y);
  EXPECT_EQ(kLine - 1, mixed[0].h);
}

// In the black-and-white pass alone, as a box is (PageBox::render): in a gray plane a line would clear bits.
TEST_F(CodeStyleLayout, TheFrameIsDrawnInTheBlackAndWhitePassOnly) {
  EXPECT_EQ(1u, drawnFrames("<p>aa <code>bb</code></p>").size());
  EXPECT_EQ(0u, drawnFrames("<p>aa <code>bb</code></p>", kReset, GfxRenderer::GRAYSCALE_LSB).size());
  EXPECT_EQ(0u, drawnFrames("<p>aa <code>bb</code></p>", kReset, GfxRenderer::GRAYSCALE_MSB).size());
}
