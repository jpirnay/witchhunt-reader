// The one walk over a page's lines of text (Page::forEachTextLine), by which the dictionary, the search's outlines, a
// long press, the QR code and the sheets over the page find its words: each line where the page draws it, those in the
// cells of a table too, and whether the text before it runs on into it.
#include <gtest/gtest.h>

#include <cctype>
#include <string>
#include <vector>

#include "PlacedChapter.h"

namespace {

struct PageTextLines : PlacedChapter {
  int pageCount = 0;
  int wordCount = 0;

  static char mark(const PageTextLine::Start start) {
    switch (start) {
      case PageTextLine::Start::Follows:
        return '.';
      case PageTextLine::Start::TableRow:
        return '#';
      case PageTextLine::Start::Cell:
        return '|';
      case PageTextLine::Start::Below:
        return '_';
    }
    return '?';
  }

  // The chapter's lines, each as its start's mark and its words; every word is held against what the page draws.
  std::string linesOf(const std::string& body) {
    const std::vector<SyntheticFile> files = {{"a.png", "image/png", syntheticPngHeader(60, 40)}};
    const std::string epub = syntheticBook(work, books, body, files)->getPath();
    const std::string cache = (work / ("cache" + std::to_string(books++))).string();
    std::string out;
    pageCount = wordCount = 0;
    EXPECT_TRUE(pipeline_harness::forEachPage(
        epub, cache, profile, [&](int, const Section&, const Page& page, GfxRenderer& renderer) {
          SCOPED_TRACE("page " + std::to_string(pageCount++));
          constexpr int kLeft = 7;
          constexpr int kTop = 11;
          std::vector<GfxRenderer::TextDraw> draws;
          renderer.textDraws = &draws;
          page.render(renderer, profile.fontId, kLeft, kTop);
          renderer.textDraws = nullptr;

          size_t next = 0;
          page.forEachTextLine(renderer, profile.fontId, kLeft, kTop, [&](const PageTextLine& line) {
            out += mark(line.start);
            for (uint16_t i = 0; i < line.block.wordCount(); ++i, ++next) {
              const std::string word(line.block.wordText(i), line.block.wordTextLen(i));
              if (i > 0) out += ' ';
              out += word;
              ASSERT_LT(next, draws.size()) << word;
              EXPECT_EQ(draws[next].text, word);
              const TextBlock::WordBox box = line.block.wordBox(renderer, i, profile.fontId, line.x, line.y);
              EXPECT_EQ(draws[next].x, box.x) << word;
              EXPECT_EQ(draws[next].y, box.y) << word;
            }
          });
          EXPECT_EQ(next, draws.size()) << "words the walk does not come to";
          wordCount += static_cast<int>(next);
        }));
    return out;
  }
};

TEST_F(PageTextLines, ATablesCellsAreReadOneAfterTheOther) {
  EXPECT_EQ(".Before#a1|b1|c1#a2|b2|c2_After",
            linesOf("<p>Before</p><table><tr><th>a1</th><th>b1</th><th>c1</th></tr>"
                    "<tr><td>a2</td><td>b2</td><td>c2</td></tr></table><p>After</p>"));
}

TEST_F(PageTextLines, ACellsNextLineFollows) {
  std::string words;
  for (int i = 0; i < 30; ++i) words += "word ";
  const std::string lines = linesOf("<table><tr><td>" + words + "</td><td>" + words + words +
                                    "</td></tr><tr><td>c</td><td></td></tr></table>");
  std::string marks;
  for (const char c : lines) {
    if (c != ' ' && !std::isalpha(static_cast<unsigned char>(c))) marks += c;
  }
  const size_t second = marks.find('|');
  ASSERT_NE(second, std::string::npos) << marks;
  EXPECT_GT(second, 1u) << "the first cell is one line";
  EXPECT_EQ("#" + std::string(second - 1, '.') + "|" + std::string(marks.size() - second - 2, '.') + "#", marks);
}

// A row's first text may be in its second cell, and a cell may hold a picture alone.
TEST_F(PageTextLines, CellsWithoutTextArePassed) {
  EXPECT_EQ("#a#b|c#d_After", linesOf("<table><tr><td></td><td>a</td></tr>"
                                      "<tr><td>b</td><td><img src=\"a.png\" alt=\"A\"/></td><td>c</td></tr>"
                                      "<tr><td></td></tr><tr><td></td><td></td><td>d</td></tr></table><p>After</p>"));
}

TEST_F(PageTextLines, ARightToLeftTablesRowsStartOnTheRight) {
  EXPECT_EQ("#a|b#c|d",
            linesOf("<table dir=\"rtl\"><tr><td>a</td><td>b</td></tr><tr><td>c</td><td>d</td></tr></table>"));
}

TEST_F(PageTextLines, EveryWordOfALongTableIsWhereItIsDrawn) {
  std::string body = "<p>Before it.</p><table>";
  for (int row = 0; row < 60; ++row) {
    body += "<tr>";
    for (int cell = 0; cell < 3; ++cell) {
      body += "<td>";
      for (int word = 0; word < 2 + (row + cell) % 9; ++word) body += "word" + std::to_string(word) + " ";
      body += "</td>";
    }
    body += "</tr>";
  }
  linesOf(body + "</table><h2>After it</h2><p>and more.</p>");
  EXPECT_GT(pageCount, 3);
  EXPECT_GT(wordCount, 900);
}

}  // namespace
