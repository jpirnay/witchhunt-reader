// Where the text of a table's cell stands. What has to hold:
//   1. A grid cell the book centers or sets to the end side is set so, whatever the reader's Paragraph Alignment: by
//      CSS on the cell, on what it stands in, or on the block that opens it, and by HTML's align.
//   2. Left and justify give way to the reader's setting there, as in running text; under the book's own, they stand.
//   3. align is markup: it holds with the book's styles off. CSS on the same element beats it.
//   4. A row that is no grid is set as paragraphs, and those know no column to be aligned in.
#include <gtest/gtest.h>
#include <unistd.h>

#include <cstdlib>
#include <filesystem>
#include <numeric>
#include <string>
#include <vector>

#include "Epub/Page.h"
#include "GfxRenderer.h"
#include "PipelineRunner.h"
#include "SyntheticBook.h"

namespace fs = std::filesystem;

namespace {

constexpr uint8_t kJustified = 0;
constexpr uint8_t kLeft = 1;
constexpr uint8_t kBooksOwn = 4;

enum class Stands { Left, Center, Right, Nowhere };

std::ostream& operator<<(std::ostream& out, const Stands stands) {
  constexpr const char* const kNames[] = {"left", "center", "right", "nowhere"};
  return out << kNames[static_cast<int>(stands)];
}

struct CellLine {
  std::string text;
  int left = 0;   // from the cell's inner edge to the first word
  int right = 0;  // from the last word to the cell's other inner edge

  [[nodiscard]] Stands stands() const {
    if (left == 0) return Stands::Left;
    if (right == 0) return Stands::Right;
    return std::abs(left - right) <= 1 ? Stands::Center : Stands::Nowhere;
  }
};

struct CellAlignmentLayout : testing::Test {
  fs::path work;
  int books = 0;
  pipeline_harness::Profile profile;

  void SetUp() override {
    work = fs::temp_directory_path() / ("epub_cell_align_" + std::to_string(getpid()) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  template <typename OnElement>
  void eachElement(const std::string& body, const OnElement& onElement) {
    const std::string epub = syntheticBook(work, books, body)->getPath();
    const std::string cache = (work / ("cache" + std::to_string(books++))).string();
    EXPECT_TRUE(pipeline_harness::forEachPage(epub, cache, profile,
                                              [&](int, const Section&, const Page& page, GfxRenderer& renderer) {
                                                for (const auto& element : page.elements) onElement(*element, renderer);
                                              }));
  }

  // The lines of every grid cell of `body`, in order.
  std::vector<CellLine> gridLines(const std::string& body) {
    std::vector<CellLine> out;
    eachElement(body, [&out](const PageElement& element, GfxRenderer& renderer) {
      if (element.getTag() != TAG_PageTable) return;
      const auto& table = static_cast<const PageTableFragment&>(element);
      for (const auto& row : table.getRows()) {
        const uint16_t* column = table.getColumnWidths().data();
        for (const auto& cell : row.cells) {
          const int inner = std::accumulate(column, column + cell.colSpan, 0) - 2 * TABLE_CELL_PADDING;
          column += cell.colSpan;
          for (const auto& line : cell.lines) {
            if (line->wordCount() == 0) continue;
            CellLine found;
            for (uint16_t w = 0; w < line->wordCount(); ++w) {
              found.text += w == 0 ? "" : " ";
              found.text += line->wordText(w);
            }
            const uint16_t last = line->wordCount() - 1;
            found.left = line->wordXpos(0);
            found.right =
                inner - line->wordXpos(last) - renderer.getTextAdvanceX(1, line->wordText(last), line->wordStyle(last));
            out.push_back(std::move(found));
          }
        }
      }
    });
    return out;
  }

  // Where the line that reads `text` stands in its cell.
  Stands of(const std::string& text, const std::string& body) {
    for (const CellLine& line : gridLines(body)) {
      if (line.text == text) return line.stands();
    }
    ADD_FAILURE() << "no grid cell has the line " << text;
    return Stands::Nowhere;
  }

  // A cell with the attributes `attributes`, in a column that is wider than its text.
  static std::string cell(const std::string& attributes, const std::string& tag = "td") {
    return "<table><tr><td>Provisions</td><td>Ounces</td></tr><tr><td>Rice</td><" + tag + " " + attributes + ">16</" +
           tag + "></tr></table>";
  }
};

TEST_F(CellAlignmentLayout, ACellTheBookCentersOrSetsRightIsSetSo) {
  for (const uint8_t reader : {kJustified, kLeft, kBooksOwn}) {
    profile.paragraphAlignment = reader;
    EXPECT_EQ(of("16", cell("")), Stands::Left) << "setting " << int(reader);
    EXPECT_EQ(of("16", cell("style=\"text-align: right\"")), Stands::Right) << "setting " << int(reader);
    EXPECT_EQ(of("16", cell("style=\"text-align: end\"")), Stands::Right) << "setting " << int(reader);
    EXPECT_EQ(of("16", cell("style=\"text-align: center\"")), Stands::Center) << "setting " << int(reader);
    EXPECT_EQ(of("16", cell("style=\"text-align: right\"", "th")), Stands::Right) << "setting " << int(reader);
    EXPECT_EQ(of("Rice", cell("style=\"text-align: right\"")), Stands::Left) << "the cell beside it";
  }
}

TEST_F(CellAlignmentLayout, EveryLineOfTheCellIs) {
  profile.viewportWidth = 200;
  const std::vector<CellLine> lines = gridLines(
      "<table><tr><td>One</td><td style=\"text-align: right\">several words that take several lines</td></tr></table>");
  ASSERT_GT(lines.size(), 3u);
  for (size_t i = 1; i < lines.size(); ++i) EXPECT_EQ(lines[i].right, 0) << lines[i].text;
}

TEST_F(CellAlignmentLayout, ACellTakesItFromWhatItStandsIn) {
  const std::string rest = "><td>Provisions</td><td>Ounces</td></tr><tr><td>Rice</td><td>16</td></tr></table>";
  EXPECT_EQ(of("Rice", "<table style=\"text-align: center\"><tr" + rest), Stands::Center);
  EXPECT_EQ(of("Rice", "<div style=\"text-align: center\"><table><tr" + rest + "</div>"), Stands::Center);
  EXPECT_EQ(of("Ounces", "<table><tr style=\"text-align: right\"" + rest), Stands::Right);
  EXPECT_EQ(of("16", "<table><tr style=\"text-align: right\"" + rest), Stands::Left) << "the row below it";
}

TEST_F(CellAlignmentLayout, ABlockThatOpensTheCellAlignsIt) {
  const auto holding = [](const std::string& content) {
    return "<table><tr><td>Provisions</td><td>Ounces</td></tr><tr><td>Rice</td><td>" + content + "</td></tr></table>";
  };
  EXPECT_EQ(of("16", holding("<p style=\"text-align: right\">16</p>")), Stands::Right);
  EXPECT_EQ(of("16", holding("\n <div style=\"text-align: center\"><p>16</p></div>")), Stands::Center);
  EXPECT_EQ(of("16", holding("<center>16</center>")), Stands::Center);
  EXPECT_EQ(of("16",
               "<table><tr><td>Provisions</td><td>Ounces</td></tr><tr><td>Rice</td>"
               "<td align=\"right\"><p style=\"text-align: left\">16</p></td></tr></table>"),
            Stands::Left);
  EXPECT_EQ(of("16 oz", holding("16 <p style=\"text-align: right\">oz</p>")), Stands::Left)
      << "a cell's text is one paragraph, aligned as its start is";
}

TEST_F(CellAlignmentLayout, HtmlsAlignIsMarkup) {
  for (const bool booksStyles : {true, false}) {
    profile.embeddedStyle = booksStyles;
    EXPECT_EQ(of("16", cell("align=\"right\"")), Stands::Right) << booksStyles;
    EXPECT_EQ(of("16", cell("align=\"RIGHT\"", "th")), Stands::Right) << booksStyles;
    EXPECT_EQ(of("16", cell("align=\"center\"")), Stands::Center) << booksStyles;
    EXPECT_EQ(of("16", cell("align=\"middle\"")), Stands::Left) << booksStyles;
    EXPECT_EQ(of("16",
                 "<table><tr align=\"right\"><td>Provisions</td><td>Ounces</td></tr>"
                 "<tr align=\"right\"><td>Rice</td><td>16</td></tr></table>"),
              Stands::Right)
        << booksStyles;
  }
}

TEST_F(CellAlignmentLayout, CssBeatsAlign) {
  EXPECT_EQ(of("16", cell("align=\"right\" style=\"text-align: center\"")), Stands::Center);
  EXPECT_EQ(of("16", cell("align=\"right\" style=\"text-align: left\"")), Stands::Left);
}

TEST_F(CellAlignmentLayout, WithTheBooksStylesOffItsCssAlignsNoCell) {
  profile.embeddedStyle = false;
  EXPECT_EQ(of("16", cell("style=\"text-align: right\"")), Stands::Left);
}

// Running text in a cell: whether its lines are stretched to the cell's edge.
TEST_F(CellAlignmentLayout, LeftAndJustifyGiveWayToTheReadersSetting) {
  profile.viewportWidth = 200;
  const auto stretched = [this](const std::string& align) {
    const std::vector<CellLine> lines =
        gridLines("<table><tr><td " + align + ">several words that take several lines in here</td></tr></table>");
    EXPECT_GT(lines.size(), 1u);
    bool all = true;
    // What does not divide by a line's gaps, two here, is left at its end.
    for (size_t i = 0; i + 1 < lines.size(); ++i) all = all && lines[i].right < 2;
    return all;
  };
  const std::string left = "style=\"text-align: left\"";
  EXPECT_TRUE(stretched("")) << "Justified";
  EXPECT_TRUE(stretched(left)) << "Justified";
  profile.paragraphAlignment = kBooksOwn;
  EXPECT_FALSE(stretched(left)) << "the book's own";
  EXPECT_TRUE(stretched("style=\"text-align: justify\"")) << "the book's own";
}

TEST_F(CellAlignmentLayout, TheEndSideOfARightToLeftCellIsTheLeft) {
  const auto table = [](const std::string& align) {
    return "<table dir=\"rtl\"><tr><td>Provisions</td><td>Ounces</td></tr><tr><td>Rice</td><td " + align +
           ">16</td></tr></table>";
  };
  EXPECT_EQ(of("16", table("")), Stands::Right);
  EXPECT_EQ(of("16", table("style=\"text-align: end\"")), Stands::Left);
  EXPECT_EQ(of("16", table("align=\"center\"")), Stands::Center);
}

TEST_F(CellAlignmentLayout, ARowSetAsParagraphsKnowsNoColumn) {
  const auto starts = [this](const std::string& align) {
    std::string row = "<table><tr>";
    for (int i = 1; i <= 9; ++i) row += "<td " + align + ">c" + std::to_string(i) + "</td>";
    std::vector<int> out;
    eachElement(row + "</tr></table>", [&out](const PageElement& element, GfxRenderer&) {
      EXPECT_NE(element.getTag(), TAG_PageTable);
      if (element.getTag() != TAG_PageLine) return;
      const TextBlock& block = *static_cast<const PageLine&>(element).getBlock();
      if (block.wordCount() != 0) out.push_back(element.xPos + block.wordXpos(0));
    });
    return out;
  };
  const std::vector<int> plain = starts("");
  EXPECT_EQ(plain.size(), 9u);
  EXPECT_EQ(starts("style=\"text-align: right\""), plain);
}

}  // namespace
