// The lines a book gives a table's cell. What has to hold:
//   1. A <br> and a line feed that a <pre> keeps start a line of the cell, and so does a block in it, at its start and
//   at
//      its end. Once the words of all of them ran on in one paragraph.
//   2. Each of those lines wraps for itself, and the last one of each is not stretched.
//   3. None of them makes an empty line: not one that nothing stands before or after, nor two in a row.
//   4. A row too long for the grid is set as paragraphs, with the same lines and every word: a block's first line has
//      its paragraph's indent there, whether the words were still held for the grid or not.
//   5. Where the row's limit falls inside a line, the line goes on, and so it does where a long cell's parts meet.
//   6. An element open over a line's end goes on in the next line with the direction it forces, but not in a block in
//      it, and it ends where it closes.
//   7. A build that is lent an arena gives the same.
// What a preview makes of it is in PagePreviewTest.cpp, the width of the columns in TableColumnsTest.cpp.
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <functional>
#include <map>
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

  // What is drawn of each line, from left to right, the lines parted by '|': a grid's cells' and the page's own.
  std::string drawn(const std::string& body) {
    std::string out;
    const auto add = [&out](const TextBlock& line) {
      if (line.wordCount() == 0) return;
      std::vector<std::pair<int, std::string>> words;
      for (uint16_t w = 0; w < line.wordCount(); ++w) words.emplace_back(line.wordXpos(w), line.wordDrawText(w));
      std::sort(words.begin(), words.end());
      for (size_t w = 0; w < words.size(); ++w) out += (w != 0 ? " " : out.empty() ? "" : "|") + words[w].second;
    };
    eachElement(body, [&add](const PageElement& element, GfxRenderer&) {
      if (element.getTag() == TAG_PageLine) add(*static_cast<const PageLine&>(element).getBlock());
      if (element.getTag() != TAG_PageTable) return;
      for (const auto& row : static_cast<const PageTableFragment&>(element).getRows()) {
        for (const auto& cell : row.cells) {
          for (const auto& line : cell.lines) add(*line);
        }
      }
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

// The row's limit falls on any word of a line. The page ended its line there, and set the words after it as a paragraph
// of their own, with its indent. `before` words in the cell before move the limit along the line.
TEST_F(CellLines, GoOnWhereTheRowsLimitFalls) {
  for (const bool glued : {false, true}) {
    for (int before = 1; before <= 12; ++before) {
      SCOPED_TRACE(std::to_string(before) + (glued ? " words before, glued" : " words before"));
      std::string first;
      for (int i = 0; i < before; ++i) first += "x ";
      std::string text;
      for (int i = 0; i < 300; ++i) text += glued ? "wo<i>rd</i> " : "word ";
      std::vector<PageText> lines =
          pageLines("<table><tr><td>" + first + "</td><td>" + text + "</td></tr></table><p>after</p>");
      ASSERT_GT(lines.size(), 10u);
      EXPECT_EQ(lines.front().text.front(), 'x');
      lines.erase(lines.begin());
      EXPECT_EQ(lines.back().text, "after");
      lines.pop_back();
      EXPECT_EQ(lines.front().x, 18);
      // Every line between the first, which is indented, and the last holds the same words.
      for (size_t i = 1; i + 1 < lines.size(); ++i) {
        EXPECT_EQ(lines[i], (PageText{lines[1].text, 0})) << "line " << i << " of " << lines.size();
      }
      EXPECT_EQ(lines.back().x, 0);
      size_t words = 0;
      for (const PageText& line : lines)
        words += static_cast<size_t>(std::count(line.text.begin(), line.text.end(), ' ')) + 1;
      EXPECT_EQ(words, glued ? 600u : 300u);
    }
  }
}

// A cell set as paragraphs goes out by the part, as a long paragraph of the page does, and breaks where that breaks. It
// counted the bytes of its text from its start, not from the last part: past 4 KB every word was a part.
TEST_F(CellLines, OfALongParagraphAreThoseOfThePages) {
  std::string text;
  uint32_t seed = 1;
  for (int i = 0; i < 1500; ++i) {
    seed = seed * 1103515245u + 12345u;
    text += std::string(1 + (seed >> 16) % 11, static_cast<char>('a' + i % 26)) + " ";
  }
  const std::vector<PageText> plain = pageLines("<p>" + text + "</p>");
  ASSERT_GT(plain.size(), 100u);
  // The words of a table in a cell are never held for a grid.
  EXPECT_EQ(pageLines("<table><tr><td><table><tr><td>" + text + "</td></tr></table></td></tr></table>"), plain);
}

// A row that is no grid follows the reader's Hyphenation, as the text around the table does. A grid's cell does not.
TEST_F(CellLines, OfARowSetAsParagraphsAreHyphenated) {
  const std::string text =
      "Internationalisation notwithstanding, the extraordinarily uncharacteristic representatives misunderstood the "
      "incomprehensible constitutional responsibilities overwhelmingly.";
  const auto hyphens = [](const std::vector<PageText>& lines) {
    return std::count_if(lines.begin(), lines.end(),
                         [](const PageText& line) { return !line.text.empty() && line.text.back() == '-'; });
  };
  const std::string streamed = "<table><tr><td>" + text + "<table><tr><td>in</td></tr></table></td></tr></table>";
  const std::string narrow = "<table><tr><td>" + text + "</td><td>" + text + "</td></tr></table>";
  // Too narrow for the row's two columns: they would be taller than the page.
  profile.viewportWidth = 199;
  profile.viewportHeight = 327;
  for (const std::string& body : {streamed, narrow}) {
    profile.hyphenationEnabled = false;
    EXPECT_GT(pageLines(body).size(), 10u) << body;
    EXPECT_EQ(hyphens(pageLines(body)), 0) << body;
    profile.hyphenationEnabled = true;
    EXPECT_GE(hyphens(pageLines(body)), hyphens(pageLines("<p>" + text + "</p>"))) << body;
  }
  EXPECT_GT(hyphens(pageLines("<p>" + text + "</p>")), 2);

  profile.viewportWidth = 460;
  const std::vector<std::string> grid = cells(narrow);
  EXPECT_EQ(grid.size(), 2u);
  for (const std::string& cell : grid) EXPECT_EQ(cell.find('-'), std::string::npos) << cell;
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

// A forced direction (<bdo>) opens and closes in the text. Its closer was lost where a line of the cell ended inside
// the element, and the rest of the cell stood in it.
TEST_F(CellLines, GoOnInAForcedDirectionAsFarAsItsElementGoes) {
  const std::string rtl = "<bdo dir=\"rtl\">";
  const std::pair<std::string, std::string> cases[] = {
      {rtl + "abc</bdo> def<br/>ghi", "cba def|ghi"},
      {rtl + "abc<br/>def</bdo> ghi", "cba|fed ghi"},
      {rtl + "one two<br/>three four</bdo> five<br/>six", "owt eno|ruof eerht five|six"},
      {"<span style=\"white-space: pre-line\">" + rtl + "abc\ndef</bdo> ghi</span>", "cba|fed ghi"},
      {rtl + "abc<p>def</p>ghi</bdo> jkl", "cba|def|ihg jkl"},
      {rtl + "abc<p>def</p></bdo> jkl", "cba|def|jkl"},
      {rtl + "<p>abc</p>def<br/>ghi</bdo> jkl", "abc|fed|ihg jkl"},
      {rtl + "abc<div>def<p>ghi</p>jkl<br/>mno</div>pqr</bdo> stu", "cba|def|ghi|jkl|mno|rqp stu"},
      {"<div style=\"unicode-bidi: bidi-override; direction: rtl\">abc<p>def</p>ghi</div>jkl", "cba|def|ihg|jkl"},
      {rtl + "abc" + rtl + "def<br/>ghi</bdo>jkl</bdo> mno", "fedcba|lkjihg mno"},
  };
  for (const auto& [content, want] : cases) {
    SCOPED_TRACE(content);
    EXPECT_EQ(drawn("<table><tr><td>" + content + "</td></tr></table>"), want);
    // The words of a table in a cell are set as the page's paragraphs.
    EXPECT_EQ(drawn("<table><tr><td><table><tr><td>" + content + "</td></tr></table></td></tr></table>"), want);
  }
  EXPECT_EQ(drawn("<table><tr><td>" + rtl + "abc<table><tr><td>def</td></tr></table>ghi</bdo></td></tr></table>"),
            "cba|def|ihg");
  // Not into the cells of a table in the element.
  EXPECT_EQ(drawn(rtl + "<table><tr><td>abc<p>def</p>ghi<br/>jkl</td></tr></table></bdo>"), "abc|def|ghi|jkl");
  // Nor of one in the cell: right after the element's start, a block, a line's end or another table.
  const std::string abc = "<table><tr><td>abc</td></tr></table>";
  const std::string def = "<table><tr><td>def</td></tr></table>";
  const std::pair<std::string, std::string> inner[] = {
      {"<div style=\"unicode-bidi: bidi-override; direction: rtl\">" + abc + "</div>jkl", "abc|jkl"},
      {rtl + "one<p>two</p>" + abc + "three</bdo>", "eno|two|abc|eerht"},
      {rtl + "one<br/>" + abc + "</bdo> jkl", "eno|abc|jkl"},
      {rtl + abc + def + "ghi</bdo>", "abc|def|ihg"},
  };
  for (const auto& [content, want] : inner) {
    EXPECT_EQ(drawn("<table><tr><td>" + content + "</td></tr></table>"), want) << content;
  }
}

// The element's text goes out by the part in a cell set as paragraphs: it goes on over the parts, and not further.
TEST_F(CellLines, GoOnInAForcedDirectionOverThePartsOfALongCell) {
  const auto times = [](const int count, const std::string& word) {
    std::string out;
    for (int i = 0; i < count; ++i) out += word + " ";
    return out;
  };
  const std::string content =
      "<bdo dir=\"rtl\">" + times(500, "abc") + "<br/>" + times(500, "def") + "</bdo> " + times(500, "ghi");
  std::string all = drawn("<table><tr><td>" + content + "</td></tr></table>");
  std::replace(all.begin(), all.end(), '|', ' ');
  std::istringstream words(all);
  std::map<std::string, int> counts;
  for (std::string word; words >> word;) ++counts[word];
  EXPECT_EQ(counts, (std::map<std::string, int>{{"cba", 500}, {"fed", 500}, {"ghi", 500}}));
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
