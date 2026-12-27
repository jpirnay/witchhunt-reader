// The lines a book gives a table's cell. What has to hold:
//   1. A <br> and a line feed that a <pre> keeps start a line of the cell, and so does a block in it, at its start and
//   at
//      its end. Once the words of all of them ran on in one paragraph.
//   2. Each of those lines wraps for itself, and the last one of each is not stretched.
//   3. None of them makes an empty line: not one that nothing stands before or after, nor two in a row.
//   4. A row too long for the grid is set as paragraphs, with the same lines and every word: a block's first line has
//      its paragraph's indent there, whether the words were still held for the grid or not.
//   5. A build that is lent an arena gives the same.
// What a preview makes of it is in PagePreviewTest.cpp, the width of the columns in TableColumnsTest.cpp.
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

#include "Epub/Page.h"
#include "GfxRenderer.h"
#include "PipelineRunner.h"
#include "SyntheticBook.h"

namespace fs = std::filesystem;

namespace {

struct CellLines : testing::Test {
  fs::path work;
  int books = 0;
  std::string language = "en";
  pipeline_harness::Profile profile;

  void SetUp() override {
    work = fs::temp_directory_path() / ("epub_cell_lines_" + std::to_string(getpid()) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  void eachElement(const std::string& body, const std::function<void(const PageElement&, GfxRenderer&)>& onElement) {
    const std::string epub = syntheticBook(work, books, body, {}, language)->getPath();
    const std::string cache = (work / ("cache" + std::to_string(books++))).string();
    EXPECT_TRUE(pipeline_harness::forEachPage(epub, cache, profile,
                                              [&](int, const Section&, const Page& page, GfxRenderer& renderer) {
                                                for (const auto& element : page.elements) onElement(*element, renderer);
                                              }));
  }

  static std::string textOf(const TextBlock& line) {
    std::string text;
    for (uint16_t w = 0; w < line.wordCount(); ++w) text += (w == 0 ? "" : " ") + std::string(line.wordText(w));
    return text;
  }

  // The grid's cells, one after the other, their lines parted by '|'.
  std::vector<std::string> cells(const std::string& body) {
    std::vector<std::string> out;
    eachElement(body, [&out](const PageElement& element, GfxRenderer&) {
      if (element.getTag() != TAG_PageTable) return;
      for (const auto& row : static_cast<const PageTableFragment&>(element).getRows()) {
        for (const auto& cell : row.cells) {
          std::string& text = out.emplace_back();
          for (const auto& line : cell.lines) text += (text.empty() ? "" : "|") + textOf(*line);
        }
      }
    });
    return out;
  }

  struct PageText {
    std::string text;
    int x = 0;  // of its first word
    bool operator==(const PageText&) const = default;
  };
  // The page's own lines, which a row that is no grid is set in.
  std::vector<PageText> pageLines(const std::string& body) {
    std::vector<PageText> out;
    eachElement(body, [&out](const PageElement& element, GfxRenderer&) {
      if (element.getTag() != TAG_PageLine) return;
      const TextBlock& line = *static_cast<const PageLine&>(element).getBlock();
      if (line.wordCount() != 0) out.push_back({textOf(line), element.xPos + line.wordXpos(0)});
    });
    return out;
  }

  // The first cell of a row of two, whose other one is short.
  std::string cell(const std::string& content) {
    const std::vector<std::string> all = cells("<table><tr><td>" + content + "</td><td>other</td></tr></table>");
    EXPECT_EQ(all.size(), 2u) << content;
    if (all.size() != 2) return "";
    // A row runs from right to left in a book that does.
    const size_t first = language == "he" ? 1 : 0;
    EXPECT_EQ(all[1 - first], "other") << content;
    return all[first];
  }
};

std::ostream& operator<<(std::ostream& out, const CellLines::PageText& line) {
  return out << line.x << ": " << line.text;
}

TEST_F(CellLines, AreTheBooksOwn) {
  EXPECT_EQ(cell("one<br/>two"), "one|two");
  EXPECT_EQ(cell("one <br/> two three<br/>four"), "one|two three|four");
  EXPECT_EQ(cell("<p>one</p><p>two</p>"), "one|two");
  EXPECT_EQ(cell("one<p>two</p>three"), "one|two|three");
  EXPECT_EQ(cell("<div>one<div>two</div></div>three"), "one|two|three");
  EXPECT_EQ(cell("<h3>one</h3>two"), "one|two");
  EXPECT_EQ(cell("<center>one</center><blockquote>two</blockquote><address>three</address>"), "one|two|three");
  EXPECT_EQ(cell("<dl><dt>one</dt><dd>two</dd></dl>"), "one|two");
  EXPECT_EQ(cell("one<hr/>two"), "one|two");
}

TEST_F(CellLines, StartInsideAnElementOfTheLineToo) {
  EXPECT_EQ(cell("<b>one<br/>two</b> three"), "one|two three");
  EXPECT_EQ(cell("<i>one</i><br/><i>two</i>"), "one|two");
  EXPECT_EQ(cell("one<span><br/></span>two"), "one|two");
  EXPECT_EQ(cell("<a href=\"#x\">one<br/>two</a><br/>three"), "one|two|three");
  EXPECT_EQ(cell("on<b>e</b><br/>tw<b>o</b>"), "on e|tw o");
}

TEST_F(CellLines, AreNeverEmpty) {
  EXPECT_EQ(cell("one<br/><br/><br/>two"), "one|two");
  EXPECT_EQ(cell("<br/>one<br/>"), "one");
  EXPECT_EQ(cell("<p>one</p><p></p>\n<p> </p><p>two</p>"), "one|two");
  EXPECT_EQ(cell("<p>one<br/></p><p><br/>two</p>"), "one|two");
  EXPECT_EQ(cell("<br/>"), "");
}

TEST_F(CellLines, AreThoseThatAPreKeeps) {
  // A <pre> keeps its spaces, each run of them a word of its own.
  EXPECT_EQ(cell("<pre>one\ntwo three\n\nfour\n</pre>"), "one|two   three|four");
  EXPECT_EQ(cell("<span style=\"white-space: pre-line\">one\ntwo</span>"), "one|two");
  EXPECT_EQ(cell("one\ntwo"), "one two");
  // The spaces a line starts with are its own.
  const std::vector<std::string> all = cells("<table><tr><td><pre>if x:\n    y = 1</pre></td></tr></table>");
  ASSERT_EQ(all.size(), 1u);
  EXPECT_EQ(all[0].substr(0, 8), "if   x:|") << all[0];
  EXPECT_NE(all[0].find("     y"), std::string::npos) << all[0];
}

TEST_F(CellLines, StandInAnyScript) {
  language = "zh-TW";
  // 孫悟空<br/>須菩提: one character each a word.
  EXPECT_EQ(cell("\xE5\xAD\xAB\xE6\x82\x9F\xE7\xA9\xBA<br/>\xE9\xA0\x88\xE8\x8F\xA9\xE6\x8F\x90"),
            "\xE5\xAD\xAB \xE6\x82\x9F \xE7\xA9\xBA|\xE9\xA0\x88 \xE8\x8F\xA9 \xE6\x8F\x90");
  language = "he";
  const std::string shalom = "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D";
  EXPECT_EQ(cell(shalom + "<br/>" + shalom + " " + shalom), shalom + "|" + shalom + " " + shalom);
  EXPECT_EQ(cell("<p>" + shalom + "</p><p>one</p>"), shalom + "|one");
}

const std::string kWords = "alpha bravo charlie delta echo foxtrot golf hotel";

// Every line of the text wraps where a cell with that line alone does, with the breaker that weighs all lines and with
// the one that hyphenates.
TEST_F(CellLines, WrapEachForItself) {
  for (const bool hyphenates : {false, true}) {
    profile.hyphenationEnabled = hyphenates;
    for (uint16_t width = 150; width <= 460; width += 31) {
      SCOPED_TRACE(std::to_string(width) + (hyphenates ? " px, hyphenated" : " px"));
      profile.viewportWidth = width;
      const std::vector<std::string> alone = cells("<table><tr><td>" + kWords + "</td></tr></table>");
      ASSERT_EQ(alone.size(), 1u);
      ASSERT_NE(alone[0].find('|'), std::string::npos);
      const std::string both = alone[0] + "|" + alone[0];
      EXPECT_EQ(cells("<table><tr><td>" + kWords + "<br/>" + kWords + "</td></tr></table>"),
                std::vector<std::string>{both});
      EXPECT_EQ(cells("<table><tr><td><p>" + kWords + "</p><p>" + kWords + "</p></td></tr></table>"),
                std::vector<std::string>{both});
    }
  }
}

TEST_F(CellLines, AreNotStretchedWhereTheyEnd) {
  int looked = 0;
  eachElement("<table><tr><td>one two<br/>" + kWords + "<br/>six seven</td></tr></table>",
              [&looked](const PageElement& element, GfxRenderer& renderer) {
                if (element.getTag() != TAG_PageTable) return;
                for (const auto& line : static_cast<const PageTableFragment&>(element).getRows()[0].cells[0].lines) {
                  const std::string text = textOf(*line);
                  if (text != "one two" && text != "six seven") continue;
                  ++looked;
                  const int gap =
                      line->wordXpos(1) - renderer.getTextAdvanceX(1, line->wordText(0), line->wordStyle(0));
                  EXPECT_LE(gap, renderer.getSpaceWidth(1, EpdFontFamily::REGULAR) + 1) << text;
                }
              });
  EXPECT_EQ(looked, 2);
}

// `count` lines, numbered from `first`, each ended by `end` after `start`.
std::string numbered(const int count, const char* const start, const char* const end, const int first = 0) {
  std::string out;
  for (int i = first; i < first + count; ++i) out += start + std::string("line") + std::to_string(i) + end;
  return out;
}

std::vector<std::string> numbersOf(const std::vector<CellLines::PageText>& lines) {
  std::vector<std::string> out;
  for (const CellLines::PageText& line : lines) {
    if (line.text.rfind("line", 0) == 0) out.push_back(line.text);
  }
  return out;
}

// More lines than a grid's cell holds, or a row the page has no room for: the row is set as paragraphs, each line on
// its own, wherever in the row the long cell stands.
TEST_F(CellLines, OfALongCellAreAllThere) {
  profile.viewportHeight = 3000;  // the row's height is not what ends the grid
  for (const auto& [start, end] : {std::pair{"", "<br/>"}, {"<p>", "</p>"}}) {
    for (const int count : {63, 64, 65, 70, 300}) {
      std::vector<std::string> want;
      for (int i = 0; i < count; ++i) want.push_back("line" + std::to_string(i));
      const std::string longCell = "<td>" + numbered(count, start, end) + "</td>";
      for (const std::string& row : {longCell + "<td>b</td><td>c</td>", "<td>b</td>" + longCell + "<td>c</td>",
                                     "<td>b</td><td>c</td>" + longCell}) {
        SCOPED_TRACE(std::to_string(count) + " lines, " + row.substr(0, 40));
        const std::string body =
            "<p>before</p><table><tr>" + row + "</tr><tr><td>x</td><td>y</td><td>z</td></tr>" + "</table><p>after</p>";
        const std::vector<std::string> grid = cells(body);
        const std::vector<PageText> lines = pageLines(body);
        std::vector<std::string> words;
        for (const PageText& line : lines) words.push_back(line.text);
        if (count <= 64) {
          std::string joined;
          for (const std::string& line : want) joined += (joined.empty() ? "" : "|") + line;
          EXPECT_EQ(std::count(grid.begin(), grid.end(), joined), 1);
          EXPECT_EQ(grid.size(), 6u);
        } else {
          EXPECT_EQ(numbersOf(lines), want);
          EXPECT_EQ(std::count(words.begin(), words.end(), "b"), 1);
          EXPECT_EQ(std::count(words.begin(), words.end(), "c"), 1);
          EXPECT_EQ(grid, (std::vector<std::string>{"x", "y", "z"}));
        }
        ASSERT_FALSE(words.empty());
        EXPECT_EQ(words.front(), "before");
        EXPECT_EQ(words.back(), "after");
      }
    }
  }
}

// The row's own limit, on the bytes of its words, is met in the middle of a cell: the words before go out as they were
// held for the grid, the ones after as they come. Nothing on the page tells the two apart.
TEST_F(CellLines, AreTheSameBeforeAndAfterTheRowsLimit) {
  std::string cellText;
  for (int i = 0; i < 90; ++i) {
    cellText += "<p>line" + std::to_string(i) + " a b c<br/>then" + std::to_string(i) + "</p>";
  }
  const std::vector<PageText> lines = pageLines("<table><tr><td>first</td><td>" + cellText + "</td></tr></table>");
  ASSERT_EQ(lines.size(), 181u);
  EXPECT_EQ(lines[0].text, "first");
  for (int i = 0; i < 90; ++i) {
    // A paragraph's one em, 18 px in the host's font, and none after a <br>.
    EXPECT_EQ(lines[1 + 2 * i], (PageText{"line" + std::to_string(i) + " a b c", 18}));
    EXPECT_EQ(lines[2 + 2 * i], (PageText{"then" + std::to_string(i), 0}));
  }
}

// A cell of a table in a cell, whose words are never held for a grid.
TEST_F(CellLines, StandInATableInACell) {
  const std::vector<PageText> lines = pageLines(
      "<table><tr><td>outer<table><tr><td>one<br/>two<p>three</p></td><td>four<br/><br/>five</td></tr></table>"
      "rest<br/>end</td></tr></table>");
  std::vector<std::string> words;
  for (const PageText& line : lines) words.push_back(line.text);
  EXPECT_EQ(words, (std::vector<std::string>{"outer", "one", "two", "three", "four", "five", "rest", "end"}));
}

TEST_F(CellLines, AreTheSameInABuildThatIsLentAnArena) {
  std::string body;
  for (int row = 0; row < 40; ++row) {
    body += "<tr><td>row<br/>" + std::to_string(row) + "</td><td><p>" + kWords + "</p><p>" + kWords + "</p></td></tr>";
  }
  body = "<table>" + body + "</table>";
  const std::vector<std::string> heap = cells(body);
  ASSERT_EQ(heap.size(), 80u);
  EXPECT_EQ(heap[78], "row|39");
  const std::string epub = syntheticBook(work, books, body)->getPath();
  const auto dumped = [&](const size_t arenaBytes) {
    profile.lentArenaBytes = arenaBytes;
    std::ostringstream out;
    const std::string cache = (work / ("cache" + std::to_string(books++))).string();
    EXPECT_TRUE(pipeline_harness::runAndDump(epub, cache, profile, out));
    return out.str();
  };
  EXPECT_EQ(dumped(0), dumped(48 * 1024));
}

}  // namespace
