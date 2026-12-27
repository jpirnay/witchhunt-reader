// The line spacing in a table's cells. The layout gives a row the height its lines take at the reader's line spacing;
// what has to hold is that the page draws them so:
//   1. A cell's lines stand as far apart as they do in the text around the table.
//   2. A row's text ends in the row, at a tight spacing too. It once ran over the row below.
//   3. Its letters stay clear of the line under the row, the descenders of its last line too, with larger words in it.
//   4. The rows fill the box around them. The last one was a pixel taller for each row above it.
//   5. A row is on its page to the last line, the repeated header above it or not.
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include "Epub/Page.h"
#include "GfxRenderer.h"
#include "PipelineRunner.h"
#include "SyntheticBook.h"

namespace fs = std::filesystem;

namespace {

struct TableLineSpacing : testing::TestWithParam<int> {
  fs::path work;

  void SetUp() override {
    work = fs::temp_directory_path() /
           ("epub_table_spacing_" + std::to_string(getpid()) + "_" + std::to_string(GetParam()));
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }
};

INSTANTIATE_TEST_SUITE_P(Percent, TableLineSpacing, testing::Values(80, 90, 95, 100, 120, 175));

TEST_P(TableLineSpacing, IsTheOneTheRowsHeightWasMadeFor) {
  std::string words;
  for (int i = 0; i < 40; ++i) words += "word" + std::to_string(i) + " ";
  const std::string epub =
      syntheticBook(work, 0,
                    "<table><tr><td>a</td><td>" + words + "</td></tr><tr><td>b</td><td>next row</td></tr></table>")
          ->getPath();
  pipeline_harness::Profile profile;
  profile.lineCompression = TextScale::percent(GetParam());

  int tables = 0;
  ASSERT_TRUE(pipeline_harness::forEachPage(
      epub, (work / "cache").string(), profile, [&](int, const Section&, const Page& page, GfxRenderer& renderer) {
        const int pitch = profile.lineCompression.apply(renderer.getLineHeight(profile.fontId));
        for (const auto& element : page.elements) {
          if (element->getTag() != TAG_PageTable) continue;
          ++tables;
          auto& table = static_cast<PageTableFragment&>(*element);
          std::vector<GfxRenderer::TextDraw> draws;
          renderer.textDraws = &draws;
          table.render(renderer, profile.fontId, 0, 0);
          renderer.textDraws = nullptr;

          int rowTop = table.yPos + 1;  // under the box's line
          for (const TableRow& row : table.getRows()) {
            size_t most = 0;
            for (const TableCell& cell : row.cells) most = std::max(most, cell.lines.size());
            std::vector<int> tops;  // of the row's lines as drawn; its last cell is the one with the most
            for (const auto& draw : draws) {
              if (draw.y >= rowTop && draw.y < rowTop + row.height) tops.push_back(draw.y);
            }
            std::sort(tops.begin(), tops.end());
            tops.erase(std::unique(tops.begin(), tops.end()), tops.end());
            ASSERT_EQ(most, tops.size()) << "lines drawn in the row at " << rowTop;
            for (size_t i = 0; i < tops.size(); ++i) {
              EXPECT_EQ(rowTop + TABLE_CELL_PADDING + static_cast<int>(i) * pitch, tops[i]) << "line " << i;
            }
            rowTop += row.height + 1;
          }
          EXPECT_EQ(table.yPos + table.getTotalHeight(), rowTop) << "the last row ends at the box's bottom line";
        }
      }));
  EXPECT_EQ(1, tables);
}

// Rows of one line, of several, with larger words and with a picture under the text: each cell's letters end above the
// row's line, two pixels clear, and a picture stands under them.
TEST_P(TableLineSpacing, KeepsTheTextOffTheRowsLine) {
  const std::string big = "<span style=\"font-size:2em\">larger</span>";
  const std::vector<std::string> cells = {"gypsy", "gypsy " + big + " jumping", big + "<br/>gypsy<br/>" + big,
                                          "<small>gypsy</small>", "gypsy<img src=\"pic.png\" alt=\"\"/>"};
  std::string body = "<table>";
  for (const std::string& cell : cells) body += "<tr><td>a</td><td>" + cell + "</td></tr>";
  const std::string epub =
      syntheticBook(work, 0, body + "</table>", {{"pic.png", "image/png", syntheticPngHeader(40, 30)}})->getPath();
  pipeline_harness::Profile profile;
  profile.lineCompression = TextScale::percent(GetParam());

  int rows = 0;
  int largerLines = 0;
  int pictures = 0;
  ASSERT_TRUE(pipeline_harness::forEachPage(
      epub, (work / "cache").string(), profile, [&](int, const Section&, const Page& page, GfxRenderer& renderer) {
        const int pitch = profile.lineCompression.apply(renderer.getLineHeight(profile.fontId));
        for (const auto& element : page.elements) {
          if (element->getTag() != TAG_PageTable) continue;
          auto& table = static_cast<PageTableFragment&>(*element);
          std::vector<GfxRenderer::TextDraw> draws;
          std::vector<int> rules;
          renderer.textDraws = &draws;
          renderer.ruleDraws = &rules;
          table.render(renderer, profile.fontId, 0, 0);
          renderer.textDraws = nullptr;
          renderer.ruleDraws = nullptr;
          rules.push_back(table.yPos + table.getTotalHeight() - 1);  // the box's
          ASSERT_EQ(table.getRows().size(), rules.size());

          int rowTop = table.yPos + 1;
          for (size_t r = 0; r < rules.size(); ++r) {
            const TableRow& row = table.getRows()[r];
            EXPECT_EQ(rowTop + row.height, rules[r]) << "row " << r;
            for (const TableCell& cell : row.cells) {
              int lineTop = rowTop + TABLE_CELL_PADDING;
              int letters = lineTop;  // where they end
              for (const auto& line : cell.lines) {
                letters = lineTop + line->textHeight(renderer, profile.fontId);
                // As a line of the text around the table: by its largest word.
                lineTop += pitch * line->maxSizePct() / 100;
                largerLines += line->maxSizePct() > 100 ? 1 : 0;
              }
              if (!cell.images.empty()) {
                int bottom = std::max(lineTop, letters);
                for (const auto& image : cell.images) {
                  ++pictures;
                  bottom += image->getRenderedHeight();
                }
                EXPECT_LE(bottom + TABLE_CELL_PADDING, rules[r]);
              } else {
                EXPECT_LE(lineTop + TABLE_CELL_PADDING, rules[r]) << "row " << r;
                EXPECT_LE(letters + 2, rules[r]) << "row " << r;
              }
            }
            rowTop = rules[r] + 1;
            ++rows;
          }
        }
      }));
  EXPECT_EQ(5, rows);
  EXPECT_EQ(3, largerLines);
  EXPECT_EQ(1, pictures);
}

// A row nearly as tall as the page: with the header repeated above it, its last lines were below the page's edge. Each
// book has the page height its row fits from, and the one the header fits above it from.
TEST(TableRowOnItsPage, EndsAbovePagesEdge) {
  const fs::path work = fs::temp_directory_path() / ("epub_table_tall_row_" + std::to_string(getpid()));
  fs::remove_all(work);
  fs::create_directories(work);
  std::string tall;
  for (int i = 0; i < 12; ++i) tall += "word" + std::to_string(i) + " ";
  const std::string rows = "<thead><tr><th>Head</th></tr></thead><tbody><tr><td>short</td></tr><tr><td>" + tall +
                           "</td></tr><tr><td>end</td></tr></tbody></table>";
  const std::string boxed = "<div style=\"border:3px solid black;padding:7px\"><table>";
  int book = 0;
  const std::string first = "<tr><td>short " + tall + "end</td></tr></table></div>";  // nothing above the row
  struct Case {
    std::string body;
    int fits;
    int headerFits;
  };
  // Twelve lines of 24 px, the cell's padding, the lines of the border; fourteen in the last two, under the box's top.
  for (const Case& c : {Case{"<table>" + rows, 300, 335}, Case{"<table border=\"0\">" + rows, 298, 332},
                        Case{boxed + rows + "</div>", 300, 335}, Case{boxed + first, 358, 9999},
                        Case{"<p></p><div style=\"margin-top:20px;" + boxed.substr(12) + first, 358, 9999}}) {
    const std::string epub = syntheticBook(work, book, c.body)->getPath();
    for (const uint16_t height : {290, 297, 298, 299, 300, 308, 320, 331, 332, 334, 335, 348, 357, 358, 365, 380}) {
      int tallRows = 0;
      int withHeader = 0;
      pipeline_harness::Profile profile;
      profile.viewportWidth = book < 2 ? 80 : 100;  // a word a line, in the box too
      profile.viewportHeight = height;
      std::string text;
      ASSERT_TRUE(pipeline_harness::forEachPage(
          epub, (work / ("cache" + std::to_string(book) + "_" + std::to_string(height))).string(), profile,
          [&](int, const Section&, const Page& page, GfxRenderer&) {
            EXPECT_FALSE(page.elements.empty()) << "book " << book << ", page height " << height;
            for (const auto& element : page.elements) {
              if (element->getTag() == TAG_PageLine) {
                const auto& line = static_cast<const PageLine&>(*element).getBlock();
                for (uint16_t w = 0; w < line->wordCount(); ++w) text += std::string(line->wordText(w)) + " ";
              }
              if (element->getTag() != TAG_PageTable) continue;
              const auto& table = static_cast<const PageTableFragment&>(*element);
              EXPECT_LE(table.yPos + table.getTotalHeight(), height) << "book " << book << ", page height " << height;
              for (size_t r = 0; r < table.getRows().size(); ++r) {
                const TableRow& row = table.getRows()[r];
                for (const auto& line : row.cells.front().lines) {
                  for (uint16_t w = 0; w < line->wordCount(); ++w) {
                    if (!row.isHeaderRow) text += std::string(line->wordText(w)) + " ";
                  }
                }
                if (row.cells.front().lines.size() < 12) continue;
                ++tallRows;
                if (r > 0 && table.getRows()[0].isHeaderRow) ++withHeader;
              }
            }
          }));
      EXPECT_NE(std::string::npos, text.find("short " + tall + "end"))
          << "book " << book << ", " << height << ": " << text;
      EXPECT_EQ(height >= c.fits ? 1 : 0, tallRows) << "book " << book << ", page height " << height;
      EXPECT_EQ(height >= c.headerFits ? 1 : 0, withHeader) << "book " << book << ", page height " << height;
    }
    ++book;
  }
  fs::remove_all(work);
}

// Larger words in a cell: its lines are drawn as far apart as they are counted for the row.
TEST_P(TableLineSpacing, LinesWithLargerWordsStandFurtherApart) {
  std::string words;
  for (int i = 0; i < 40; ++i) words += "word ";
  const std::string epub = syntheticBook(work, 0,
                                         "<table><tr><td>" + words + "<span style=\"font-size:2em\">larger</span> " +
                                             words + "</td></tr></table>")
                               ->getPath();
  pipeline_harness::Profile profile;
  profile.lineCompression = TextScale::percent(GetParam());
  int lines = 0;
  int larger = 0;
  ASSERT_TRUE(pipeline_harness::forEachPage(
      epub, (work / "cache").string(), profile, [&](int, const Section&, const Page& page, GfxRenderer& renderer) {
        const int height = profile.lineCompression.apply(renderer.getLineHeight(profile.fontId));
        for (const auto& element : page.elements) {
          if (element->getTag() != TAG_PageTable) continue;
          std::vector<GfxRenderer::TextDraw> draws;
          renderer.textDraws = &draws;
          element->render(renderer, profile.fontId, 0, 0);
          renderer.textDraws = nullptr;
          ASSERT_FALSE(draws.empty());
          // A line's tallest word is drawn at its top, the first line has no larger one.
          int top = draws.front().y;
          for (const auto& line :
               static_cast<const PageTableFragment&>(*element).getRows().front().cells.front().lines) {
            EXPECT_TRUE(std::any_of(draws.begin(), draws.end(), [top](const auto& draw) { return draw.y == top; }))
                << "no word at " << top << ", line " << lines;
            ++lines;
            larger += line->maxSizePct() == 200 ? 1 : 0;
            top += height * line->maxSizePct() / 100;
          }
        }
      }));
  EXPECT_GT(lines, 4);
  EXPECT_EQ(1, larger);
}

}  // namespace
