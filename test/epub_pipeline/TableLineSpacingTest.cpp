// The line spacing in a table's cells. The layout gives a row the height its lines take at the reader's line spacing;
// what has to hold is that the page draws them so:
//   1. A cell's lines stand as far apart as they do in the text around the table.
//   2. A row's text ends in the row, at a tight spacing too. It once ran over the row below.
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

          int rowTop = table.yPos;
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
            rowTop += row.height;
          }
        }
      }));
  EXPECT_EQ(1, tables);
}

}  // namespace
