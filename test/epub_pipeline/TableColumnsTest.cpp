// How a grid's width is divided among its columns (TableColumns.h): the division itself, the reader that measures a
// table's cells ahead of the layout, and the pages a chapter gets from the two.
#include <esp_heap_caps.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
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
constexpr int kSpace = 6;        // the stub's
constexpr int kCjkLatinGap = 4;  // a quarter of its em

int widthOf(const std::string& text, const EpdFontFamily::Style style = EpdFontFamily::REGULAR) {
  return GfxRenderer().getTextAdvanceX(1, text.c_str(), style);
}

using Words = TableColumnNeeds::Words;

// {widest word, widest line} a column, and its other words' {width, weight}.
struct Wanted {
  uint16_t word;
  uint16_t line;
  std::vector<Words::Width> others = {};
};
TableColumnNeeds needs(const std::vector<Wanted>& columns, const uint8_t pictures = 0) {
  TableColumnNeeds out;
  for (const Wanted& wanted : columns) {
    TableColumnNeeds::Column& column = out.of[out.columns++];
    column.word = wanted.word;
    column.line = wanted.line;
    if (wanted.word > MIN_COL_INNER_WIDTH) column.words.add(wanted.word, 1);
    for (const Words::Width& other : wanted.others) column.words.add(other.px, other.weight);
  }
  out.pictures = pictures;
  return out;
}
std::vector<int> divide(const TableColumnNeeds& n, const uint16_t total) {
  const TableColumnWidths widths = divideTableWidth(n, total);
  return {widths.begin(), widths.begin() + n.columns};
}
uint32_t cuts(const TableColumnNeeds& n, const std::vector<int>& widths) {
  uint32_t sum = 0;
  for (size_t c = 0; c < widths.size(); ++c) sum += n.of[c].words.cutsAt(static_cast<uint16_t>(widths[c] - kPad));
  return sum;
}
// "width x weight" of each.
std::string shown(const Words& words) {
  std::string out;
  for (uint8_t i = 0; i < words.size; ++i) {
    out += (i == 0 ? "" : " ") + std::to_string(words.of[i].px) + "x" + std::to_string(words.of[i].weight);
  }
  return out;
}

// --- The widths kept of a column's words ----------------------------------------------------------------------------

TEST(TableColumnWords, KeepsEachWidthOnceWithItsWeight) {
  Words words;
  for (const uint16_t px : {50, 30, 90, 30, 70}) words.add(px, 1);
  words.add(50, 3);
  EXPECT_EQ("30x2 50x4 70x1 90x1", shown(words));
}

TEST(TableColumnWords, CountsTwoAsOneWhereThatMovesTheLeastOnceItIsFull) {
  const auto with = [](const uint16_t px) {
    Words words;
    for (const uint16_t w : {30, 40, 50, 60, 80, 100, 120, 140}) words.add(w, 1);
    words.add(px, 5);
    return shown(words);
  };
  EXPECT_EQ("30x1 40x1 50x1 60x1 80x1 100x1 120x1 140x6", with(139)) << "into the one above it";
  EXPECT_EQ("30x1 40x1 50x1 60x1 83x6 100x1 120x1 140x1", with(83)) << "the one below goes into it";
  EXPECT_EQ("40x2 50x1 60x1 80x1 100x1 120x1 140x1 200x5", with(200)) << "two others, the narrowest of the closest";
  EXPECT_EQ("10x5 40x2 50x1 60x1 80x1 100x1 120x1 140x1", with(10));
  // 138 to 140 is the least, but for five words; 38 to 40 moves one.
  Words words;
  for (const uint16_t w : {38, 40, 60, 80, 100, 120, 160}) words.add(w, 1);
  words.add(138, 5);
  words.add(140, 1);
  EXPECT_EQ("40x2 60x1 80x1 100x1 120x1 138x5 140x1 160x1", shown(words));
}

TEST(TableColumnWords, NeverForgetsAWordOrTheWidestWidth) {
  std::mt19937 random(11);
  for (int round = 0; round < 2000; ++round) {
    Words words;
    uint32_t weight = 0;
    uint16_t widest = 0;
    for (uint32_t i = 0, n = 1 + random() % 40; i < n; ++i) {
      const auto px = static_cast<uint16_t>(random() % (random() % 5 == 0 ? 65536 : 200));
      const auto w = static_cast<uint16_t>(1 + random() % 3);
      words.add(px, w);
      weight += w;
      widest = std::max(widest, px);
    }
    ASSERT_LE(words.size, Words::kMost);
    uint32_t kept = 0;
    for (uint8_t i = 0; i < words.size; ++i) {
      kept += words.of[i].weight;
      ASSERT_TRUE(i == 0 || words.of[i - 1].px < words.of[i].px) << shown(words);
    }
    ASSERT_EQ(weight, kept);
    ASSERT_EQ(widest, words.of[words.size - 1].px);
  }
}

TEST(TableColumnWords, CountsACutForEachLineAfterTheFirst) {
  Words words;
  words.add(40, 1);
  words.add(100, 3);
  EXPECT_EQ(0u, words.cutsAt(100));
  EXPECT_EQ(3u, words.cutsAt(99));
  EXPECT_EQ(3u, words.cutsAt(50));
  EXPECT_EQ(6u, words.cutsAt(49));
  EXPECT_EQ(1u + 3 * 2, words.cutsAt(39));
}

// --- The division ---------------------------------------------------------------------------------------------------

TEST(TableWidthDivision, IsEvenWhereEveryCellFitsOnOneLineSo) {
  EXPECT_EQ((std::vector<int>{100, 100, 100}), divide(needs({{20, 90}, {5, 5}, {40, 60}}), 300));
  // Each edge is rounded for itself.
  EXPECT_EQ((std::vector<int>{66, 67, 67}), divide(needs({{5, 5}, {5, 5}, {5, 5}}), 200));
}

TEST(TableWidthDivision, IsEvenWhereNotEveryColumnHasItsLeast) {
  EXPECT_EQ((std::vector<int>{33, 33, 34}), divide(needs({{200, 200}, {5, 5}, {5, 5}}), 100));
  EXPECT_EQ(TableColumnWidths{}, divideTableWidth({}, 300)) << "nothing was measured";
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
  // 34 and 70 stay. The words of 190 and 140 are cut once each, for 105 and 80, and share the 11 left.
  EXPECT_EQ((std::vector<int>{111, 34, 70, 85}), divide(needs({{190, 400}, {5, 9}, {60, 60}, {140, 300}}), 300));
}

TEST(TableWidthDivision, CutsTheFewestWordsWhereNotAllFit) {
  // One word of 100 among many of 60 in the first column, twelve of 90 in the second: 110 and 100 do not fit in 170.
  EXPECT_EQ((std::vector<int>{70, 100}), divide(needs({{100, 300, {{60, 20}}}, {90, 300, {{90, 11}}}}), 170));
  // The other way round.
  EXPECT_EQ((std::vector<int>{100, 70}), divide(needs({{90, 300, {{90, 11}}}, {100, 300, {{60, 20}}}}), 170));
}

TEST(TableWidthDivision, GivesBackWhatTheLastCutTookTooMuch) {
  // 50 are missing. A cut of the word of 60 brings 30 of them and one of the word of 200, which counts double, 100: so
  // the first can have its 30 back.
  const TableColumnNeeds n = needs({{60, 300}, {200, 300, {{200, 1}}}});
  const std::vector<int> widths = divide(n, 230);
  EXPECT_EQ((std::vector<int>{99, 131}), widths);
  EXPECT_EQ(2u, cuts(n, widths));
}

// Appendix B of Roosevelt's "Through the Brazilian Wilderness": a column of names beside seven of amounts, on a panel
// of 416 by 240. The widths are those of Source Serif at 10 pt; a number counts three times.
TEST(TableWidthDivision, KeepsTheRationTablesAmountsWholeBesideItsNames) {
  const Wanted names{125, 259, {{27, 1}, {29, 1}, {34, 1}, {36, 2},  {38, 2},  {41, 2},  {42, 3},  {43, 3}, {46, 1},
                                {47, 2}, {53, 2}, {55, 2}, {57, 2},  {58, 3},  {59, 1},  {60, 1},  {61, 2}, {62, 1},
                                {63, 1}, {66, 2}, {68, 1}, {69, 1},  {71, 1},  {73, 1},  {75, 2},  {79, 3}, {83, 1},
                                {85, 1}, {88, 1}, {96, 1}, {104, 1}, {111, 1}, {112, 1}, {114, 1}, {117, 2}}};
  const auto day = [](const uint16_t name) { return Wanted{name, name, {{31, 3}, {33, 3}, {42, 3}}}; };
  const TableColumnNeeds n = needs({names, day(44), day(50), day(53), day(49), day(54), day(42), day(42)});
  const std::vector<int> widths = divide(n, 394);
  EXPECT_EQ(394, std::accumulate(widths.begin(), widths.end(), 0));
  EXPECT_GE(widths[0], 84);
  for (size_t c = 1; c < widths.size(); ++c) EXPECT_GE(widths[c], 33 + kPad) << "\"100\" is cut in column " << c;
  // Shared evenly among the columns whose words do not fit, as before.
  EXPECT_LT(cuts(n, widths), cuts(n, {50, 50, 49, 49, 49, 49, 49, 49}) / 2);
}

TEST(TableWidthDivision, LeavesAColumnOfPicturesItsEvenShare) {
  EXPECT_EQ((std::vector<int>{100, 166, 34}), divide(needs({{0, 0}, {90, 900}, {5, 5}}, 0b001), 300));
}

TEST(TableWidthDivision, AddsUpAndHoldsEveryColumnAtItsLeast) {
  std::mt19937 random(7);
  int wordsFit = 0;
  uint64_t cutsNow = 0;  // where not all words fit
  uint64_t cutsEven = 0;
  for (int round = 0; round < 6000; ++round) {
    const auto columns = static_cast<uint8_t>(1 + random() % MAX_TABLE_COLS);
    const int least = MIN_COL_INNER_WIDTH + kPad;
    const auto total = static_cast<uint16_t>(columns * least + random() % 700);
    std::vector<Wanted> wanted(columns);
    for (auto& column : wanted) {
      column.word = static_cast<uint16_t>(random() % (random() % 4 == 0 ? 65536 : 120));
      column.line = static_cast<uint16_t>(std::min<uint32_t>(65535, column.word + random() % 600));
      if (column.word <= MIN_COL_INNER_WIDTH) continue;
      for (uint32_t more = random() % 12; more > 0; --more) {
        const auto px = static_cast<uint16_t>(MIN_COL_INNER_WIDTH + 1 + random() % (column.word - MIN_COL_INNER_WIDTH));
        column.others.push_back({px, static_cast<uint16_t>(1 + random() % 9)});
      }
    }
    const TableColumnNeeds n = needs(wanted, round % 2 == 0 ? 0 : static_cast<uint8_t>(random() & random()));
    const std::vector<int> widths = divide(n, total);
    ASSERT_EQ(total, std::accumulate(widths.begin(), widths.end(), 0)) << "round " << round;
    for (const int width : widths) ASSERT_GE(width, least) << "round " << round;
    std::vector<int> words;
    for (const auto& column : wanted) words.push_back(std::max<int>(least, column.word + kPad));
    if (n.pictures != 0) continue;
    if (std::accumulate(words.begin(), words.end(), 0) <= total) {
      ++wordsFit;
      ASSERT_EQ(0u, cuts(n, widths)) << "round " << round;
    } else {
      const TableColumnWidths even = evenTableWidths(columns, total);
      cutsNow += cuts(n, widths);
      cutsEven += cuts(n, {even.begin(), even.begin() + columns});
    }
  }
  EXPECT_GT(wordsFit, 500);
  EXPECT_LT(cutsNow, cutsEven * 3 / 4);
}

// --- The reader -----------------------------------------------------------------------------------------------------

struct Read {
  TableColumnNeeds needs;
  size_t bytes = 0;  // that it took before it had enough
};
Read read(const std::string& xhtml, const size_t piece = 512, const uint16_t total = 1000, const uint8_t codePad = 0,
          const bool cjkLatinGap = false) {
  std::vector<std::max_align_t> state(TableColumnReader::stateBytes() / sizeof(std::max_align_t) + 1);
  const GfxRenderer renderer;
  TableColumnReader reader(renderer, 1, std::nullopt, codePad, total, /*bold=*/false, /*styles=*/nullptr,
                           /*bionic=*/false, cjkLatinGap);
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

TEST(TableColumnReaderTest, KeepsTheWidthsOfTheWordsANarrowColumnCuts) {
  // Of every row. "of" and "7" fit whatever the width; a word with a digit counts three times.
  const TableColumnNeeds got = read(
                                   "<table><tr><td>expedition of canoes</td><td>7</td></tr>"
                                   "<tr><td>canoes expedition</td><td>100,000</td></tr>"
                                   "<tr><td>expedition 12-14.5</td><td>7</td></tr></table>")
                                   .needs;
  ASSERT_LE(widthOf("of"), MIN_COL_INNER_WIDTH);
  Words first;
  for (const auto& [word, weight] : {std::pair{"expedition", 3}, {"canoes", 2}, {"12-", 3}, {"14.5", 3}}) {
    const auto px = static_cast<uint16_t>(widthOf(word));
    if (px > MIN_COL_INNER_WIDTH) first.add(px, static_cast<uint16_t>(weight));
  }
  EXPECT_EQ(shown(first), shown(got.of[0].words));
  EXPECT_EQ(std::to_string(widthOf("100,000")) + "x3", shown(got.of[1].words));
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
  EXPECT_EQ(column("three", "three") + "p0", shown(word("one<br/>three")));
  EXPECT_EQ(column("three", "three") + "p0", shown(word("<p>one</p><p>three</p>")));
  // The space of &nbsp; does not break, a soft hyphen takes no room, inline markup ends no word.
  EXPECT_EQ(column("10 km", "10 km") + "p0", shown(word("10&nbsp;km")));
  EXPECT_EQ(column("softened", "softened") + "p0", shown(word("soft&shy;ened")));
  EXPECT_EQ(column("H2O", "H2O") + "p0", shown(word("H<sub>2</sub>O")));
  // Between two ideographs a line may break.
  EXPECT_EQ(column("\xE6\x97\xA5", "\xE6\x97\xA5\xE6\x9C\xAC") + "p0", shown(word("\xE6\x97\xA5\xE6\x9C\xAC")));
}

// A style sheet or a script some books have in a cell, and the brackets around a ruby's reading.
TEST(TableColumnReaderTest, LeavesOutWhatThePageDoesNotShow) {
  const auto cell = [](const std::string& what) {
    return shown(read("<table><tr><td>" + what + "</td><td>7</td></tr></table>").needs);
  };
  const std::string plain = cell("one three");
  EXPECT_EQ(plain, cell("one <style>.averylongclassname { color: red }</style>three"));
  EXPECT_EQ(plain, cell("<script>var <b>averylongname</b> = 1;</script>one three"));
  EXPECT_EQ(plain, cell("one three<rp>(averylongreading)</rp>"));
}

// A column wants the longest of its cells' lines, not all of a cell's in one (CellLinesTest.cpp). Of a table with an
// address in each cell the columns were divided as if none of them had lines.
TEST(TableColumnReaderTest, MeasuresEachLineOfACellForItself) {
  const auto cell = [](const std::string& what, const uint16_t total = 1000) {
    return shown(read("<table><tr><td>" + what + "</td></tr></table>", 512, total).needs);
  };
  const std::string longest = column("three", "twothreefour", 2) + "p0";
  EXPECT_EQ(longest, cell("one<br/>two three four<br/>five"));
  EXPECT_EQ(longest, cell("<p>two three four</p><p>five one</p>"));
  EXPECT_EQ(longest, cell("one<div>two <b></b>three four</div>five"));
  EXPECT_EQ(longest, cell("<h3></h3>one<hr/>two three four"));
  EXPECT_EQ(longest, cell("<center>one</center><center>two three four</center>"));
  EXPECT_EQ(longest, cell("<pre>one\ntwo three four\nfive</pre>"));
  EXPECT_EQ(longest, cell("<pre>one</pre>two three\nfour"));
  // No line is measured past the table's width, but each up to it.
  const std::string words = "alpha bravo charlie delta echo foxtrot golf hotel";
  EXPECT_EQ(cell(words, 100), cell(words + "<br/>one", 100));
  EXPECT_EQ(cell(words, 100), cell("one<br/>" + words, 100));
}

// Chinese and Japanese text has a quarter em between a character and a letter or digit.
TEST(TableColumnReaderTest, CountsTheGapsBesideDigitsInALine) {
  const std::string year = "\xE5\xB9\xB4";
  const std::string month = "\xE6\x9C\x88";
  const std::string date = "2024" + year + "12" + month;
  const auto cell = [](const std::string& what, const bool gap) {
    return read("<table><tr><td>" + what + "</td></tr></table>", 512, 1000, 0, gap).needs.of[0];
  };
  EXPECT_EQ(widthOf(date), cell(date, false).line);
  EXPECT_EQ(widthOf(date) + 3 * kCjkLatinGap, cell(date, true).line);
  EXPECT_EQ(widthOf("2024"), cell(date, true).word);
  EXPECT_EQ(widthOf("2024" + year) + kCjkLatinGap, cell("2024<b></b>" + year, true).line);
  EXPECT_EQ(widthOf(year + month), cell(year + month, true).line);
  EXPECT_EQ(widthOf("2024" + year) + kSpace, cell("2024 " + year, true).line);
  EXPECT_EQ(widthOf(date) + 3 * kCjkLatinGap, cell("12" + month + "<br/>" + date, true).line);
}

// As the layout sets it (CjkNoteMarks): on the line of the character it stands on, with no gap beside it in CJK text.
TEST(TableColumnReaderTest, KeepsANoteMarkWithItsCharacter) {
  const std::string year = "\xE5\xB9\xB4";
  const auto cell = [](const std::string& what) {
    return read("<table><tr><td>" + what + "</td></tr></table>", 512, 1000, 0, /*cjkLatinGap=*/true).needs.of[0];
  };
  const auto marked = cell(year + "<sup>1</sup>" + year);
  EXPECT_EQ(widthOf(year + "1"), marked.word);
  EXPECT_EQ(widthOf(year + "1" + year), marked.line);
  EXPECT_EQ(widthOf("A1" + year + year) + kCjkLatinGap, cell("A<sub>1</sub>" + year + year).line);
  // One that stands on nothing is text of its own.
  EXPECT_EQ(widthOf("1" + year) + kCjkLatinGap, cell("<sup>1</sup>" + year).line);
  EXPECT_EQ(widthOf(year + "1" + year) + kSpace + kCjkLatinGap, cell(year + " <sup>1</sup>" + year).line);
}

TEST(TableColumnReaderTest, MeasuresEachLetterInTheWeightItIsSetIn) {
  // Bold that ends with the word, as a Markdown table's header has it: the word is still open when its tag closes.
  const auto word = [](const std::string& cell) {
    return static_cast<int>(read("<table><tr><td>" + cell + "</td></tr></table>").needs.of[0].word);
  };
  const int bold = widthOf("Ounces", EpdFontFamily::BOLD);
  ASSERT_GT(bold, widthOf("Ounces"));
  EXPECT_EQ(bold, word("<b>Ounces</b>"));
  EXPECT_EQ(bold, word("<strong>Ounces</strong> a"));
  EXPECT_EQ(bold, word("<h3>Ounces</h3>"));
  EXPECT_EQ(bold, word("<b><b>Oun</b>ces</b>"));
  // A heading cell's, by its tag alone; the cell beside it is not one.
  const TableColumnNeeds headed = read("<table><tr><th>Ounces</th><td>Ounces</td></tr></table>").needs;
  EXPECT_EQ(bold, headed.of[0].word);
  EXPECT_EQ(widthOf("Ounces"), headed.of[1].word);
  // Within a word, either way round.
  EXPECT_EQ(widthOf("Oun", EpdFontFamily::BOLD) + widthOf("ces"), word("<b>Oun</b>ces"));
  EXPECT_EQ(widthOf("Oun") + widthOf("ces", EpdFontFamily::BOLD), word("Oun<b>ces</b>"));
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

TEST(TableColumnReaderTest, EndsTheOpenCellAndItsRowWhereARowOpens) {
  // As the layout does. The second row's words count for its own cells, and no cell comes before its first.
  EXPECT_EQ(column("alpha", "alpha") + "p0",
            shown(read("<table><tr><td>alpha<tr><td>b</td></tr></td></tr></table>").needs));
  EXPECT_EQ(column("one", "one") + column("three", "three") + "p0",
            shown(read("<table><tr><td>one</td><td>two<tr><td>a</td><td>three</td></tr></td></tr></table>").needs));
  EXPECT_EQ(column("one", "one") + "p0", shown(read("<table><tr><td>one</td><tr><td>a</td></tr></tr></table>").needs));
  EXPECT_EQ(column("one", "one") + "p0",
            shown(read("<table><tr><td>one<tr>stray <img src='x.png'/><td>a</td></tr></td></tr></table>").needs));
}

TEST(TableColumnReaderTest, CountsARowOnce) {
  // A word's weight is how often it stands in the table: twice here, not once more at the next <tr>.
  const std::string row = "<tr><td>expedition</td></tr>";
  EXPECT_EQ(std::to_string(widthOf("expedition")) + "x2",
            shown(read("<table>" + row + row + "</table>").needs.of[0].words));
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

// The weight of a row or a cell is that of the text in it, as any other element's.
TEST(TableColumnReaderTest, AsksForTheStyleOfEveryTagInTheTable) {
  struct Styles final : CellStyles {
    std::string asked;
    Style styleOf(const char* name, const char** atts, const int level) override {
      asked += name + std::to_string(level) + (atts[0] != nullptr ? "." + std::string(atts[1]) : "") + " ";
      if (strcmp(name, "tr") == 0 && atts[0] != nullptr) return {CssFontWeight::Bold};
      if (strcmp(name, "td") == 0 && atts[0] != nullptr) return {CssFontWeight::Normal};
      return {};
    }
  } styles;
  std::vector<std::max_align_t> state(TableColumnReader::stateBytes(true) / sizeof(std::max_align_t) + 1);
  const GfxRenderer renderer;
  TableColumnReader reader(renderer, 1, std::nullopt, 0, 1000, false, &styles);
  ASSERT_TRUE(reader.begin(state.data()));
  const std::string table =
      "<table><thead class='h'><tr class='top'><td><span class='s'>Ounces</span></td><td class='c'>Ounces</td></tr>"
      "</thead><tr><td>one</td><td><p>two</p></td></tr></table> ";
  reader.feed(reinterpret_cast<const uint8_t*>(table.data()), table.size());
  EXPECT_EQ("thead1.h tr2.top td3 span4.s td3.c tr1 td2 td2 p3 ", styles.asked);
  EXPECT_EQ(widthOf("Ounces", EpdFontFamily::BOLD), reader.needs().of[0].word);
  EXPECT_EQ(widthOf("Ounces"), reader.needs().of[1].word);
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
  EXPECT_EQ(kept, shown(read("<table>" + row + "<tr><td>broken<!-- </td></tr></table>").needs));
  // An error the layout reads past is read past here.
  EXPECT_EQ(column("broken", "broken") + "p0",
            shown(read("<table>" + row + "<tr><td>broken</p></td></tr></table>").needs));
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
  // The words drawn in bold, in reading order, and those in italics.
  std::string bold;
  std::string italic;
};

class TableColumnsLayout : public testing::Test {
 protected:
  fs::path work;
  int books = 0;
  std::string language = "en";
  std::string css;  // the chapter's stylesheet; empty: none
  Section::BuildParams params;
  size_t arenaBytes = 48 * 1024;
  bool degraded = false;    // the last build's
  size_t wordsOnPages = 0;  // the last build's, outside its tables
  size_t linesOnPages = 0;  // likewise
  std::string boldOnPages;  // likewise: the words drawn in bold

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

  static std::string styledDocument(const std::string& body) {
    return "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html "
           "xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>C</title>"
           "<link rel=\"stylesheet\" type=\"text/css\" href=\"style.css\"/></head><body>" +
           body + "</body></html>";
  }

  std::shared_ptr<Epub> styledBook(const std::string& body) {
    return syntheticBookFromDocument(work, books++, styledDocument(body), {{"style.css", "text/css", css}}, language);
  }

  enum class Build { Heap, Arena, Slices };
  std::vector<Table> layout(const std::string& body, const Build build = Build::Heap) {
    const auto epub = css.empty() ? syntheticBook(work, books++, body, {}, language) : styledBook(body);
    GfxRenderer renderer;
    Section section(epub, 0, renderer);
    BuildArena arena(arenaBytes);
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
    wordsOnPages = linesOnPages = 0;
    boldOnPages.clear();
    for (uint16_t i = 0; i < section.pageCount; ++i) {
      section.currentPage = i;
      const auto page = section.loadPageFromSectionFile();
      if (!page) {
        ADD_FAILURE() << "page " << i << " did not load";
        continue;
      }
      for (const auto& el : page->elements) {
        if (el->getTag() == TAG_PageTable) tables.push_back(tableOf(static_cast<const PageTableFragment&>(*el)));
        if (el->getTag() == TAG_PageLine) {
          const auto& line = static_cast<const PageLine&>(*el).getBlock();
          wordsOnPages += line->wordCount();
          ++linesOnPages;
          for (uint16_t w = 0; w < line->wordCount(); ++w) {
            if ((line->wordStyle(w) & EpdFontFamily::BOLD) != 0) boldOnPages += std::string(line->wordText(w)) + " ";
          }
        }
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
          for (uint16_t w = 0; w < line->wordCount(); ++w) {
            text += (w == 0 ? "" : " ") + std::string(line->wordText(w));
            if ((line->wordStyle(w) & EpdFontFamily::BOLD) != 0) table.bold += std::string(line->wordText(w)) + " ";
            if ((line->wordStyle(w) & EpdFontFamily::ITALIC) != 0) table.italic += std::string(line->wordText(w)) + " ";
          }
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

// Where the chapter has shown an error before the table, a cell ends at the next one's start tag for the layout. It
// does for the reader that measures the columns as well, though that one begins at the table: the bold ends with its
// cell.
TEST_F(TableColumnsLayout, MeasuresATableWithoutItsEndTagsAsItIsLaidOut) {
  const std::string error = "<p>Before.</x></p>";
  const std::string rest = "<td>Dehydrated potatoes and onions</table><p>After.</p>";
  const std::vector<Table> whole = layout(error + "<table><tr><td><b>Ounces</b></td><td>Ounces</td>" + rest);
  const std::vector<Table> open = layout(error + "<table><tr><td><b>Ounces<td>Ounces" + rest);
  ASSERT_EQ(1u, whole.size());
  ASSERT_EQ(1u, open.size());
  EXPECT_EQ(whole[0].rows, open[0].rows);
  EXPECT_EQ("Ounces ", open[0].bold);
  EXPECT_EQ(whole[0].bold, open[0].bold);
  EXPECT_EQ(whole[0].widths, open[0].widths);
}

// The card does not give one piece of the table while it is measured. The rows before it set the columns, and the
// chapter is marked to be laid out again: kept without a word, it had those columns for good.
TEST_F(TableColumnsLayout, ACardErrorWhileMeasuringMarksTheChapter) {
  constexpr size_t kPiece = 512;  // what one read of measureTable() asks for
  css = "td { font-weight: normal }";
  params.viewportHeight = 3000;  // one page
  std::string table = "<table>";
  while (table.size() < 2 * kPiece) table += "<tr><td>Tea</td><td>5</td><td>6</td></tr>";
  table += "<tr><td>Dehydrated potatoes and onions</td><td>1</td><td>2</td></tr></table>";
  const std::string body = "<p>Before.</p>" + table + "<p>After.</p>";
  const std::vector<Table> whole = layout(body);
  ASSERT_EQ(1u, whole.size());
  ASSERT_FALSE(degraded);

  const size_t start = styledDocument(body).find("<table");
  for (size_t at = 0; at < table.size(); at += kPiece) {
    SCOPED_TRACE("no bytes from " + std::to_string(at) + " of the table on");
    HalFile::failReadAt = static_cast<long>(start + at);
    HalFile::failReadAtTimes = 1;
    const std::vector<Table> tables = layout(body);
    const bool failed = HalFile::failReadAt == -1;
    HalFile::failReadAt = HalFile::failReadAtTimes = -1;
    ASSERT_TRUE(failed) << "no read began there";
    ASSERT_EQ(1u, tables.size());
    EXPECT_EQ(whole[0].rows.size(), tables[0].rows.size()) << "the text is all there";
    EXPECT_NE(whole[0].widths, tables[0].widths);
    EXPECT_TRUE(degraded);
  }

  EXPECT_EQ(whole[0].widths, layout(body)[0].widths);
  EXPECT_FALSE(degraded);
}

// A column is given the width of its widest word. The whole-em grid of a Chinese or Japanese book's lines took up to a
// character off that, and the number went over two lines. The table is notoriouslab's (discussion #1304).
TEST_F(TableColumnsLayout, DoesNotCutANumberInAChineseOrJapaneseBook) {
  const std::string table =
      "<table>\n<tr><td>項目</td><td>人物</td><td>數量</td></tr>\n"
      "<tr><td>甲</td><td>孫悟空與須菩提祖師</td><td>1234</td></tr>\n"
      "<tr><td>乙</td><td>孫悟空與須菩提祖師</td><td>56789</td></tr>\n</table>";
  for (const char* const of : {"zh-TW", "ja", "en"}) {
    language = of;
    for (uint16_t width = 240; width <= 460; width += 5) {
      SCOPED_TRACE(std::string(of) + ", " + std::to_string(width) + " px");
      params.viewportWidth = width;
      const std::vector<Table> tables = layout(table);
      ASSERT_EQ(1u, tables.size());
      ASSERT_EQ(3u, tables[0].rows.size());
      ASSERT_EQ(3u, tables[0].rows[1].size());
      EXPECT_EQ("1234", tables[0].rows[1][2]);
      EXPECT_EQ("56789", tables[0].rows[2][2]);
    }
  }
}

// Nor one with a point, a separator, a percent sign or a unit, from the width on that holds every column's widest. The
// quarter em before the year's character counts: without it that went to a line of its own.
TEST_F(TableColumnsLayout, KeepsANumberWithWhatBelongsToIt) {
  const std::vector<std::vector<std::string>> rows = {{"2020", "5.6%", "12kg", "2024\xE5\xB9\xB4"},
                                                      {"2021", "12.34%", "1,234.5", "998\xE5\xB9\xB4"},
                                                      {"2022", "-7.5%", "1,234.5kg", "56789\xE5\xB9\xB4"}};
  std::string table =
      "<table>\n<tr><td>\xE5\xB9\xB4</td><td>\xE6\xAF\x94\xE4\xBE\x8B</td>"
      "<td>\xE9\x87\x8D\xE9\x87\x8F</td><td>\xE6\x97\xA5\xE6\x9C\x9F</td></tr>\n";
  std::vector<int> needs(4);
  for (const auto& row : rows) {
    table += "<tr>";
    for (size_t c = 0; c < row.size(); ++c) {
      table += "<td>" + row[c] + "</td>";
      needs[c] = std::max(needs[c], widthOf(row[c]) + kPad + (c == 3 ? kCjkLatinGap : 0));
    }
    table += "</tr>\n";
  }
  table += "</table>";
  const int least = std::accumulate(needs.begin(), needs.end(), 0);
  ASSERT_LT(least, 300);
  for (const char* const of : {"zh-TW", "ja", "en"}) {
    language = of;
    for (int width = least; width <= least + 80; width += 4) {
      SCOPED_TRACE(std::string(of) + ", " + std::to_string(width) + " px");
      params.viewportWidth = static_cast<uint16_t>(width);
      const std::vector<Table> tables = layout(table);
      ASSERT_EQ(1u, tables.size());
      ASSERT_EQ(rows.size() + 1, tables[0].rows.size());
      for (size_t r = 0; r < rows.size(); ++r) {
        std::vector<std::string> cells = tables[0].rows[r + 1];
        for (std::string& cell : cells) std::erase(cell, ' ');  // between the words of a line, a number and its year
        EXPECT_EQ(rows[r], cells);
      }
    }
  }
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

// A header whose words the book sets in bold: what opens and closes before and after each of them, and around the
// table.
struct BoldBy {
  const char* name;
  std::string css;
  std::string cell;   // its start tag
  std::string opens;  // in the cell
  std::string closes;
  bool bold = true;
  std::string before = {};  // the table
  std::string after = {};
};
std::string headed(const BoldBy& by) {
  std::string rows = "<thead><tr class=\"top\">";
  const std::string end = by.cell.starts_with("<th") ? "</th>" : "</td>";
  for (const char* head : {"Ingredients", "Ounces", "Remarks"}) rows += by.cell + by.opens + head + by.closes + end;
  rows += "</tr></thead><tbody>";
  rows += "<tr><td>Rice</td><td>16</td><td>Boiled with salt every second evening at the camp</td></tr>";
  return by.before + "<table>" + rows + "</tbody></table>" + by.after + "<p>After.</p>";
}

TEST_F(TableColumnsLayout, HasRoomForAWordTheStylesheetSetsInBold) {
  params.viewportWidth = 300;
  css = "p { margin: 0 }";
  const auto only = [this](const BoldBy& by, const Build build = Build::Heap) {
    css = "p { margin: 0 }\n" + by.css;
    const std::vector<Table> tables = layout(headed(by), build);
    EXPECT_EQ(1u, tables.size()) << by.name;
    return tables.empty() ? Table{} : tables[0];
  };
  const Table bold = only({"tag", "", "<td>", "<b>", "</b>"});
  const Table plain = only({"none", "", "<td>", "", "", false});
  ASSERT_EQ("Ingredients Ounces Remarks ", bold.bold);
  ASSERT_EQ("", plain.bold);
  ASSERT_NE(bold.widths, plain.widths) << "a table that shows no difference";
  ASSERT_EQ((std::vector<std::string>{"Ingredients", "Ounces", "Remarks"}), bold.rows[0]);

  const std::vector<BoldBy> all = {
      {"a class", ".hd { font-weight: bold }", "<td>", "<span class=\"hd\">", "</span>"},
      {"a weight in numbers", ".hd { font-weight: 600 }", "<td>", "<span class=\"hd\">", "</span>"},
      {"a paragraph's class", ".hd { font-weight: bold }", "<td>", "<p class=\"x hd\">", "</p>"},
      {"a style attribute", "", "<td>", "<span style=\"font-weight: bold\">", "</span>"},
      {"an id", "#h { font-weight: bold }", "<td>", "<span id=\"h\">", "</span>"},
      {"the row above it", ".top span { font-weight: bold }", "<td>", "<span>", "</span>"},
      {"the cell above it", "td.hd > span { font-weight: bold }", "<td class=\"hd\">", "<span>", "</span>"},
      {"the element around it", ".hd { font-weight: bold }", "<td>", "<div class=\"hd\"><i>", "</i></div>"},
      {"the table's head", "thead { font-weight: bold }", "<td>", "", ""},
      {"bold again in what is not", ".n { font-weight: normal }", "<td>", "<b><i class=\"n\"><b>", "</b></i></b>"},
      {"a tag not bold", "b { font-weight: normal }", "<td>", "<b>", "</b>", false},
      {"not bold within bold", ".n { font-weight: normal }", "<td>", "<b><span class=\"n\">", "</span></b>", false},
      {"a tag that inherits", "b { font-weight: inherit }", "<td>", "<b>", "</b>", false},
      {"the cell", ".hd { font-weight: bold }", "<td class=\"hd\">", "", ""},
      {"the row", ".top { font-weight: bold }", "<td>", "", ""},
      {"a cell in the bold row that is not", ".top { font-weight: bold } td { font-weight: normal }", "<td>", "", "",
       false},
      {"a heading cell", "", "<th>", "", ""},
      {"a heading cell's paragraph", "", "<th>", "<p>", "</p>"},
      {"a heading cell that is not", "th { font-weight: normal }", "<th>", "", "", false},
      {"a heading cell that inherits", "th { font-weight: inherit }", "<th>", "", "", false},
  };
  for (const BoldBy& by : all) {
    for (const Build build : {Build::Heap, Build::Arena, Build::Slices}) {
      const Table got = only(by, build);
      EXPECT_EQ(by.bold ? bold.bold : "", got.bold) << by.name << ": how it is drawn";
      EXPECT_EQ(by.bold ? bold.widths : plain.widths, got.widths) << by.name;
      EXPECT_EQ(by.bold ? bold.rows : plain.rows, got.rows) << by.name;
      EXPECT_FALSE(degraded) << by.name;
    }
  }
}

// Tables taken from Wikipedia carry the key they are sorted by in front of a cell's text, hidden.
TEST_F(TableColumnsLayout, GivesNoRoomToTextThatIsNotShown) {
  params.viewportWidth = 300;
  const auto only = [this](const std::string& hidden, const Build build) {
    const std::vector<Table> tables =
        layout("<table><tr><td>" + hidden + "7</td><td>Boiled with salt every second evening at the camp</td></tr>" +
                   "<tr><td>16</td><td>Rice</td></tr></table>",
               build);
    EXPECT_EQ(1u, tables.size());
    return tables.empty() ? Table{} : tables[0];
  };
  css =
      ".key { display: none } .unseen { visibility: hidden } .clear { opacity: 0 } td > i { display: none } "
      ".glass { color: transparent } .mark { font-size: 1px }";
  const Table none = only("", Build::Heap);
  ASSERT_NE(none.widths, only("<span>00000000007</span> ", Build::Heap).widths) << "a key that needs no room";
  ASSERT_EQ("7", none.rows[0][0]);

  const std::string key = "00000000007";
  const std::vector<std::string> all = {
      "<span style=\"display:none\">" + key + "</span>",
      "<span class=\"key\">" + key + "</span>",
      "<span class=\"unseen\">" + key + "</span>",
      "<span class=\"clear\">" + key + "</span>",
      "<i>" + key + "</i>",
      "<span hidden=\"hidden\">" + key + "</span>",
      "<p class=\"key\">" + key + "</p>",
      "<span class=\"glass\">" + key + "</span>",
      "<span class=\"mark\"><b>" + key + "</b></span>",
      // What stands in it is hidden with it, and its end shows no more than its start.
      "<span class=\"key\"><b>" + key + "</b> " + key + "</span>",
      "<div class=\"key\"><table><tr><td>" + key + "</td></tr></table></div>",
      "<span class=\"key\"><img src=\"x.png\"/></span>",
      "<p style=\"margin:0; border:0; height:0\">" + key + "</p>",
  };
  for (const std::string& hidden : all) {
    for (const Build build : {Build::Heap, Build::Arena, Build::Slices}) {
      const Table got = only(hidden, build);
      EXPECT_EQ(none.rows, got.rows) << hidden << ": what is drawn";
      EXPECT_EQ(none.widths, got.widths) << hidden;
      EXPECT_FALSE(degraded) << hidden;
    }
  }

  // The words around it keep their room, whole where it stands inside one.
  const auto with = [&](const std::string& cell) { return only(cell + "<br/>", Build::Heap); };
  const Table shown = with("Ingredients of it");
  ASSERT_NE(none.widths, shown.widths);
  for (const char* const by : {"<span class=\"key\">", "<span class=\"glass\">", "<span hidden=\"\">"}) {
    const std::string hidden = by + key + "</span>";
    for (const std::string& cell : {hidden + "Ingredients of it", "Ingredients of it" + hidden,
                                    "Ingredients " + hidden + "of it", "Ingre" + hidden + "dients of it"}) {
      const Table got = with(cell);
      EXPECT_EQ(shown.rows, got.rows) << cell << ": what is drawn";
      EXPECT_EQ(shown.widths, got.widths) << cell;
    }
  }
}

// Its end tags closed the table around it: the rest of that one went on as one paragraph.
TEST_F(TableColumnsLayout, StaysWholeAroundATableThatIsNotShown) {
  params.viewportWidth = 300;
  css = ".key { display: none }";
  const auto inTable = [](const std::string& row) {
    return "<p>Before.</p><table>" + row + "<tr><td>Tea</td><td>Boiled every second evening</td></tr>" +
           "<tr><td>Rice</td><td>16</td></tr></table><p>After.</p>";
  };
  const std::string cells = "<tr><td>0000</td><td>0000</td></tr>";
  const std::string table = "<table>" + cells + "</table>";
  const std::string hiddenTable = "<table class=\"key\">" + cells + "</table>";
  const std::string nested = "<table><tr><td>in " + hiddenTable + " it</td><td>two</td></tr></table>";
  // Without where the lines end: a row or a cell that is hidden as a whole still counts for the columns' widths.
  const auto textOf = [](const std::vector<Table>& tables) {
    std::string text;
    for (const Table& each : tables) {
      text += "[table]";
      for (const auto& row : each.rows) {
        for (const std::string& cell : row) text += " " + cell + ";";
        text += " /";
      }
    }
    std::replace(text.begin(), text.end(), '|', ' ');
    return text;
  };
  struct Case {
    std::string with;
    std::string without;
  };
  const std::vector<Case> all = {
      {"<tr><td>one <div class=\"key\">" + table + "</div> two</td><td>7</td></tr>",
       "<tr><td>one two</td><td>7</td></tr>"},
      {"<tr><td>one " + hiddenTable + " two</td><td>7</td></tr>", "<tr><td>one two</td><td>7</td></tr>"},
      {"<tr><td>one <table hidden=\"\">" + cells + "</table></td><td>7</td></tr>", "<tr><td>one</td><td>7</td></tr>"},
      // A row and a cell of the table itself.
      {"<tr class=\"key\"><td>" + table + "</td><td>0</td></tr>", ""},
      {"<tr><td>one</td><td class=\"key\">" + table + "</td><td>7</td></tr>", "<tr><td>one</td><td>7</td></tr>"},
      // In a table in a cell, whose cells are set as paragraphs.
      {"<tr><td>one " + nested + " two</td><td>7</td></tr>",
       "<tr><td>one <table><tr><td>in it</td><td>two</td></tr></table> two</td><td>7</td></tr>"},
  };
  for (const Case& c : all) {
    SCOPED_TRACE(c.with);
    const std::vector<Table> without = layout(inTable(c.without));
    const size_t words = wordsOnPages;
    const size_t lines = linesOnPages;
    for (const Build build : {Build::Heap, Build::Arena, Build::Slices}) {
      const std::vector<Table> with = layout(inTable(c.with), build);
      EXPECT_EQ(textOf(without), textOf(with));
      EXPECT_EQ(words, wordsOnPages);
      EXPECT_EQ(lines, linesOnPages);
    }
  }
}

// On the heap a build without the room for it reads no CSS at all. In a lent region the CSS can have its place and the
// attributes none.
TEST_F(TableColumnsLayout, GoesByTheTagsAndSaysSoWithoutTheMemoryToReadAttributes) {
  params.viewportWidth = 300;
  css = ".hd { font-weight: bold }";
  const std::string body = headed({"a class", "", "<td>", "<span class=\"hd\">", "</span>"});
  const std::vector<Table> styled = layout(body);
  const std::vector<Table> plain = layout(headed({"none", "", "<td>", "", ""}));
  ASSERT_EQ(1u, styled.size());
  ASSERT_EQ(1u, plain.size());
  ASSERT_NE(plain[0].widths, styled[0].widths);

  int byTags = 0;
  const HostLargestFreeBlock heap(TableColumnReader::stateBytes());
  for (arenaBytes = 48 * 1024; arenaBytes >= 16 * 1024; arenaBytes -= 1024) {
    const std::vector<Table> tables = layout(body, Build::Arena);
    ASSERT_EQ(1u, tables.size()) << arenaBytes;
    ASSERT_FALSE(tables[0].bold.empty()) << arenaBytes;  // the CSS was read
    if (!degraded) {
      EXPECT_EQ(styled[0].widths, tables[0].widths) << arenaBytes;
    } else if (tables[0].widths == plain[0].widths) {
      ++byTags;
    }
  }
  EXPECT_GT(byTags, 0);
}

// The book's CSS is asked while the memory is held, and below 24 KB of free heap it skips its rules.
TEST_F(TableColumnsLayout, LeavesTheStylesheetTheMemoryItNeeds) {
  params.viewportWidth = 300;
  css = ".hd { font-weight: bold }";
  const std::string body = headed({"a class", "", "<td>", "<span class=\"hd\">", "</span>"});
  const std::vector<Table> styled = layout(body);
  ASSERT_EQ(1u, styled.size());

  int byCss = 0;
  int byTags = 0;
  for (size_t free = 16 * 1024; free <= 48 * 1024; free += 1024) {
    const HostFreeHeap heap(free);
    const std::vector<Table> tables = layout(body);
    ASSERT_EQ(1u, tables.size()) << free;
    if (tables[0].widths == styled[0].widths) {
      ++byCss;
      EXPECT_GT(free, TableColumnReader::stateBytes(true) + 24 * 1024);
      EXPECT_FALSE(degraded) << free;
    } else {
      ++byTags;
      EXPECT_TRUE(degraded) << free;
    }
  }
  EXPECT_GT(byCss, 0);
  EXPECT_GT(byTags, 0);
}

// The mark costs a second layout of the chapter: only a table that the CSS makes a difference to is worth it.
TEST_F(TableColumnsLayout, GoesByTheTagsAndSaysNothingWhereTheyTellAll) {
  params.viewportWidth = 300;
  css =
      ".hd, b, strong, h4 { font-weight: bold } .cell { font-weight: bold } .thin { font-weight: normal } "
      ".room { padding: 0 } .key { display: none } .glass { color: transparent }";
  struct Kind {
    BoldBy by;
    bool told;
  };
  for (const Kind& kind :
       {Kind{{"no bold", "", "<td>", "", ""}, true}, Kind{{"b", "", "<td>", "<b>", "</b>"}, true},
        Kind{{"a heading", "", "<td>", "<h4>", "</h4>"}, true},
        Kind{{"another property", "", "<td>", "<span class=\"room\">", "</span>"}, true},
        Kind{{"a light span", "", "<td>", "<span class=\"thin\">", "</span>"}, true},
        Kind{{"a heading cell", "", "<th>", "", ""}, true}, Kind{{"a cell", "", "<td class=\"cell\">", "", ""}, false},
        Kind{{"a class", "", "<td>", "<span class=\"hd\">", "</span>"}, false},
        Kind{{"a paragraph", "", "<td>", "<p class=\"hd\">", "</p>"}, false},
        Kind{{"a style", "", "<td>", "<i style=\"font-weight: bold\">", "</i>"}, false},
        Kind{{"a hidden key", "", "<td>", "<i class=\"key\">0000000</i>", ""}, false},
        Kind{{"clear text", "", "<td>", "<i class=\"glass\">0000000</i>", ""}, false}}) {
    SCOPED_TRACE(kind.by.name);
    const std::string body = headed(kind.by);
    const std::vector<Table> styled = layout(body);
    ASSERT_EQ(1u, styled.size());
    const HostFreeHeap heap(26 * 1024);
    const std::vector<Table> tables = layout(body);
    ASSERT_EQ(1u, tables.size());
    EXPECT_EQ(!kind.told, degraded);
    if (kind.told) {
      EXPECT_EQ(styled[0].widths, tables[0].widths);
    }
  }
}

// With the reader's Embedded Style off no CSS is read; a heading is bold by its tag, as a chapter's is.
TEST_F(TableColumnsLayout, SetsAHeadingCellInBoldWithoutTheBooksStyle) {
  params.viewportWidth = 300;
  css = "th { font-weight: normal } td { font-weight: bold }";
  params.embeddedStyle = false;
  const std::vector<Table> tables = layout(headed({"a heading cell", "", "<th>", "", ""}));
  ASSERT_EQ(1u, tables.size());
  EXPECT_EQ("Ingredients Ounces Remarks ", tables[0].bold);
  EXPECT_EQ((std::vector<std::string>{"Ingredients", "Ounces", "Remarks"}), tables[0].rows[0]);
}

TEST_F(TableColumnsLayout, SetsACellInItsOwnSlant) {
  css = ".i { font-style: italic } .n { font-style: normal }";
  const std::vector<Table> tables = layout(
      "<table><tr><td class=\"i\">one <b>two</b></td><td>three</td></tr>"
      "<tr class=\"i\"><td>four</td><td class=\"n\">five</td></tr><tr><td>six</td><td>seven</td></tr></table>");
  ASSERT_EQ(1u, tables.size());
  EXPECT_EQ("one two four ", tables[0].italic);
  EXPECT_EQ("two ", tables[0].bold);
}

// The rows of a table that is no grid, and the cells of one in a cell, are set as paragraphs.
TEST_F(TableColumnsLayout, SetsAHeadingCellInBoldWhereTheTableIsNoGrid) {
  layout("<table><tr><th rowspan=\"2\">Head</th><td>one</td></tr><tr><td>two</td></tr></table><p>After.</p>");
  EXPECT_EQ("Head ", boldOnPages);
  layout("<table><tr><td>one <table><tr><th>Inner</th><td>two</td></tr></table> three</td></tr></table><p>After.</p>");
  EXPECT_EQ("Inner ", boldOnPages);
  layout("<table><tr><th>Outer <table><tr><td>two</td></tr></table> three</th></tr></table><p>After.</p>");
  EXPECT_EQ("Outer two three ", boldOnPages);
}

// A row or a cell that is not shown takes no room, and its table's columns are measured by what is left.
TEST_F(TableColumnsLayout, GivesNoRoomToARowOrACellThatIsNotShown) {
  params.viewportWidth = 300;
  css = ".key { display: none }";
  const std::string rows =
      "<tr><td>Tea</td><td>Boiled with salt every second evening at the "
      "camp</td></tr><tr><td>Rice</td><td>16</td></tr>";
  const std::vector<Table> none = layout("<table>" + rows + "</table>");
  ASSERT_EQ(1u, none.size());
  for (const char* const hidden : {"<tr class=\"key\"><td>000000000000000</td><td>0</td></tr>",
                                   "<tr><td>Tea</td><td class=\"key\">0000000000000000</td><td>16</td></tr>"}) {
    SCOPED_TRACE(hidden);
    const std::vector<Table> tables = layout("<table>" + rows + hidden + "</table>");
    ASSERT_EQ(1u, tables.size());
    EXPECT_EQ(none[0].widths, tables[0].widths);
  }
}

// A lookup in the book's CSS takes half a millisecond on the X3, and a table is read ahead for its columns: tags like
// the ones before them, where the same rules name what they stand in, are not looked up for that again.
TEST_F(TableColumnsLayout, LooksUpEachKindOfTagOnceToMeasureItsColumns) {
  css = ".wide td { font-weight: bold } td.n { margin: 0 } .m { font-weight: bold }";
  std::string rows;
  constexpr int kRows = 40;
  for (int i = 0; i < kRows; ++i) {
    rows += i % 2 == 0 ? "<tr><td>Tea</td><td class=\"n\">5</td><td><p>six</p></td></tr>"
                       : "<tr class=\"wide\"><td>Tea</td><td class=\"n\">5</td><td><p class=\"m\">six</p></td></tr>";
  }
  const auto epub = styledBook("<table>" + rows + "</table>");
  GfxRenderer renderer;
  Section section(epub, 0, renderer);
  ASSERT_TRUE(section.createSectionFile(params, {}, /*skipEviction=*/true));
  const uint32_t lookups = epub->getCssParser()->getResolveStats().resolveCalls;  // of this build
  constexpr uint32_t kTags = 5 * kRows;
  EXPECT_LT(lookups, kTags + 40) << "the layout's own, one a tag, and a few to measure";
}

TEST_F(TableColumnsLayout, HasRoomForTheWordsOfATableSetInBold) {
  params.viewportWidth = 300;
  const std::string rows =
      "<table><tr><td>Ingredients</td><td>Ounces</td><td>Boiled with salt every second evening</td></tr></table>";
  const std::vector<Table> tag = layout("<p>a</p><b>" + rows + "</b>");
  css = ".b { font-weight: bold }";
  const std::vector<Table> around = layout("<p>a</p><div class=\"b\">" + rows + "</div>");
  const std::vector<Table> plain = layout("<p>a</p><div>" + rows + "</div>");
  ASSERT_EQ(1u, tag.size());
  ASSERT_EQ(1u, around.size());
  ASSERT_EQ(1u, plain.size());
  EXPECT_EQ("Ingredients", around[0].rows[0][0]);
  EXPECT_EQ("Ounces", around[0].rows[0][1]);
  EXPECT_NE("", around[0].bold);
  EXPECT_NE(plain[0].widths, around[0].widths);
  EXPECT_EQ(tag[0].widths, around[0].widths);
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

// A cell is laid out from a copy of its words. Without the room for it the row goes out as paragraphs, whole.
TEST_F(TableColumnsLayout, SetsARowAsParagraphsAndSaysSoWithoutTheMemoryToCopyACell) {
  const auto cellOf = [](const int words) {
    std::string text;
    for (int i = 0; i < words; ++i) text += (i == 0 ? "" : " ") + std::to_string(i % 10);
    return "<table><tr><td>" + text + "</td></tr></table>";
  };
  constexpr int kLong = 200;  // 43 B a word on the host
  ASSERT_EQ(1u, layout(cellOf(kLong), Build::Arena).size());
  EXPECT_FALSE(degraded);

  const uint32_t saved = ESP.getFreeHeap();
  ESP.setFreeHeap(11776);  // over the 10 KB a row asks for in the lent region
  const std::vector<Table> shortCell = layout(cellOf(20), Build::Arena);
  const bool shortDegraded = degraded;
  const std::vector<Table> longCell = layout(cellOf(kLong), Build::Arena);
  ESP.setFreeHeap(saved);
  EXPECT_EQ(1u, shortCell.size());
  EXPECT_FALSE(shortDegraded);
  EXPECT_TRUE(longCell.empty());
  EXPECT_TRUE(degraded) << "the reader rebuilds the chapter once";
  EXPECT_EQ(static_cast<size_t>(kLong), wordsOnPages);
}

}  // namespace
