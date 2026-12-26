// Which page lists a link that stands in a table: the one its words, or its picture, are drawn on.
//
// The links of a table used to wait until the text after it, and all went to the page where that began, 64 at most: a
// contents table over several pages had no link to tap on any of them but the last.
#include <Arduino.h>
#include <gtest/gtest.h>

#include <map>
#include <string>

#include "PlacedChapter.h"

namespace {

struct TableLinks : PlacedChapter {
  std::map<std::string, int> drawn;   // "L12" and a picture's name: the page they are on
  std::map<std::string, int> listed;  // by the link's target
  std::map<int, int> linksOfPage;
  int links = 0;
  int pageCount = 0;

  static std::string link(const int n) {
    const std::string number = std::to_string(n);
    return "<a href=\"other.xhtml#L" + number + "\">L" + number + "</a>";
  }
  static std::string words(const int count) {
    std::string out;
    for (int i = 0; i < count; ++i) out += "word ";
    return out;
  }

  void note(const TextBlock& line, const int page) {
    for (uint16_t w = 0; w < line.wordCount(); ++w) {
      const std::string text(line.wordText(w), line.wordTextLen(w));
      if (text.size() > 1 && text[0] == 'L' && text.find_first_not_of("0123456789", 1) == std::string::npos) {
        drawn.emplace(text, page);
      }
    }
  }

  void layOut(const std::string& body) {
    const std::vector<SyntheticFile> files = {{"a.png", "image/png", syntheticPngHeader(60, 40)},
                                              {"other.xhtml", "application/xhtml+xml", "<html><body/></html>"}};
    const std::string epub = syntheticBook(work, books, body, files)->getPath();
    const std::string cache = (work / ("cache" + std::to_string(books++))).string();
    int pageNumber = -1;
    EXPECT_TRUE(
        pipeline_harness::forEachPage(epub, cache, profile, [&](int, const Section&, const Page& page, GfxRenderer&) {
          ++pageNumber;
          for (const auto& note : page.footnotes) {
            const std::string href = note.href;
            const auto [at, added] = listed.emplace(href.substr(href.find('#') + 1), pageNumber);
            EXPECT_TRUE(added) << href << " is listed twice, on pages " << at->second << " and " << pageNumber;
            ++links;
            ++linksOfPage[pageNumber];
          }
          for (const auto& element : page.elements) {
            if (element->getTag() == TAG_PageLine) {
              note(*static_cast<const PageLine&>(*element).getBlock(), pageNumber);
            } else if (element->getTag() == TAG_PageImage) {
              drawn.emplace(static_cast<const PageImage&>(*element).getImageBlock().getAltText(), pageNumber);
            } else if (element->getTag() == TAG_PageTable) {
              for (const auto& row : static_cast<const PageTableFragment&>(*element).getRows()) {
                for (const auto& cell : row.cells) {
                  for (const auto& line : cell.lines) note(*line, pageNumber);
                  for (const auto& image : cell.images) drawn.emplace(image->getAltText(), pageNumber);
                }
              }
            }
          }
        }));
    pageCount = pageNumber + 1;
  }

  void expectEachWhereItIsDrawn(const int count) {
    EXPECT_EQ(count, links);
    EXPECT_EQ(static_cast<size_t>(count), drawn.size());
    for (const auto& [name, page] : drawn) {
      const auto at = listed.find(name);
      if (at == listed.end()) {
        ADD_FAILURE() << name << " is drawn on page " << page << " and listed on none";
      } else {
        EXPECT_EQ(page, at->second) << name;
      }
    }
  }
};

TEST_F(TableLinks, EachIsOnThePageOfItsRow) {
  std::string body = "<p>" + link(1000) + "</p><table>";
  for (int i = 0; i < 100; ++i) body += "<tr><td>Part</td><td>" + link(i) + "</td></tr>";
  layOut(body + "</table><p>" + link(2000) + "</p>");
  EXPECT_GT(pageCount, 3);
  expectEachWhereItIsDrawn(102);
}

// The contents of a long novel: three chapters to a row.
TEST_F(TableLinks, ContentsOfHundredsOfChaptersKeepEveryLink) {
  std::string body = "<table>";
  for (int i = 0; i < 390; i += 3) {
    body += "<tr><td>" + link(i) + "</td><td>" + link(i + 1) + "</td><td>" + link(i + 2) + "</td></tr>";
  }
  layOut(body + "</table>");
  expectEachWhereItIsDrawn(390);
}

// Nine columns are no grid: each cell is a paragraph, and a row takes several pages.
TEST_F(TableLinks, ARowSetAsParagraphsKeepsEachWithItsCell) {
  std::string body = "<table>";
  for (int row = 0; row < 4; ++row) {
    body += "<tr>";
    for (int cell = 0; cell < 9; ++cell) {
      const int n = row * 20 + cell * 2;
      body += "<td>" + words(60) + link(n) + " " + words(60) + link(n + 1) + "</td>";
    }
    body += "</tr>";
  }
  layOut(body + "</table>");
  EXPECT_GT(pageCount, 8);
  expectEachWhereItIsDrawn(72);
}

// Old books set a whole chapter in a table of one cell, with a paragraph after the other or one without an end.
TEST_F(TableLinks, ACellOverManyPagesKeepsEachWithItsWords) {
  std::string body = "<table><tr><td>";
  int n = 0;
  for (; n < 60; ++n) body += "<p>" + words(17 + n % 7) + link(n) + " " + words(9) + "</p>";
  body += "<p>";
  for (; n < 120; ++n) body += words(17 + n % 7) + link(n) + " ";
  layOut(body + "</p></td></tr></table>");
  EXPECT_GT(pageCount, 5);
  expectEachWhereItIsDrawn(120);
}

TEST_F(TableLinks, ATableInACellKeepsThemToo) {
  std::string body = "<table><tr><td>" + words(30) + link(500) + "<table>";
  for (int i = 0; i < 60; ++i) body += "<tr><td>" + words(12) + link(i) + "</td><td>x</td></tr>";
  layOut(body + "</table>" + words(30) + link(501) + "</td></tr></table><p>" + link(502) + "</p>");
  EXPECT_GT(pageCount, 3);
  expectEachWhereItIsDrawn(63);
}

// A link around a picture has no words: it goes where the picture does, for the picture is what the reader taps.
TEST_F(TableLinks, APicturesLinkIsWhereThePictureIs) {
  const auto picture = [](const std::string& name) {
    return "<a href=\"other.xhtml#" + name + "\"><img src=\"a.png\" alt=\"" + name + "\"/></a>";
  };
  for (const bool grid : {true, false}) {
    SCOPED_TRACE(grid ? "in a grid" : "in rows set as paragraphs");
    drawn.clear();
    listed.clear();
    links = 0;
    std::string body = "<table>";
    for (int row = 0; row < 30; ++row) {
      body += "<tr>";
      for (int cell = 0; cell < (grid ? 2 : 9); ++cell) {
        body +=
            "<td>" + (cell < 2 ? picture("P" + std::to_string(row) + "c" + std::to_string(cell)) : words(8)) + "</td>";
      }
      body += "</tr>";
    }
    layOut(body + "</table><p>After it.</p>");
    expectEachWhereItIsDrawn(60);
  }
}

}  // namespace
