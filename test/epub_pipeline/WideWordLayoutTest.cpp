// A word wider than its table column is cut, so that no text is drawn over the next cell. The tables are those of
// Appendix B of "Through the Brazilian Wilderness" (test_table_narrow_columns.epub), whose words ran into the next
// column. Widths are the host stub's: 6 to 13 px a letter, an em of 18 px.
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <numeric>
#include <string>
#include <vector>

#include "Epub/Page.h"
#include "Epub/ParsedText.h"
#include "Epub/hyphenation/Hyphenator.h"
#include "GfxRenderer.h"
#include "PipelineRunner.h"
#include "SyntheticBook.h"

namespace fs = std::filesystem;

namespace {

// The text without what layout adds or takes at a cut: spaces and hyphens.
std::string letters(std::string text) {
  text.erase(std::remove_if(text.begin(), text.end(), [](const char c) { return c == ' ' || c == '-'; }), text.end());
  return text;
}

struct LaidOutCell {
  int innerWidth = 0;
  std::vector<std::string> lines;  // each line's words, joined by single spaces
  std::vector<std::string> past;   // the words that end past the cell
  int firstX = 0;                  // where the first line starts
};

struct WideWordLayout : testing::Test {
  fs::path work;
  int books = 0;

  void SetUp() override {
    work = fs::temp_directory_path() / ("epub_wide_word_" + std::to_string(getpid()) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  // Every grid cell of the Appendix B book on a page `width` px wide.
  std::vector<LaidOutCell> appendixB(const uint16_t width) {
    return cellsOf((fs::path(CORPUS_DIR) / "test_table_narrow_columns.epub").string(), width);
  }

  // A table's only cell, `inner` px wide inside.
  LaidOutCell onlyCell(const std::string& text, const int inner) {
    const std::string epub = syntheticBook(work, books++, "<table><tr><td>" + text + "</td></tr></table>")->getPath();
    const std::vector<LaidOutCell> cells = cellsOf(epub, static_cast<uint16_t>(inner + 2 * TABLE_CELL_PADDING));
    EXPECT_EQ(cells.size(), 1u);
    return cells.empty() ? LaidOutCell{} : cells.front();
  }

  std::vector<LaidOutCell> cellsOf(const std::string& epub, const uint16_t width) {
    pipeline_harness::Profile profile;
    profile.viewportWidth = width;
    std::vector<LaidOutCell> cells;
    const std::string cache = (work / ("cache" + std::to_string(books++))).string();
    EXPECT_TRUE(pipeline_harness::forEachPage(
        epub, cache, profile, [&cells](int, const Section&, const Page& page, GfxRenderer& renderer) {
          for (const auto& element : page.elements) {
            if (element->getTag() != TAG_PageTable) continue;
            const auto& table = static_cast<const PageTableFragment&>(*element);
            for (const auto& row : table.getRows()) {
              const uint16_t* column = table.getColumnWidths().data();
              for (const auto& cell : row.cells) {
                LaidOutCell out;
                out.innerWidth = std::accumulate(column, column + cell.colSpan, 0) - 2 * TABLE_CELL_PADDING;
                column += cell.colSpan;
                for (const auto& line : cell.lines) {
                  std::string text;
                  for (uint16_t w = 0; w < line->wordCount(); ++w) {
                    const std::string word = line->wordText(w);
                    if (out.lines.empty() && w == 0) out.firstX = line->wordXpos(w);
                    const int end = line->wordXpos(w) + renderer.getTextAdvanceX(1, word.c_str(), line->wordStyle(w));
                    if (end > out.innerWidth) out.past.push_back(word + " ends at " + std::to_string(end));
                    text += (w == 0 ? "" : " ") + word;
                  }
                  out.lines.push_back(text);
                }
                cells.push_back(std::move(out));
              }
            }
          }
        }));
    return cells;
  }

  static const LaidOutCell* find(const std::vector<LaidOutCell>& cells, const std::string& text) {
    for (const LaidOutCell& cell : cells) {
      std::string all;
      for (const std::string& line : cell.lines) all += line;
      if (letters(all) == letters(text)) return &cell;
    }
    return nullptr;
  }
};

// From the narrowest column a grid takes (24 px inside, eight columns on 272 px) to one that holds every word; at
// 230 px, a small screen, the eight-column ration is set as paragraphs and only the five-column table is a grid.
TEST_F(WideWordLayout, NoWordEndsPastItsTableCell) {
  for (const uint16_t width : {230, 272, 300, 360, 416, 460, 528, 740}) {
    const std::vector<LaidOutCell> cells = appendixB(width);
    ASSERT_GT(cells.size(), width < 272 ? 20u : 200u) << width << " px: the tables are not laid out as grids";
    for (const LaidOutCell& cell : cells) {
      for (const std::string& past : cell.past) {
        ADD_FAILURE() << width << " px: " << past << " in a cell of " << cell.innerWidth;
      }
    }
  }
}

TEST_F(WideWordLayout, ACutCellKeepsItsWholeText) {
  for (const uint16_t width : {272, 460, 740}) {
    const std::vector<LaidOutCell> cells = appendixB(width);
    for (const char* text : {"Daily Ration for Five Men", "Tea-biscuits", "Gingersnaps", "Dehydrated potatoes",
                             "Fruits: evaporated berries", "Sweet chocolate", "Each box also contained",
                             "In 1,000 parts of", "Extractive substances", "178.09"}) {
      EXPECT_NE(find(cells, text), nullptr) << width << " px: \"" << text << "\" is not whole in any cell";
    }
  }
}

// The regular cuts come first, with their hyphen; a word no such cut fits is cut where the line ends, without one.
TEST_F(WideWordLayout, ATableCellCutsAtAHyphenationPointWhereOneFits) {
  // "Dehy-" is 49 px wide, "Dehy" 40.
  const LaidOutCell wide = onlyCell("Dehydrated onions", 56);
  EXPECT_EQ(wide.innerWidth, 56);
  EXPECT_EQ(wide.lines, (std::vector<std::string>{"Dehy-", "drated", "oni-", "ons"}));

  const LaidOutCell narrow = onlyCell("Dehydrated onions", 47);
  EXPECT_EQ(narrow.innerWidth, 47);
  ASSERT_FALSE(narrow.lines.empty());
  EXPECT_EQ(narrow.lines.front(), "Dehy");
}

// "238-" over ".83" reads as another number.
TEST_F(WideWordLayout, ACutNumberShowsNoHyphen) {
  for (int inner = 24; inner < 80; ++inner) {
    const LaidOutCell cell = onlyCell("1238.83 100,000 5\xC2\xBD", inner);
    std::string all;
    for (const std::string& line : cell.lines) all += line;
    EXPECT_EQ(all.find('-'), std::string::npos) << inner << " px: " << all;
  }
}

// A cell's first line starts at the cell's edge: the default paragraph indent took an em off a column of two or three.
TEST_F(WideWordLayout, AGridCellsFirstLineIsNotIndented) {
  for (const LaidOutCell& cell : appendixB(740)) {
    if (cell.lines.empty()) continue;
    EXPECT_EQ(cell.firstX, 0) << cell.lines.front();
  }
}

// The page's last line is laid out again without its hyphenation, so that no page ends inside a word. A word wider than
// the line has no other place to go: set whole, a web address there ran off the page.
TEST_F(WideWordLayout, ALongWordAtThePagesFootStaysOnThePage) {
  const std::string address = "https://www.example.org/archive/expeditions/" + std::string(90, 'n') + "/appendix";
  std::string body;
  for (int i = 0; i < 40; ++i) {
    for (int line = 0; line <= i % 5; ++line) body += "<p>Line.</p>";  // so that a page can end at any line of it
    body += "<p>" + address + "</p>";
  }
  const std::string epub = syntheticBook(work, books++, body)->getPath();
  pipeline_harness::Profile profile;
  profile.hyphenationEnabled = true;
  int splitAtTheFoot = 0;
  EXPECT_TRUE(pipeline_harness::forEachPage(
      epub, (work / "foot").string(), profile, [&](int, const Section&, const Page& page, GfxRenderer& renderer) {
        const TextBlock* last = nullptr;
        for (const auto& element : page.elements) {
          if (element->getTag() != TAG_PageLine) continue;
          last = static_cast<const PageLine&>(*element).getBlock();
          for (uint16_t w = 0; w < last->wordCount(); ++w) {
            const std::string word = last->wordText(w);
            EXPECT_LE(last->wordXpos(w) + renderer.getTextAdvanceX(1, word.c_str(), last->wordStyle(w)),
                      profile.viewportWidth)
                << word;
          }
        }
        if (last && last->wordCount() == 1 && std::string(last->wordText(0)).back() == '-') ++splitAtTheFoot;
      }));
  EXPECT_GT(splitAtTheFoot, 0) << "no page ends inside an address: the case is not laid out";
}

// What the line breaker does with a word no regular break fits.
struct NarrowLine : testing::TestWithParam<bool> {
  void SetUp() override { Hyphenator::setPreferredLanguage("en"); }
  void TearDown() override { Hyphenator::setPreferredLanguage(""); }

  static constexpr int kWidth = 47;

  // `source` laid out on kWidth px, its lines' texts. `atPagesFoot`: every line that ends in a hyphenation is sent
  // back, as the parser sends back the last one of a page.
  static std::vector<std::string> lay(const std::vector<std::string>& source, const bool atPagesFoot) {
    ParsedText text(/*extraParagraphSpacing=*/true, /*hyphenationEnabled=*/GetParam());
    for (const std::string& word : source) text.addWord(word, EpdFontFamily::REGULAR);
    GfxRenderer renderer;
    std::vector<std::string> lines;
    text.layoutAndExtractLines(
        renderer, 1, kWidth, [&](std::unique_ptr<TextBlock> line, const bool hyphenated, const bool suppressRetry) {
          if (atPagesFoot && hyphenated && !suppressRetry) {
            return ParsedText::LineProcessResult::RetryWithoutHyphenation;
          }
          std::string all;
          for (uint16_t w = 0; w < line->wordCount(); ++w) {
            const std::string word = line->wordText(w);
            const int end = line->wordXpos(w) + renderer.getTextAdvanceX(1, word.c_str(), line->wordStyle(w));
            EXPECT_LE(end, kWidth) << word;
            all += (w == 0 ? "" : " ") + word;
          }
          lines.push_back(all);
          return ParsedText::LineProcessResult::Accepted;
        });
    return lines;
  }
};

// "Dehy-" is 49 px and "1,000" has no break of its own.
TEST_P(NarrowLine, AWordNoBreakFitsIsCutAtTheLinesEdge) {
  const std::vector<std::string> lines = lay({"Dehydrated", "1,000"}, /*atPagesFoot=*/false);
  std::string all;
  for (const std::string& line : lines) all += line;
  EXPECT_EQ(letters(all), "Dehydrated1,000");
  ASSERT_FALSE(lines.empty());
  EXPECT_EQ(lines.front(), "Dehy");  // the widest part that fits, without a hyphen
}

// A page's last line is laid out again without its hyphenation, which sets a hyphenated word whole. A word cut at the
// edge has no other place to go: whole again, it would run past it.
TEST_P(NarrowLine, AWordCutAtTheEdgeIsNotJoinedAtThePagesFoot) {
  EXPECT_EQ(lay({"Dehydrated"}, /*atPagesFoot=*/true).front(), "Dehy");
}

INSTANTIATE_TEST_SUITE_P(Hyphenation, NarrowLine, testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) { return info.param ? "On" : "Off"; });

}  // namespace
