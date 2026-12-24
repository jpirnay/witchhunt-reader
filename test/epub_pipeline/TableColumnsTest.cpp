// How a grid's width is divided among its columns (TableColumns.h): the division itself, the reader that measures a
// table's cells ahead of the layout, and the pages a chapter gets from the two.
#include <esp_heap_caps.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <memory>
#include <numeric>
#include <random>
#include <string>
#include <vector>

#include "BuildArena.h"
#include "Epub.h"
#include "Epub/Page.h"
#include "Epub/PagePreview.h"
#include "Epub/Section.h"
#include "Epub/TableColumns.h"
#include "GfxRenderer.h"
#include "SyntheticBook.h"

namespace fs = std::filesystem;

namespace {

constexpr int kPad = 2 * TABLE_CELL_PADDING;
constexpr int kSpace = 6;  // the stub's

int widthOf(const std::string& text, const EpdFontFamily::Style style = EpdFontFamily::REGULAR) {
  return GfxRenderer().getTextAdvanceX(1, text.c_str(), style);
}

// {widest word, widest line} a column.
TableColumnNeeds needs(const std::vector<TableColumnNeeds::Column>& columns, const uint8_t pictures = 0) {
  TableColumnNeeds out;
  out.columns = static_cast<uint8_t>(columns.size());
  std::copy(columns.begin(), columns.end(), out.of.begin());
  out.pictures = pictures;
  return out;
}
std::vector<int> divide(const TableColumnNeeds& n, const uint16_t total) {
  const TableColumnWidths widths = divideTableWidth(n, n.columns, total);
  return {widths.begin(), widths.begin() + n.columns};
}

// --- The division ---------------------------------------------------------------------------------------------------

TEST(TableWidthDivision, IsEvenWhereEveryCellFitsOnOneLineSo) {
  EXPECT_EQ((std::vector<int>{100, 100, 100}), divide(needs({{20, 90}, {5, 5}, {40, 60}}), 300));
  // Each edge is rounded for itself.
  EXPECT_EQ((std::vector<int>{66, 67, 67}), divide(needs({{5, 5}, {5, 5}, {5, 5}}), 200));
}

TEST(TableWidthDivision, IsEvenWithoutTheNeedsOfItsColumns) {
  const TableColumnWidths even{75, 75, 75, 75};
  EXPECT_EQ(even, divideTableWidth({}, 4, 300)) << "nothing was measured";
  EXPECT_EQ(even, divideTableWidth(needs({{200, 200}, {5, 5}, {5, 5}}), 4, 300)) << "a table that widened";
}

TEST(TableWidthDivision, GivesEachCellItsLineAndTheRestInEqualParts) {
  // 160, 34 (the least a column has) and 60 leave 46.
  EXPECT_EQ((std::vector<int>{176, 49, 75}), divide(needs({{40, 150}, {5, 5}, {20, 50}}), 300));
}

TEST(TableWidthDivision, GivesEachWordItsWidthAndTheRestByWhatTheLinesWant) {
  // At least 60, 34 and 90; 116 more, of which the lines want 200, 0 and 100.
  EXPECT_EQ((std::vector<int>{138, 34, 128}), divide(needs({{50, 250}, {5, 5}, {80, 180}}), 300));
}

TEST(TableWidthDivision, KeepsAShortCellOnItsLineUnlessThatCutsAWord) {
  EXPECT_EQ((std::vector<int>{42, 418}), divide(needs({{16, 32}, {16, 460}}), 460));
  // The line's 100 would leave 300 for a word of 350: 10 px beyond both words, by what the lines want.
  EXPECT_EQ((std::vector<int>{46, 354}), divide(needs({{30, 90}, {340, 500}}), 400));
}

TEST(TableWidthDivision, KeepsNarrowWordsWholeWhereNotAllWordsFit) {
  // 34 and 70 stay; the two that want 200 and 150 share the 196 left.
  EXPECT_EQ((std::vector<int>{98, 34, 70, 98}), divide(needs({{190, 400}, {5, 9}, {60, 60}, {140, 300}}), 300));
}

TEST(TableWidthDivision, LeavesAColumnOfPicturesItsEvenShare) {
  EXPECT_EQ((std::vector<int>{100, 166, 34}), divide(needs({{0, 0}, {90, 900}, {5, 5}}, 0b001), 300));
}

TEST(TableWidthDivision, AddsUpAndHoldsEveryColumnAtItsLeast) {
  std::mt19937 random(7);
  int wordsFit = 0;
  for (int round = 0; round < 20000; ++round) {
    const auto columns = static_cast<uint8_t>(1 + random() % MAX_TABLE_COLS);
    const int least = MIN_COL_INNER_WIDTH + kPad;
    const auto total = static_cast<uint16_t>(columns * least + random() % 700);
    std::vector<TableColumnNeeds::Column> wanted(columns);
    for (auto& column : wanted) {
      column.word = static_cast<uint16_t>(random() % (random() % 4 == 0 ? 65536 : 120));
      column.line = static_cast<uint16_t>(std::min<uint32_t>(65535, column.word + random() % 600));
    }
    const TableColumnNeeds n = needs(wanted, round % 2 == 0 ? 0 : static_cast<uint8_t>(random() & random()));
    const std::vector<int> widths = divide(n, total);
    ASSERT_EQ(total, std::accumulate(widths.begin(), widths.end(), 0)) << "round " << round;
    for (const int width : widths) ASSERT_GE(width, least) << "round " << round;
    std::vector<int> words;
    for (const auto& column : wanted) words.push_back(std::max<int>(least, column.word + kPad));
    if (n.pictures != 0 || std::accumulate(words.begin(), words.end(), 0) > total) continue;
    ++wordsFit;
    for (size_t c = 0; c < widths.size(); ++c) ASSERT_GE(widths[c], words[c]) << "round " << round << ": a word is cut";
  }
  EXPECT_GT(wordsFit, 1000);
}

// --- The reader -----------------------------------------------------------------------------------------------------

struct Read {
  TableColumnNeeds needs;
  size_t bytes = 0;  // that it took before it had enough
};
Read read(const std::string& xhtml, const size_t piece = 512, const uint16_t total = 1000, const uint8_t codePad = 0) {
  std::vector<std::max_align_t> state(TableColumnReader::stateBytes() / sizeof(std::max_align_t) + 1);
  const GfxRenderer renderer;
  TableColumnReader reader(renderer, 1, std::nullopt, codePad, total);
  EXPECT_TRUE(reader.begin(state.data()));
  Read out;
  bool more = true;
  while (more && out.bytes < xhtml.size()) {
    const size_t n = std::min(piece, xhtml.size() - out.bytes);
    more = reader.feed(reinterpret_cast<const uint8_t*>(xhtml.data()) + out.bytes, n);
    out.bytes += n;
  }
  out.needs = reader.needs();
  return out;
}
// "word/line" a column, and the picture columns' bits.
std::string shown(const TableColumnNeeds& n) {
  std::string out;
  for (uint8_t c = 0; c < n.columns; ++c) {
    out += std::to_string(n.of[c].word) + "/" + std::to_string(n.of[c].line) + " ";
  }
  return out + "p" + std::to_string(n.pictures);
}
std::string column(const std::string& word, const std::string& line, const int spaces = 0) {
  return std::to_string(widthOf(word)) + "/" + std::to_string(widthOf(line) + spaces * kSpace) + " ";
}

TEST(TableColumnReaderTest, KeepsTheWidestWordAndLineOfEachColumn) {
  const Read got = read(
      "<table class='a'><tr><td>one three</td><td>7</td></tr>\n<tr><td> longest </td><td>\n 1 2 3\n"
      "</td></tr></table>");
  EXPECT_EQ(column("longest", "onethree", 1) + column("7", "123", 2) + "p0", shown(got.needs));
}

TEST(TableColumnReaderTest, GivesTheSameWhateverThePieces) {
  const std::string table =
      "<table border=\"1\"><thead><tr><th>Caf\xC3\xA9 &amp; bar</th><th><b>in bold</b></th></tr></thead><tbody>"
      "<tr><td>well-known<br/>\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E</td><td><p>two</p><p>parts &eacute;t&#233;</p></td>"
      "</tr></tbody></table><p>after</p>";
  const std::string whole = shown(read(table, table.size()).needs);
  for (size_t piece = 1; piece < 40; ++piece) EXPECT_EQ(whole, shown(read(table, piece).needs)) << piece;
}

TEST(TableColumnReaderTest, EndsAWordWhereTheLayoutMayBreakIt) {
  const auto word = [](const std::string& cell) { return read("<table><tr><td>" + cell + "</td></tr></table>").needs; };
  EXPECT_EQ(column("known", "well-known") + "p0", shown(word("well-known")));
  EXPECT_EQ(column("three", "onethree", 1) + "p0", shown(word("one<br/>three")));
  EXPECT_EQ(column("three", "onethree", 1) + "p0", shown(word("<p>one</p><p>three</p>")));
  // The space of &nbsp; does not break, a soft hyphen takes no room, inline markup ends no word.
  EXPECT_EQ(column("10 km", "10 km") + "p0", shown(word("10&nbsp;km")));
  EXPECT_EQ(column("softened", "softened") + "p0", shown(word("soft&shy;ened")));
  EXPECT_EQ(column("H2O", "H2O") + "p0", shown(word("H<sub>2</sub>O")));
  // Between two ideographs a line may break.
  EXPECT_EQ(column("\xE6\x97\xA5", "\xE6\x97\xA5\xE6\x9C\xAC") + "p0", shown(word("\xE6\x97\xA5\xE6\x9C\xAC")));
}

TEST(TableColumnReaderTest, MeasuresAWordLongerThanItsBuffer) {
  const std::string word(200, 'n');
  EXPECT_EQ(column(word, word) + "p0", shown(read("<table><tr><td>" + word + "</td></tr></table>", 512, 5000).needs));
}

TEST(TableColumnReaderTest, AddsTheFrameOfInlineCode) {
  const std::string table = "<table><tr><td>run <code>make all</code> now</td></tr></table>";
  EXPECT_EQ(column("make", "runmakeallnow", 3) + "p0", shown(read(table).needs));
  const std::string framed =
      std::to_string(widthOf("make") + 4) + "/" + std::to_string(widthOf("runmakeallnow") + 3 * kSpace + 2 * 4) + " p0";
  EXPECT_EQ(framed, shown(read(table, 512, 1000, 4).needs));
}

TEST(TableColumnReaderTest, CountsOnlyTheRowsWithACellForEveryColumn) {
  // The heading's cell spans both columns, which the reader does not see; the last row lacks a cell.
  const Read got = read(
      "<table><tr><th colspan='2'>A heading over both of the columns</th></tr>"
      "<tr><td>a</td><td>bb</td></tr><tr><td>far too long a word to count</td></tr></table>");
  EXPECT_EQ(column("a", "a") + column("bb", "bb") + "p0", shown(got.needs));
}

TEST(TableColumnReaderTest, TakesARowOfMoreThanEightCellsForNone) {
  std::string wide = "<tr>";
  for (int c = 0; c < 9; ++c) wide += "<td>word</td>";
  EXPECT_EQ(column("a", "a") + "p0", shown(read("<table>" + wide + "</tr><tr><td>a</td></tr></table>").needs));
}

TEST(TableColumnReaderTest, MarksTheColumnsOfPictures) {
  EXPECT_EQ("0/0 " + column("a", "a") + "p1", shown(read("<table><tr><td><img src='x.png'></td><td>a</td></tr>"
                                                         "</table>")
                                                        .needs));
}

// A card font loads a letter it was not told of from the card each time it is asked for its width.
TEST(TableColumnReaderTest, MakesTheLettersReadyThatItMeasures) {
  GfxRenderer::Letters letters;
  GfxRenderer::letters = &letters;
  read("<table><tr><td>one two <b>three</b></td><td>\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E</td></tr></table>");
  GfxRenderer::letters = nullptr;
  EXPECT_TRUE(letters.unready.empty()) << letters.unready.size() << " letters";
  EXPECT_EQ(0u, letters.ready.count('<')) << "the tags are not drawn";
  // Its characters are one em each: one tells the width of all.
  EXPECT_EQ(1u, letters.ready.count(0x65E5));
  EXPECT_EQ(0u, letters.ready.count(0x672C));
}

TEST(TableColumnReaderTest, StopsWhereTheGridDoes) {
  const std::string row = "<tr><td>row</td></tr>";
  const std::string kept = column("row", "row") + "p0";
  const auto stopsAfter = [](const std::string& read_, const std::string& rest) {
    const Read got = read(read_ + rest, 1);
    // An element is reported with the first bytes after its tag.
    EXPECT_LE(got.bytes, read_.size() + 4);
    return shown(got.needs);
  };
  EXPECT_EQ(kept, stopsAfter("<table>" + row + "</table>", "<table><tr><td>another table</td></tr></table>"));
  EXPECT_EQ(kept, stopsAfter("<table>" + row + "<tr><td><table>", "<tr><td>one inside it</td></tr></table>"));
  EXPECT_EQ(kept, shown(read("<table>" + row + "<tr><td>broken</p></td></tr></table>").needs));
  std::string endless = "<table>";
  while (endless.size() < 2 * TableColumnReader::kMaxBytes) endless += row;
  const Read got = read(endless);
  EXPECT_EQ(TableColumnReader::kMaxBytes, got.bytes);
  EXPECT_EQ(kept, shown(got.needs));
}

// --- A chapter ------------------------------------------------------------------------------------------------------

struct Table {
  std::vector<int> widths;
  // The rows' cells, their lines parted by '|'.
  std::vector<std::vector<std::string>> rows;
};

class TableColumnsLayout : public testing::Test {
 protected:
  fs::path work;
  int books = 0;
  std::string language = "en";
  Section::BuildParams params;
  bool degraded = false;  // the last build's

  void SetUp() override {
    work = fs::temp_directory_path() / ("epub_columns_" + std::to_string(getpid()) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
    params.viewportWidth = 460;
    params.viewportHeight = 600;
    params.lineCompression = TextScale();
    params.embeddedStyle = true;
  }
  void TearDown() override { fs::remove_all(work); }

  enum class Build { Heap, Arena, Slices };
  std::vector<Table> layout(const std::string& body, const Build build = Build::Heap) {
    const auto epub = syntheticBook(work, books++, body, {}, language);
    GfxRenderer renderer;
    Section section(epub, 0, renderer);
    BuildArena arena(48 * 1024);
    if (build != Build::Heap) section.setExternalBuildScratch(&arena);
    if (build == Build::Slices) {
      const host_clock::Ticking clock;
      int slices = 1;
      Section::BuildStep step;
      while ((step = section.stepSectionBuild(params, 1, {}, /*skipEviction=*/true)) == Section::BuildStep::More) {
        ++slices;
      }
      EXPECT_EQ(Section::BuildStep::Done, step);
      EXPECT_GT(slices, 1);
    } else {
      EXPECT_TRUE(section.createSectionFile(params, {}, /*skipEviction=*/true));
    }
    if (build != Build::Heap) section.setExternalBuildScratch(nullptr);
    degraded = section.isTableRowDegraded();
    EXPECT_TRUE(section.loadSectionFile(params));
    std::vector<Table> tables;
    for (uint16_t i = 0; i < section.pageCount; ++i) {
      section.currentPage = i;
      const auto page = section.loadPageFromSectionFile();
      if (!page) {
        ADD_FAILURE() << "page " << i << " did not load";
        continue;
      }
      for (const auto& el : page->elements) {
        if (el->getTag() == TAG_PageTable) tables.push_back(tableOf(static_cast<const PageTableFragment&>(*el)));
      }
    }
    return tables;
  }

  static Table tableOf(const PageTableFragment& fragment) {
    Table table;
    const TableColumnWidths& widths = fragment.getColumnWidths();
    table.widths.assign(widths.begin(), widths.begin() + fragment.getColumnCount());
    for (const TableRow& row : fragment.getRows()) {
      std::vector<std::string>& cells = table.rows.emplace_back();
      for (const TableCell& cell : row.cells) {
        std::string text;
        for (const auto& line : cell.lines) {
          if (!text.empty()) text += "|";
          for (uint16_t w = 0; w < line->wordCount(); ++w) text += (w == 0 ? "" : " ") + std::string(line->wordText(w));
        }
        cells.push_back(text);
      }
    }
    return table;
  }
};

const std::string kLopsided =
    "<table><tr><td>Dehydrated potatoes and onions</td><td>1</td><td>2</td><td>3</td><td>4</td></tr>"
    "<tr><td>Tea</td><td>5</td><td>6</td><td>7</td><td>8</td></tr></table>";

TEST_F(TableColumnsLayout, GivesTheRoomToTheColumnWithTheText) {
  const std::vector<Table> tables = layout("<p>Before.</p>" + kLopsided + "<p>After.</p>");
  ASSERT_EQ(1u, tables.size());
  ASSERT_EQ(5u, tables[0].widths.size());
  EXPECT_EQ(460, std::accumulate(tables[0].widths.begin(), tables[0].widths.end(), 0));
  EXPECT_GE(tables[0].widths[0], widthOf("Dehydratedpotatoesandonions") + 3 * kSpace + kPad);
  EXPECT_EQ("Dehydrated potatoes and onions", tables[0].rows[0][0]);
}

TEST_F(TableColumnsLayout, IsTheSameHoweverTheChapterIsBuilt) {
  // The first table starts far enough in that its tag is not in the first piece fed, and some tag spans two.
  std::string body;
  for (int i = 0; i < 40; ++i) body += "<p>Paragraph " + std::to_string(i) + " of the chapter.</p>" + kLopsided;
  const std::vector<Table> heap = layout(body);
  ASSERT_EQ(40u, heap.size());
  for (const Build build : {Build::Arena, Build::Slices}) {
    const std::vector<Table> other = layout(body, build);
    ASSERT_EQ(heap.size(), other.size());
    for (size_t i = 0; i < heap.size(); ++i) {
      EXPECT_EQ(heap[0].widths, other[i].widths) << i;
      EXPECT_EQ(heap[i].rows, other[i].rows) << i;
    }
    EXPECT_FALSE(degraded);
  }
}

// A page preview feeds the open elements' start tags and then the page's text, each from its own place in the file; the
// parser reports the <table> with the bytes after its tag.
TEST_F(TableColumnsLayout, IsTheSameOnAPageLaidOutAlone) {
  std::string body = "<p>Before.</p><div class=\"a\"><table class=\"b\"><tbody>";
  for (int i = 0; i < 60; ++i) {
    body += "<tr><td>Dehydrated potatoes and onions " + std::to_string(i) + "</td><td>1</td><td>2</td><td>3</td></tr>";
  }
  const auto epub = syntheticBook(work, books++, body + "</tbody></table></div>");
  GfxRenderer renderer;
  Section section(epub, 0, renderer);
  ASSERT_TRUE(section.createSectionFile(params, {}, /*skipEviction=*/true));
  ASSERT_TRUE(section.loadSectionFile(params));
  ASSERT_GT(section.pageCount, 2);
  const auto tableOn = [](const Page& page) {
    for (const auto& el : page.elements) {
      if (el->getTag() == TAG_PageTable) return tableOf(static_cast<const PageTableFragment&>(*el));
    }
    return Table{};
  };
  for (uint16_t n = 1; n < section.pageCount; ++n) {
    section.currentPage = n;
    const auto page = section.loadPageFromSectionFile();
    ASSERT_TRUE(page);
    PagePreviewFinder finder;
    ASSERT_TRUE(finder.begin(Section::sectionHtmlCachePath(epub->getCachePath(), 0),
                             section.getVisibleTextOffsetForPage(n).value_or(0), PagePreviewFinder::Starts::Table));
    ASSERT_EQ(PagePreviewFinder::Step::Found, finder.step(0));
    PagePreview place = finder.found();
    Section alone(epub, 0, renderer);
    alone.setPagePreview(&place);
    ASSERT_TRUE(alone.createSectionFile(params, {}, /*skipEviction=*/false));
    const auto shown = alone.loadPageFromSectionFile();
    ASSERT_TRUE(shown);
    const Table want = tableOn(*page);
    EXPECT_GT(want.widths.at(0), 460 / 4);
    EXPECT_EQ(want.widths, tableOn(*shown).widths) << "page " << n;
    EXPECT_EQ(want.rows, tableOn(*shown).rows) << "page " << n;
  }
}

TEST_F(TableColumnsLayout, StartsAFragmentAtTheRowThatWidensTheTable) {
  // The first row spans two of what are three columns, and is laid out before the second shows that.
  const std::vector<Table> tables = layout(
      "<table><tr><td>Dehydrated potatoes and onions</td><td>1</td></tr>"
      "<tr><td>Tea</td><td>5</td><td>a longer text than the others, over some lines</td></tr></table>");
  ASSERT_EQ(2u, tables.size());
  EXPECT_EQ((std::vector<int>{230, 230}), tables[0].widths) << "the needs are those of three columns";
  ASSERT_EQ(3u, tables[1].widths.size());
  EXPECT_GT(tables[1].widths[2], tables[1].widths[0]);
}

TEST_F(TableColumnsLayout, LetsACellSpanColumnsOfTheirOwnWidths) {
  const std::vector<Table> tables = layout(
      "<table><tr><td colspan=\"4\">1 2 3 4 5 6 7 8 9</td><td>x</td></tr>"
      "<tr><td>Dehydrated potatoes and onions</td><td>1</td><td>2</td><td>3</td><td>4</td></tr></table>");
  ASSERT_EQ(1u, tables.size());
  EXPECT_EQ("1 2 3 4 5 6 7 8 9", tables[0].rows[0][0]);
  EXPECT_EQ("Dehydrated potatoes and onions", tables[0].rows[1][0]);
}

TEST_F(TableColumnsLayout, DrawsARightToLeftTablesColumnsFromTheRight) {
  const std::vector<Table> ltr = layout(kLopsided);
  const std::vector<Table> rtl = layout("<div dir=\"rtl\">" + kLopsided + "</div>");
  ASSERT_EQ(1u, ltr.size());
  ASSERT_EQ(1u, rtl.size());
  EXPECT_EQ(std::vector<int>(ltr[0].widths.rbegin(), ltr[0].widths.rend()), rtl[0].widths);
}

TEST_F(TableColumnsLayout, HasEvenColumnsAndSaysSoWithoutTheMemoryToMeasure) {
  std::vector<Table> tables;
  {
    // Enough for the build's other blocks of a few KB, not for the reader's state.
    const HostLargestFreeBlock heap(TableColumnReader::stateBytes());
    tables = layout(kLopsided);
  }
  ASSERT_EQ(1u, tables.size());
  EXPECT_EQ(std::vector<int>(5, 92), tables[0].widths);
  EXPECT_TRUE(degraded) << "the reader rebuilds the chapter once";
  tables = layout(kLopsided);
  EXPECT_GT(tables.at(0).widths[0], 92);
  EXPECT_FALSE(degraded);
}

}  // namespace
