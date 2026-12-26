// What a chapter holds is on its pages. Each of these was left out once, and the chapter kept as complete:
//   1. every picture of a table cell after its first;
//   2. the name of a cell's picture that cannot be shown;
//   3. a floated picture with no text after it, and each of several in one float but the last;
//   4. a line of text whose memory was refused;
//   5. the marks around a quotation (<q>);
//   6. a picture, a rule or a drop cap under a space that leaves it no room on its page.
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include "Epub/Page.h"
#include "Epub/ParsedText.h"
#include "Epub/Section.h"
#include "Epub/blocks/ImageBlock.h"
#include "Epub/hyphenation/Hyphenator.h"
#include "GfxRenderer.h"
#include "PipelineRunner.h"
#include "SyntheticBook.h"

namespace fs = std::filesystem;

namespace {

const std::string kA = "<img src=\"a.png\" alt=\"AAA\"/>";
const std::string kB = "<img src=\"b.png\" alt=\"BBB\"/>";
const std::string kC = "<img src=\"c.png\" alt=\"CCC\"/>";

struct Placed {
  std::string name;
  int page = 0;
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
};

struct LostInChapter : testing::Test {
  fs::path work;
  int books = 0;
  pipeline_harness::Profile profile;
  std::vector<Placed> pictures;  // of the last shown(), outside tables
  std::vector<Placed> blocks;    // its tables and rules
  std::vector<Placed> frames;    // the frames around them
  std::vector<Placed> lines;     // its lines of text, each under its words; 24 px or more tall
  int pages = 0;                 // how many it has
  int emptyPages = 0;            // and how many of them with nothing on them
  bool degraded = false;         // the last shown()'s chapter waits for a build with more memory
  bool cut = false;              // and it ends before the book's does
  std::string language = "en";

  void SetUp() override {
    work = fs::temp_directory_path() / ("epub_lost_" + std::to_string(getpid()) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  static void addWords(std::string& out, const TextBlock& line) {
    for (uint16_t w = 0; w < line.wordCount(); ++w) {
      const bool first = out.empty() || out.back() == '|' || out.back() == '/' || out.back() == '}';
      if (!first && !(w > 0 && line.wordContinues(w))) out += ' ';
      out += line.wordText(w);
    }
  }

  // What the chapter shows, in the order of its pages: a line as "words/", a grid row as "one|two/", a picture as
  // "{AAA}", by its alt text.
  std::string shown(const std::string& body) {
    std::string out;
    pictures.clear();
    blocks.clear();
    frames.clear();
    lines.clear();
    emptyPages = 0;
    const std::vector<SyntheticFile> files = {
        {"a.png", "image/png", syntheticPngHeader(60, 40)}, {"b.png", "image/png", syntheticPngHeader(70, 50)},
        {"c.png", "image/png", syntheticPngHeader(80, 60)}, {"tall.png", "image/png", syntheticPngHeader(100, 300)},
        {"broken.png", "image/png", "no picture"},          {"x.svg", "image/svg+xml", "<svg/>"}};
    const std::string epub = syntheticBook(work, books, body, files, language)->getPath();
    const std::string cache = (work / ("cache" + std::to_string(books++))).string();
    int pageNumber = -1;
    EXPECT_TRUE(pipeline_harness::forEachPage(
        epub, cache, profile, [&](int, const Section& section, const Page& page, GfxRenderer&) {
          ++pageNumber;
          if (page.elements.empty()) ++emptyPages;
          degraded = section.isImageHeaderDegraded();
          cut = section.isTruncatedCache();
          for (const auto& element : page.elements) {
            if (element->getTag() == TAG_PageLine) {
              const auto& line = static_cast<const PageLine&>(*element).getBlock();
              if (line && line->wordCount() > 0) {
                std::string words;
                addWords(words, *line);
                lines.push_back({words, pageNumber, element->xPos, element->yPos, 0, 24});
                addWords(out, *line);
                out += '/';
              }
            } else if (element->getTag() == TAG_PageImage) {
              const auto& image = static_cast<const PageImage&>(*element).getImageBlock();
              out += "{" + image.getAltText() + "}";
              pictures.push_back({image.getAltText(), pageNumber, element->xPos, element->yPos, image.getWidth(),
                                  image.getRenderedHeight()});
            } else if (element->getTag() == TAG_PageHR) {
              blocks.push_back({"rule", pageNumber, 0, element->yPos, profile.viewportWidth, 1});
            } else if (element->getTag() == TAG_PageBox) {
              const auto& box = static_cast<const PageBox&>(*element);
              frames.push_back({"frame", pageNumber, element->xPos, element->yPos, box.getWidth(), box.getHeight()});
            } else if (element->getTag() == TAG_PageTable) {
              const auto& table = static_cast<const PageTableFragment&>(*element);
              blocks.push_back(
                  {"table", pageNumber, element->xPos, element->yPos, table.getTotalWidth(), table.getTotalHeight()});
              for (const auto& row : static_cast<const PageTableFragment&>(*element).getRows()) {
                for (size_t c = 0; c < row.cells.size(); ++c) {
                  if (c > 0) out += '|';
                  for (const auto& line : row.cells[c].lines) addWords(out, *line);
                  for (const auto& image : row.cells[c].images) out += "{" + image->getAltText() + "}";
                }
                out += '/';
              }
            }
          }
        }));
    pages = pageNumber + 1;
    return out;
  }

  // Everything of the last shown() stands on its page, whole, and no page is empty.
  void expectOnThePages() const {
    EXPECT_EQ(0, emptyPages);
    for (const auto* placed : {&pictures, &blocks, &lines, &frames}) {
      for (const Placed& it : *placed) {
        EXPECT_GE(it.y, 0) << it.name << " on page " << it.page;
        EXPECT_LE(it.y + it.height, profile.viewportHeight) << it.name << " on page " << it.page;
      }
    }
  }

  // No two pictures, tables or rules of a page over one another.
  void expectApart() const {
    std::vector<Placed> all = pictures;
    all.insert(all.end(), blocks.begin(), blocks.end());
    for (size_t i = 0; i < all.size(); ++i) {
      for (size_t j = i + 1; j < all.size(); ++j) {
        const Placed& a = all[i];
        const Placed& b = all[j];
        if (a.page != b.page) continue;
        const bool apart =
            a.x + a.width <= b.x || b.x + b.width <= a.x || a.y + a.height <= b.y || b.y + b.height <= a.y;
        EXPECT_TRUE(apart) << a.name << " at " << a.x << "," << a.y << " and " << b.name << " at " << b.x << "," << b.y;
      }
    }
  }
};

// ---- A cell's pictures ----

TEST_F(LostInChapter, ACellShowsAllItsPictures) {
  EXPECT_EQ("one|{AAA}{BBB}{CCC}/", shown("<table><tr><td>one</td><td>" + kA + kB + kC + "</td></tr></table>"));
  EXPECT_EQ("t1 t2 t3{AAA}{BBB}{CCC}|two/", shown("<table><tr><td><p>t1</p>" + kA + "<p>t2</p>" + kB + "<p>t3</p>" +
                                                  kC + "</td><td>two</td></tr></table>"));
}

// Its row is as tall as they are: what comes below starts below them.
TEST_F(LostInChapter, ARowIsAsTallAsTheCellsPictures) {
  int height = 0;
  const std::string epub = syntheticBook(work, 90, "<table><tr><td>one</td><td>" + kA + kB + kC + "</td></tr></table>",
                                         {{"a.png", "image/png", syntheticPngHeader(60, 40)},
                                          {"b.png", "image/png", syntheticPngHeader(70, 50)},
                                          {"c.png", "image/png", syntheticPngHeader(80, 60)}})
                               ->getPath();
  ASSERT_TRUE(pipeline_harness::forEachPage(
      epub, (work / "cache90").string(), profile, [&](int, const Section&, const Page& page, GfxRenderer&) {
        for (const auto& element : page.elements) {
          if (element->getTag() != TAG_PageTable) continue;
          height = static_cast<const PageTableFragment&>(*element).getRows().front().height;
        }
      }));
  EXPECT_EQ(40 + 50 + 60 + 2 * TABLE_CELL_PADDING, height);
}

TEST_F(LostInChapter, ARowThatIsNoGridShowsAllItsPictures) {
  EXPECT_EQ("one/{AAA}{BBB}{CCC}two/", shown("<table><tr><td rowspan=\"2\">one</td><td>" + kA + kB + kC +
                                             "</td></tr><tr><td>two</td></tr></table>"));
}

// More pictures than a page is tall: the row goes out as paragraphs, with all of them.
TEST_F(LostInChapter, ACellTallerThanThePageShowsAllItsPictures) {
  std::string cell;
  std::string expected = "one/";
  for (int i = 0; i < 40; ++i) {
    cell += "<img src=\"c.png\" alt=\"P" + std::to_string(i) + "\"/>";
    expected += "{P" + std::to_string(i) + "}";
  }
  EXPECT_EQ(expected + "last/", shown("<table><tr><td>one</td><td>" + cell + "</td></tr></table><p>last</p>"));
}

TEST_F(LostInChapter, ACellsPicturesStayWhereItsTableHoldsAnother) {
  EXPECT_EQ("out/in/{AAA}{BBB}", shown("<table><tr><td>out<table><tr><td>in" + kA + kB +
                                       "</td></tr></table></td></tr>"
                                       "</table>"));
}

// ---- The name of one that cannot be shown ----

TEST_F(LostInChapter, ACellNamesThePictureItCannotShow) {
  EXPECT_EQ("one|[Image: SVGALT]/",
            shown("<table><tr><td>one</td><td><img src=\"x.svg\" alt=\"SVGALT\"/></td></tr></table>"));
  EXPECT_EQ("one|[Image: BAD]/",
            shown("<table><tr><td>one</td><td><img src=\"broken.png\" alt=\"BAD\"/></td></tr></table>"));
  EXPECT_EQ("one|[Image: GONE]/",
            shown("<table><tr><td>one</td><td><img src=\"gone.png\" alt=\"GONE\"/></td></tr></table>"));
  EXPECT_FALSE(degraded) << "for good: the file is what it is";
}

TEST_F(LostInChapter, TheNameStandsInItsPlace) {
  EXPECT_EQ("a [Image: SVGALT] b|two/",
            shown("<table><tr><td>a<img src=\"x.svg\" alt=\"SVGALT\"/>b</td><td>two</td></tr></table>"));
  EXPECT_EQ("before [Image: SVGALT] behind{AAA}|two/",
            shown("<table><tr><td>before <img src=\"x.svg\" alt=\"SVGALT\"/> behind " + kA +
                  "</td><td>two</td></tr></table>"));
}

TEST_F(LostInChapter, SoItDoesInARowThatIsNoGrid) {
  EXPECT_EQ("one/[Image: SVGALT]/two/",
            shown("<table><tr><td rowspan=\"2\">one</td><td><img src=\"x.svg\" alt=\"SVGALT\"/></td></tr>"
                  "<tr><td>two</td></tr></table>"));
  EXPECT_EQ("out/in [Image: SVGALT]/",
            shown("<table><tr><td>out<table><tr><td>in <img src=\"x.svg\" alt=\"SVGALT\"/></td></tr></table></td></tr>"
                  "</table>"));
}

// As outside a table: the reader asked for names in place of pictures, or for neither; and a picture the book hides.
TEST_F(LostInChapter, ACellsPicturesFollowTheReadersSetting) {
  const std::string table = "<table><tr><td>one</td><td>" + kA + kB + "</td></tr></table>";
  profile.imageRendering = 1;
  EXPECT_EQ("one|[Image: AAA] [Image: BBB]/", shown(table));
  profile.imageRendering = 2;
  EXPECT_EQ("one|/", shown(table));
}

TEST_F(LostInChapter, ACellLeavesOutAPictureTheBookHides) {
  EXPECT_EQ("one|{BBB}/", shown("<table><tr><td>one</td><td><img src=\"a.png\" alt=\"AAA\" style=\"display:none\"/>" +
                                kB + "</td></tr></table>"));
}

// ---- Floated pictures ----

TEST_F(LostInChapter, AFloatedPictureAtTheChaptersEndIsShown) {
  EXPECT_EQ("Before./{AAA}", shown("<p>Before.</p><div style=\"float:right\">" + kA + "</div>"));
  ASSERT_EQ(1u, pictures.size());
  EXPECT_EQ(profile.viewportWidth - 60, pictures[0].x) << "on its side";
  EXPECT_EQ("{AAA}", shown("<div style=\"float:left\">" + kA + "</div>")) << "and in a chapter of nothing else";
}

// What does not stand beside a float comes below it, in the book's order: a table, a picture of its own line, a rule
// after one that no text stood beside.
TEST_F(LostInChapter, ABlockAfterAFloatComesBelowIt) {
  const std::string table = "<table><tr><td>one</td><td>two</td></tr></table>";
  EXPECT_EQ("Before./{AAA}one|two/", shown("<p>Before.</p><div style=\"float:right\">" + kA + "</div>" + table));
  EXPECT_EQ(1u, blocks.size());
  expectApart();
  EXPECT_EQ("Before./{AAA}{BBB}After./",
            shown("<p>Before.</p><div style=\"float:right\">" + kA + "</div><div>" + kB + "</div><p>After.</p>"));
  expectApart();
  EXPECT_EQ("Before./{AAA}After./",
            shown("<p>Before.</p><div style=\"float:right\">" + kA + "</div><hr/><p>After.</p>"));
  ASSERT_EQ(1u, blocks.size());
  EXPECT_LE(pictures.at(0).y + pictures.at(0).height, blocks[0].y);
  const std::string tall = "<div style=\"float:right\"><img src=\"tall.png\" alt=\"TALL\"/></div><p>Short.</p>";
  EXPECT_EQ("{TALL}Short./one|two/", shown(tall + table));
  EXPECT_EQ(1u, blocks.size());
  expectApart();
  EXPECT_EQ("{TALL}Short./{BBB}", shown(tall + "<div>" + kB + "</div>"));
  expectApart();
}

TEST_F(LostInChapter, EveryPictureOfAFloatIsShown) {
  EXPECT_EQ("Before./{AAA}{BBB}After./",
            shown("<p>Before.</p><div style=\"float:right\">" + kA + kB + "</div><p>After.</p>"));
  expectApart();
  EXPECT_EQ("Before./{AAA}{BBB}{CCC}", shown("<p>Before.</p><div style=\"float:right\">" + kA + kB + kC + "</div>"));
  expectApart();
}

TEST_F(LostInChapter, AFloatStartsBelowTheOneBeforeIt) {
  shown(
      "<div style=\"float:right\"><img src=\"tall.png\" alt=\"TALL\"/></div><p>Short.</p><div style=\"float:right\">" +
      kA + "</div><p>Next.</p>");
  EXPECT_EQ(2u, pictures.size());
  expectApart();
  shown(
      "<div style=\"float:right\"><img src=\"tall.png\" alt=\"TALL\"/></div><p>Short.</p><div style=\"float:right\">" +
      kA + "</div>");
  EXPECT_EQ(2u, pictures.size());
  expectApart();
}

// However many: they are placed as they come, in a float of their own, and four at a time in a paragraph's text.
TEST_F(LostInChapter, AnyNumberOfFloatsIsShown) {
  std::string inOne;
  std::string inText;
  std::string names;
  for (int i = 0; i < 60; ++i) {
    const std::string name = "N" + std::to_string(i);
    const std::string picture = "<img src=\"a.png\" alt=\"" + name + "\"/>";
    inOne += picture;
    inText += "word <span style=\"float:left\">" + picture + "</span> ";
    names += name + ",";
  }
  const auto placed = [this] {
    std::string out;
    for (const Placed& picture : pictures) out += picture.name + ",";
    return out;
  };
  shown("<p>Before.</p><div style=\"float:right\">" + inOne + "</div><p>After.</p>");
  EXPECT_EQ(names, placed());
  expectApart();
  const std::string text = shown("<p>" + inText + "end</p><p>After.</p>");
  EXPECT_EQ(names, placed());
  expectApart();
  size_t words = 0;
  for (size_t at = text.find("word"); at != std::string::npos; at = text.find("word", at + 4)) ++words;
  EXPECT_EQ(60u, words);
}

// In a float of a page's height each: every one is on a page.
TEST_F(LostInChapter, FloatsThatFillPagesAreAllShown) {
  std::string floats = "<div style=\"float:left\">";
  std::string expected;
  for (int i = 0; i < 7; ++i) {
    floats += "<img src=\"tall.png\" alt=\"T" + std::to_string(i) + "\"/>";
    expected += "{T" + std::to_string(i) + "}";
  }
  EXPECT_EQ(expected + "After./", shown(floats + "</div><p>After.</p>"));
  expectApart();
  for (const Placed& p : pictures) EXPECT_LE(p.y + p.height, profile.viewportHeight) << p.name;
}

// ---- Lines ----

// Restores "never refuse" however the test ends.
struct LinesLeft {
  explicit LinesLeft(const size_t n, const size_t refusals = SIZE_MAX) {
    textLinesLeft() = n;
    textLinesToRefuse() = refusals;
  }
  ~LinesLeft() { textLinesLeft() = textLinesToRefuse() = SIZE_MAX; }
  LinesLeft(const LinesLeft&) = delete;
  LinesLeft& operator=(const LinesLeft&) = delete;
};

std::string words(const std::string& prefix, const int count) {
  std::string out;
  for (int i = 0; i < count; ++i) out += (i == 0 ? "" : " ") + prefix + std::to_string(i);
  return out;
}

// The chapter ends before a line the heap refused, and says so: it used to go on without the line.
TEST_F(LostInChapter, ARefusedLineEndsTheChapterBeforeIt) {
  const std::string body = "<p>" + words("a", 60) + "</p><p>" + words("b", 300) + "</p><p>" + words("c", 60) + "</p>";
  profile.fontSizeNormalization = false;  // no build before this one that uses the lines up
  const std::string whole = shown(body);
  EXPECT_FALSE(cut);
  const auto lines = static_cast<size_t>(std::count(whole.begin(), whole.end(), '/'));
  ASSERT_GT(lines, 20u);
  profile.viewportHeight = 100;  // pages of a few lines: those before the refused one are kept
  for (const size_t allowed : {size_t{9}, size_t{15}, lines - 1}) {
    SCOPED_TRACE("lines allowed: " + std::to_string(allowed));
    const LinesLeft guard(allowed);
    const std::string kept = shown(body);
    EXPECT_TRUE(cut);
    ASSERT_FALSE(kept.empty());
    EXPECT_EQ(whole.substr(0, kept.size()), kept) << "no line is missing before the end";
  }
}

// Refused once, a grid row is set as paragraphs, which ask again.
TEST_F(LostInChapter, ARefusedLineOfACellLosesNothing) {
  const std::string body = "<table><tr><td>one</td><td>" + words("w", 60) + "</td></tr></table>";
  profile.fontSizeNormalization = false;  // no build before this one that uses the lines up
  const std::string grid = shown(body);
  ASSERT_NE(std::string::npos, grid.find('|'));
  const LinesLeft guard(3, 1);
  std::string text = shown(body);
  EXPECT_EQ(SIZE_MAX, textLinesLeft()) << "none was refused";
  EXPECT_FALSE(cut);
  EXPECT_EQ(std::string::npos, text.find('|')) << text;
  for (char& c : text) {
    if (c == '/') c = ' ';
  }
  EXPECT_EQ("one " + words("w", 60) + " ", text);
}

// ---- Long words ----

// A paragraph of words as long as the parser lets one be: laid out a few kilobytes at a time, not 96 words (19 KB).
TEST_F(LostInChapter, AParagraphOfVeryLongWordsIsLaidOutInParts) {
  std::string body;
  std::string expected;
  for (int i = 0; i < 300; ++i) {
    const std::string number = std::to_string(1000 + i);
    std::string word = "http:";
    while (word.size() < 180) word += "x" + number;
    body += (i == 0 ? "" : " ") + word;
    expected += word;
  }
  const auto letters = [](std::string text) {
    text.erase(std::remove_if(text.begin(), text.end(), [](const char c) { return c == ' ' || c == '/' || c == '-'; }),
               text.end());
    return text;
  };
  GfxRenderer::longestReadyText = 0;
  EXPECT_EQ(expected, letters(shown("<p>" + body + "</p>"))) << "all of it is there";
  EXPECT_GT(GfxRenderer::longestReadyText, 1000u);
  EXPECT_LE(GfxRenderer::longestReadyText, 5000u) << "the text of one pass, in one block of memory";
  GfxRenderer::longestReadyText = 0;
  EXPECT_EQ(expected + "last",
            letters(shown("<table><tr><td rowspan=\"2\">" + body + "</td></tr><tr><td>last</td></tr></table>")))
      << "and in a table's cell";
  EXPECT_LE(GfxRenderer::longestReadyText, 5000u);
}

// ---- What a space leaves no room for ----

// A title page that sets its title half a page down has no such half page on a small screen: the space gives way, and
// what stands under it is on the page. It was on the next one after an empty page, or below the edge.
TEST_F(LostInChapter, ASpaceTallerThanThePageHidesNothing) {
  std::string blankLines;
  for (int i = 0; i < 60; ++i) blankLines += "<br/>";
  for (const std::string space : {"margin-top: 1200px", "padding-top: 1200px", "margin-top: 740px"}) {
    SCOPED_TRACE(space);
    const auto under = [&space](const std::string& what) { return "<div style=\"" + space + "\">" + what + "</div>"; };
    EXPECT_EQ("TITLE/after/", shown("<h2 style=\"" + space + "\">TITLE</h2><p>after</p>"));
    expectOnThePages();
    EXPECT_EQ(1, pages);
    EXPECT_EQ("{AAA}after/", shown(under(kA) + "<p>after</p>"));
    expectOnThePages();
    EXPECT_EQ(1, pages);
    EXPECT_EQ("after/", shown(under("<hr/>") + "<p>after</p>"));
    expectOnThePages();
    EXPECT_EQ(1, blocks.size());
    EXPECT_EQ(1, pages);
    EXPECT_EQ("one|two/after/", shown(under("<table><tr><td>one</td><td>two</td></tr></table>") + "<p>after</p>"));
    EXPECT_EQ(0, emptyPages);
    ASSERT_EQ(1, blocks.size());
    EXPECT_EQ(0, blocks[0].page);
    EXPECT_EQ("{AAA}beside it/after/",
              shown(under("<div style=\"float: left\">" + kA + "</div><p>beside it</p>") + "<p>after</p>"));
    expectOnThePages();
    EXPECT_EQ(1, pages);
  }
  EXPECT_EQ("TITLE/after/", shown("<p>" + blankLines + "TITLE</p><p>after</p>"));
  expectOnThePages();
  EXPECT_EQ(1, pages);
}

// Its frame too, and the rule a book draws as an empty element's border.
TEST_F(LostInChapter, ASpaceTallerThanThePageHidesNoFrame) {
  EXPECT_EQ("TITLE/after/",
            shown("<h2 style=\"margin-top: 1200px; border: 1px solid; padding: 8px\">TITLE</h2><p>after</p>"));
  expectOnThePages();
  EXPECT_EQ(1, pages);
  ASSERT_EQ(1, frames.size());
  EXPECT_EQ(0, frames[0].y);
  EXPECT_EQ("after/", shown("<div style=\"margin-top: 1200px; border-top: 2px solid\"></div><p>after</p>"));
  expectOnThePages();
  EXPECT_EQ(1, pages);
  EXPECT_EQ(1, frames.size());
}

// A picture almost as tall as the page is shown whole, not cut by as much as the space above it.
TEST_F(LostInChapter, ATallPictureUnderASpaceIsWhole) {
  shown("<div style=\"margin-top: 500px\"><img src=\"tall.png\" alt=\"T\"/></div><p>after</p>");
  expectOnThePages();
  ASSERT_EQ(1, pictures.size());
  EXPECT_EQ(0, pictures[0].page);
}

// A space there is room for stays.
TEST_F(LostInChapter, ASpaceThatLeavesRoomStays) {
  shown("<h2 style=\"margin-top: 400px\">TITLE</h2><p>after</p>");
  ASSERT_FALSE(lines.empty());
  EXPECT_EQ(400, lines[0].y);
  shown("<div style=\"margin-top: 400px\">" + kA + "</div><p>after</p>");
  ASSERT_EQ(1, pictures.size());
  EXPECT_EQ(400, pictures[0].y);
}

// A floated picture and a drop cap are placed before the space above their paragraph is. Wherever on the page the
// paragraph comes: the picture is whole, and both stand on the page of the first line beside them.
TEST_F(LostInChapter, WhatStandsBesideTheFirstLineStaysWithIt) {
  const std::string beside =
      "some words that go on beside it for more than one line, and then for a few more below it, "
      "until the paragraph has come to its end";
  std::string before;
  for (int i = 0; i < 34; ++i, before += "<p>line</p>") {
    if (i < 22) continue;  // a page holds 31
    SCOPED_TRACE(i);
    shown(before + "<div style=\"float: left\">" + kA + "</div><p style=\"margin-top: 50px\">" + beside + "</p>");
    expectOnThePages();
    ASSERT_EQ(1, pictures.size());
    const auto first = std::find_if(lines.begin(), lines.end(),
                                    [](const Placed& line) { return line.name.rfind("some words", 0) == 0; });
    ASSERT_NE(lines.end(), first);
    EXPECT_EQ(first->page, pictures[0].page);
    EXPECT_EQ(first->y, pictures[0].y);

    shown(before +
          "<p style=\"margin-top: 50px\"><span style=\"float: left; font-size: 3em; line-height: 1\">S</span>" +
          beside.substr(1) + "</p>");
    EXPECT_EQ(0, emptyPages);
    const auto cap = std::find_if(lines.begin(), lines.end(), [](const Placed& line) { return line.name == "S"; });
    ASSERT_NE(lines.end(), cap);
    ASSERT_NE(lines.end(), cap + 1);
    EXPECT_EQ((cap + 1)->page, cap->page) << (cap + 1)->name;
  }
}

// ---- Quotations ----

TEST_F(LostInChapter, AQuotationHasItsMarks) {
  EXPECT_EQ("He said \u201Cone two\u201D, twice./", shown("<p>He said <q>one two</q>, twice.</p>"));
  EXPECT_EQ("\u201Cone\u201D|two/", shown("<table><tr><td><q>one</q></td><td>two</td></tr></table>"));
  EXPECT_EQ("\u201Cone\u201D/", shown("<p><q> one </q></p>")) << "at the words, not at the spaces inside";
  EXPECT_EQ("a\u201Cone\u201Db/", shown("<p>a<q>one</q>b</p>"));
  EXPECT_EQ("\u201Cone two\u201D/", shown("<p><q><em>one</em> <b>two</b></q></p>"));
}

TEST_F(LostInChapter, AQuotationInAnotherHasTheInnerMarks) {
  EXPECT_EQ("\u201Cone \u2018two\u2019 three\u201D/", shown("<p><q>one <q>two</q> three</q></p>"));
  EXPECT_EQ("\u201C\u2018two\u2019\u201D/", shown("<p><q><q>two</q></q></p>"));
  EXPECT_EQ("\u201C\u2018\u201Cone\u201D\u2019\u201D/", shown("<p><q><q><q>one</q></q></q></p>"));
}

// Many books write the marks themselves, against a reader that sets none.
TEST_F(LostInChapter, AQuotationWithMarksOfItsOwnKeepsThem) {
  EXPECT_EQ("\u201Cone\u201D/", shown("<p><q>\u201Cone\u201D</q></p>"));
  EXPECT_EQ("\u201Cone\u201D/", shown("<p>\u201C<q>one</q>\u201D</p>"));
  EXPECT_EQ("\"one\"/", shown("<p><q>\"one\"</q></p>"));
  EXPECT_EQ("\u00ABone\u00BB two/", shown("<p><q>\u00ABone\u00BB</q> two</p>"));
  EXPECT_EQ("\u201C\u2019Tis so\u201D/", shown("<p><q>\u2019Tis so</q></p>")) << "an apostrophe is none";
  EXPECT_EQ("\u201Cone \u201Ctwo\u201D\u201D/", shown("<p><q>one <q>\u201Ctwo\u201D</q></q></p>"));
}

TEST_F(LostInChapter, AnEmptyQuotationHasNoMarks) {
  EXPECT_EQ("one two/", shown("<p>one <q></q>two</p>"));
  EXPECT_EQ("one two/", shown("<p>one <q> </q>two</p>"));
}

TEST_F(LostInChapter, AQuotationHasTheMarksOfTheBooksLanguage) {
  const std::string body = "<p><q>one <q>two</q></q></p>";
  language = "de";
  EXPECT_EQ("\u201Eone \u201Atwo\u2018\u201C/", shown(body));
  language = "fr";
  EXPECT_EQ("\u00AB one \u00BB/", shown("<p><q>one</q></p>")) << "with the space it has inside them";
  language = "pl-PL";
  EXPECT_EQ("\u201Eone \u00ABtwo\u00BB\u201D/", shown(body));
  language = "sv";
  EXPECT_EQ("\u201Done \u2019two\u2019\u201D/", shown(body));
  language = "ger";
  EXPECT_EQ("\u201Eone \u201Atwo\u2018\u201C/", shown(body)) << "the older code some books carry";
  language = "zh-TW";
  EXPECT_EQ("\u300C\u4E00\u300D/", shown("<p><q>\u4E00</q></p>"));
  language = "zh-CN";
  EXPECT_EQ("\u201C\u4E00\u201D/", shown("<p><q>\u4E00</q></p>"));
  language = "ja";
  // Two CJK characters have no gap and are not marked as joined: as the same text with its marks written out.
  EXPECT_EQ(shown("<p>\u300C\u4E00\u300E\u4E8C\u300F\u300D</p>"), shown("<p><q>\u4E00<q>\u4E8C</q></q></p>"));
}

// A space inside the element stays between the mark and the word after it.
TEST_F(LostInChapter, AQuotationKeepsTheSpacesAroundIt) {
  EXPECT_EQ("\u201Cone\u201D two/", shown("<p><q>one </q>two</p>"));
  EXPECT_EQ("one \u201Ctwo\u201D/", shown("<p>one<q> two</q></p>"));
  EXPECT_EQ("\u201Cone\u201D\u201Ctwo\u201D/", shown("<p><q>one</q><q>two</q></p>"));
}

// Paragraphs inside a quotation: the marks stand at its first and its last word.
TEST_F(LostInChapter, AQuotationOverParagraphsIsMarkedAtItsEnds) {
  EXPECT_EQ("\u201Cone/two\u201D/three/", shown("<div><q><p>one</p><p>two</p></q></div><p>three</p>"));
}

// ---- Bionic Reading ----

// The words of a table's cells have their bold starts, as every other word of the page.
TEST_F(LostInChapter, BionicReadingReachesTheCells) {
  profile.bionicReadingEnabled = true;
  const std::string epub =
      syntheticBook(work, 91, "<p>reading</p><table><tr><td>reading</td><td>two</td></tr></table>")->getPath();
  std::vector<std::string> bold;
  ASSERT_TRUE(pipeline_harness::forEachPage(
      epub, (work / "cache91").string(), profile, [&](int, const Section&, const Page& page, GfxRenderer&) {
        const auto take = [&](const TextBlock& line) {
          for (uint16_t w = 0; w < line.wordCount(); ++w) {
            if ((line.wordStyle(w) & EpdFontFamily::BOLD) != 0) bold.emplace_back(line.wordText(w));
          }
        };
        for (const auto& element : page.elements) {
          if (element->getTag() == TAG_PageLine) take(*static_cast<const PageLine&>(*element).getBlock());
          if (element->getTag() != TAG_PageTable) continue;
          for (const auto& row : static_cast<const PageTableFragment&>(*element).getRows()) {
            for (const auto& cell : row.cells) {
              for (const auto& line : cell.lines) take(*line);
            }
          }
        }
      }));
  EXPECT_EQ((std::vector<std::string>{"read", "read"}), bold);
}

}  // namespace
