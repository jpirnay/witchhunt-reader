// Which page lists a link that stands in a table: the one its words, or its picture, are drawn on. And where the reader
// takes a tap on it (visitPageLinkBoxes): where they are drawn.
//
// The links of a table used to wait until the text after it, and all went to the page where that began, 64 at most: a
// contents table over several pages had no link to tap on any of them but the last.
#include <Arduino.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "PlacedChapter.h"
#include "src/activities/reader/PageLinkBoxes.h"

namespace {

struct TableLinks : PlacedChapter {
  std::map<std::string, int> drawn;   // "L12" and a picture's name: the page they are on
  std::map<std::string, int> listed;  // by the link's target
  std::map<int, int> linksOfPage;
  int links = 0;
  int pageCount = 0;
  int taps = 0;       // the boxes found for them
  int lineCount = 0;  // the most a cell has
  struct Box {
    int left, top, right, bottom;
  };
  static inline std::vector<Box> frames;  // of the pictures of a page, each drawn as a bare frame: their files are cut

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

  // Each link of the page has its box where the page draws it.
  void expectTapsWhereDrawn(const Page& page, GfxRenderer& renderer, const int pageNumber) {
    constexpr int kLeft = 7;
    constexpr int kTop = 11;
    std::vector<GfxRenderer::TextDraw> draws;
    frames.clear();
    renderer.textDraws = &draws;
    GfxRenderer::onFrame = [](const int x, const int y, const int w, const int h) {
      frames.push_back({x, y, x + w, y + h});
    };
    page.render(renderer, profile.fontId, kLeft, kTop);
    GfxRenderer::onFrame = nullptr;
    renderer.textDraws = nullptr;

    std::map<size_t, Box> boxes;
    visitPageLinkBoxes(
        renderer, page, page.footnotes, profile.fontId, kLeft, kTop,
        [](void* ctx, const int left, const int top, const int right, const int bottom, const size_t link) {
          const bool added =
              static_cast<std::map<size_t, Box>*>(ctx)->emplace(link, Box{left, top, right, bottom}).second;
          EXPECT_TRUE(added) << "link " << link << " has two boxes";
        },
        &boxes);
    taps += static_cast<int>(boxes.size());
    for (const auto& [link, box] : boxes) {
      const std::string href = page.footnotes[link].href;
      const std::string name = href.substr(href.find('#') + 1);
      SCOPED_TRACE(name + " on page " + std::to_string(pageNumber));
      if (name[0] == 'P') {
        const bool drawnThere = std::any_of(frames.begin(), frames.end(), [&box = box](const Box& f) {
          return f.left == box.left && f.top == box.top && f.right == box.right && f.bottom == box.bottom;
        });
        EXPECT_TRUE(drawnThere) << box.left << "," << box.top;
        continue;
      }
      const bool drawnThere = std::any_of(draws.begin(), draws.end(), [&, &box = box](const auto& draw) {
        return draw.text == name && draw.x >= box.left && draw.x < box.right && draw.y >= box.top &&
               draw.y < box.bottom;
      });
      EXPECT_TRUE(drawnThere) << box.left << "," << box.top;
    }
  }

  // Only that every link has its box: a link's words are not its name here.
  int tapsOf(const std::string& body) {
    const std::vector<SyntheticFile> files = {{"other.xhtml", "application/xhtml+xml", "<html><body/></html>"}};
    const std::string epub = syntheticBook(work, books, body, files)->getPath();
    const std::string cache = (work / ("cache" + std::to_string(books++))).string();
    int found = 0;
    EXPECT_TRUE(pipeline_harness::forEachPage(
        epub, cache, profile, [&](int, const Section&, const Page& page, GfxRenderer& renderer) {
          links += static_cast<int>(page.footnotes.size());
          for (const auto& element : page.elements) {
            if (element->getTag() != TAG_PageTable) continue;
            for (const auto& row : static_cast<const PageTableFragment&>(*element).getRows()) {
              for (const auto& cell : row.cells) lineCount = std::max(lineCount, static_cast<int>(cell.lines.size()));
            }
          }
          visitPageLinkBoxes(
              renderer, page, page.footnotes, profile.fontId, 0, 0,
              [](void* ctx, int, int, int, int, size_t) { ++*static_cast<int*>(ctx); }, &found);
        }));
    return found;
  }

  void layOut(const std::string& body) {
    const std::vector<SyntheticFile> files = {{"a.png", "image/png", syntheticPngHeader(60, 40)},
                                              {"other.xhtml", "application/xhtml+xml", "<html><body/></html>"}};
    const std::string epub = syntheticBook(work, books, body, files)->getPath();
    const std::string cache = (work / ("cache" + std::to_string(books++))).string();
    int pageNumber = -1;
    EXPECT_TRUE(pipeline_harness::forEachPage(
        epub, cache, profile, [&](int, const Section&, const Page& page, GfxRenderer& renderer) {
          ++pageNumber;
          expectTapsWhereDrawn(page, renderer, pageNumber);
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
    EXPECT_EQ(count, taps);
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

TEST_F(TableLinks, ATableOfOneColumnKeepsThemToo) {
  std::string body = "<table>";
  for (int i = 0; i < 100; ++i) body += "<tr><td>" + link(i) + "</td></tr>";
  layOut(body + "</table>");
  EXPECT_GT(pageCount, 3);
  expectEachWhereItIsDrawn(100);
}

// Its first cell stands on the right, and its links are listed as they are read.
TEST_F(TableLinks, ARightToLeftTableIsReadFromTheRight) {
  std::string body = "<table dir=\"rtl\">";
  for (int i = 0; i < 60; i += 2) body += "<tr><td>" + link(i) + "</td><td>" + link(i + 1) + "</td></tr>";
  layOut(body + "</table>");
  EXPECT_GT(pageCount, 1);
  expectEachWhereItIsDrawn(60);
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

// Text between two rows is laid out ahead of the row after it, whose links are read by then.
TEST_F(TableLinks, TextBetweenTheRowsLeavesARowItsLinks) {
  std::string body = "<table>";
  int n = 0;
  for (int row = 0; row < 60; ++row) {
    if (row % 3 == 1) body += (row % 2 == 0 ? "<p>" + link(n++) + "</p>" : link(n++));
    body += "<tr><td>" + link(n) + "</td><td>" + link(n + 1) + "</td></tr>";
    n += 2;
  }
  layOut(body + "</table>");
  EXPECT_GT(pageCount, 2);
  expectEachWhereItIsDrawn(n);
}

// Such text is a paragraph of its own outside a table, and in a cell set as paragraphs goes on with the cell's.
TEST_F(TableLinks, TextAfterAClosedBlockKeepsThemToo) {
  int n = 0;
  const auto loose = [&n] {
    n += 3;
    return "<div><p>" + words(8) + link(n - 3) + "</p>" + link(n - 2) + " " + words(20) + link(n - 1) + "</div>";
  };
  std::string body;
  for (int i = 0; i < 60; ++i) body += loose();
  body += "<table><tr>";
  for (int cell = 0; cell < 9; ++cell) body += "<td>" + loose() + "</td>";
  layOut(body + "</tr></table>" + loose());
  EXPECT_GT(pageCount, 5);
  expectEachWhereItIsDrawn(n);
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

// A column too narrow for a link's word splits it, and one link not found loses every later one of its page too.
TEST_F(TableLinks, AWordSplitOverTwoLinesIsFound) {
  for (const bool hyphenation : {true, false}) {
    SCOPED_TRACE(hyphenation ? "hyphenated" : "cut at the column's edge");
    profile.hyphenationEnabled = hyphenation;
    links = lineCount = 0;
    std::string row = "<tr>";
    for (int i = 0; i < 6; ++i) {
      row += "<td><a href=\"other.xhtml#a\">Internationalization</a></td><td>" + link(i) + "</td>";
      if (i == 2) row += "</tr><tr>";
    }
    EXPECT_EQ(12, tapsOf("<table>" + row + "</tr></table>"));
    EXPECT_EQ(12, links);
    EXPECT_GT(lineCount, 1) << "nothing was split";
  }
}

// A link around a picture has no words: it goes where the picture does, for the picture is what the reader taps.
TEST_F(TableLinks, APicturesLinkIsWhereThePictureIs) {
  const auto picture = [](const std::string& name) {
    // To a chapter of the book: a picture's link to anything else is none.
    return "<a href=\"chapter.xhtml#" + name + "\"><img src=\"a.png\" alt=\"" + name + "\"/></a>";
  };
  for (const bool grid : {true, false}) {
    SCOPED_TRACE(grid ? "in a grid" : "in rows set as paragraphs");
    drawn.clear();
    listed.clear();
    links = 0;
    taps = 0;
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
