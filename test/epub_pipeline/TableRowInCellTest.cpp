// A table row that opens before the row above it is closed: broken markup, but a book may have it. As in a browser, it
// ends the open cell and its row. What has to hold:
//   1. Every word is laid out once, in the row it stands in, whether the rows are a grid or go out as paragraphs.
//   2. The cell the row ends takes no word any more: it is gone with its row.
#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <string>

#include "Epub/Page.h"
#include "GfxRenderer.h"
#include "PipelineRunner.h"
#include "SyntheticBook.h"

namespace fs = std::filesystem;

namespace {

void addWords(std::string& out, const TextBlock& line) {
  for (uint16_t w = 0; w < line.wordCount(); ++w) {
    if (!out.empty() && out.back() != '|' && out.back() != '/') out += ' ';
    out += line.wordText(w);
  }
}

struct TableRowInCell : testing::Test {
  fs::path work;
  int books = 0;

  void SetUp() override {
    work = fs::temp_directory_path() / ("epub_row_in_cell_" + std::to_string(getpid()) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  // What the chapter shows: a grid row as "one|two/", a line of a paragraph as "words/".
  std::string shown(const std::string& body) {
    std::string out;
    const std::string epub = syntheticBook(work, books, body)->getPath();
    const std::string cache = (work / ("cache" + std::to_string(books++))).string();
    EXPECT_TRUE(pipeline_harness::forEachPage(
        epub, cache, pipeline_harness::Profile{}, [&out](int, const Section&, const Page& page, GfxRenderer&) {
          for (const auto& element : page.elements) {
            if (element->getTag() == TAG_PageLine) {
              const auto& line = static_cast<const PageLine&>(*element).getBlock();
              if (line && line->wordCount() > 0) {
                addWords(out, *line);
                out += '/';
              }
            } else if (element->getTag() == TAG_PageTable) {
              for (const auto& row : static_cast<const PageTableFragment&>(*element).getRows()) {
                for (size_t c = 0; c < row.cells.size(); ++c) {
                  if (c > 0) out += '|';
                  for (const auto& line : row.cells[c].lines) addWords(out, *line);
                }
                out += '/';
              }
            }
          }
        }));
    return out;
  }
};

TEST_F(TableRowInCell, EndsTheCellAndItsRow) {
  EXPECT_EQ("alpha/beta/", shown("<table><tr><td>alpha<tr><td>beta</td></tr></td></tr></table>"));
  EXPECT_EQ("one|two words/three|four/after/",
            shown("<table><tr><td>one</td><td>two <b>words</b> <tr><td>three</td><td>four</td></tr></td></tr></table>"
                  "<p>after</p>"));
}

TEST_F(TableRowInCell, EndsARowWithNoCellOpen) {
  EXPECT_EQ("one/two/", shown("<table><tr><td>one</td><tr><td>two</td></tr></tr></table>"));
}

TEST_F(TableRowInCell, DoesSoAgainInTheRowItOpened) {
  EXPECT_EQ("one/two/three/",
            shown("<table><tr><td>one<tr><td>two<tr><td>three</td></tr></td></tr></td></tr></table>"));
}

// Text that is in no cell comes out below the table, as it does in a whole one.
TEST_F(TableRowInCell, TakesNoWordOfALaterRowIntoTheCellItEnded) {
  EXPECT_EQ("a/b c/", shown("<table><tr><td>a<tr>b</tr> c</td></tr></table>"));
}

// The text after a table inside a cell is a cell of its own, open when the outer table goes on.
TEST_F(TableRowInCell, EndsTheRestOfACellThatHeldATable) {
  EXPECT_EQ("x/rest/y/", shown("<table><tr><td><table><tr><td>x</td></tr></table>rest<tr><td>y</td></tr></td></tr>"
                               "</table>"));
}

// As if a <tr> stood before them. They were dropped once.
TEST_F(TableRowInCell, EndsTheRowOfCellsThatStandInNone) {
  EXPECT_EQ("A|B/1|2/", shown("<table><thead><th>A</th><th>B</th></thead>"
                              "<tbody><tr><td>1</td><td>2</td></tr></tbody></table>"));
}

// The ruby's reading finds no words of its own cell: it is text then, and stands over none of the new cell's.
TEST_F(TableRowInCell, EndsACellWithARubyOpen) {
  EXPECT_EQ("\u6F22/one two \u5B57 kan/",
            shown("<table><tr><td><ruby>\u6F22<tr><td>one two \u5B57<rt>kan</rt></td></tr></ruby></td></tr></table>"));
}

TEST_F(TableRowInCell, EndsACellThatWasTooLongForItsRow) {
  std::string words;
  for (int i = 0; i < 3000; ++i) words += "word" + std::to_string(i) + " ";
  const std::string whole =
      shown("<table><tr><td>first</td><td>" + words + "</td></tr><tr><td>last</td><td>one</td></tr></table>");
  EXPECT_NE(std::string::npos, whole.find("word2999"));
  EXPECT_EQ(whole,
            shown("<table><tr><td>first</td><td>" + words + "<tr><td>last</td><td>one</td></tr></td></tr></table>"));
}

TEST_F(TableRowInCell, EndsAHeaderRowThatStandsOnEachPage) {
  std::string rows;
  for (int i = 0; i < 100; ++i) rows += "<tr><td>row" + std::to_string(i) + "</td></tr>";
  const std::string whole = shown("<table><tr><th>Head</th></tr>" + rows + "</table>");
  EXPECT_NE(whole.find("Head/"), whole.rfind("Head/")) << "one page only";
  EXPECT_EQ(whole, shown("<table><tr><th>Head" + rows + "</th></tr></table>"));
}

TEST_F(TableRowInCell, EndsACellOfATableThatIsNoGrid) {
  EXPECT_EQ("alpha/beta/", shown("<table><tr><td rowspan=\"2\">alpha<tr><td>beta</td></tr></td></tr></table>"));
}

}  // namespace
