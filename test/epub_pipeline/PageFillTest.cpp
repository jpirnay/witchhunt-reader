// Page Fill (ChapterHtmlSlimParser::fillPage): what is left at the foot of a full page goes between its lines, so that
// pages end at the same height.
//
// The geometry makes every number exact: the column is 130 px wide and every word ("aaaaNNN", 66-84 px in the stub
// renderer) fills a line of its own, so a paragraph of N words is N lines of 24 px. A gap between two lines may grow by
// an eighth of a line, 3 px.
//
// What has to hold:
//   1. A full page ends at the text area's foot, its first line where it was, the space spread evenly.
//   2. A page that would need more than 3 px per gap is left as it is, and so is a page that ends for another reason:
//      the chapter's end, a break of the book's own, a preview's page that ends where the chapter's does.
//   3. Space goes between two lines of text only. A picture, a rule, a table, a frame, and a float or a drop cap with
//      the lines beside it, each move as one piece.
//   4. Nothing else changes: over the whole corpus every page has the same elements with the same words at the same x,
//      and no element leaves the page. A build lent an arena lays out the same pages.
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <functional>
#include <memory>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

#include "BuildArena.h"
#include "Epub.h"
#include "Epub/Page.h"
#include "Epub/PagePreview.h"
#include "Epub/Section.h"
#include "GfxRenderer.h"
#include "PipelineRunner.h"
#include "SyntheticBook.h"

namespace fs = std::filesystem;

namespace {

constexpr int kLine = 24;
constexpr int kMostPerGap = 3;

struct Item {
  PageElementTag tag;
  int x = 0;
  int y = 0;
  int height = 0;
  std::string text;  // a line's words
  int foot() const { return y + height; }
};
using Items = std::vector<Item>;

Items itemsOf(const Page& page) {
  Items items;
  for (const auto& element : page.elements) {
    Item item{element->getTag(), element->xPos, element->yPos, 0, ""};
    switch (item.tag) {
      case TAG_PageLine: {
        const TextBlock& line = *static_cast<const PageLine&>(*element).getBlock();
        const RenderStyle& style = line.getRenderStyle();
        item.height = style.fontSizeMultiplier.apply(kLine) * line.maxSizePct() / 100;
        for (uint16_t w = 0; w < line.wordCount(); ++w) {
          item.text += std::string(line.wordText(w)) + "@" + std::to_string(line.wordXpos(w)) + " ";
        }
        break;
      }
      case TAG_PageImage:
        item.height = static_cast<const PageImage&>(*element).getImageBlock().getRenderedHeight();
        break;
      case TAG_PageTable:
        item.height = static_cast<const PageTableFragment&>(*element).getTotalHeight();
        break;
      case TAG_PageBox:
        item.height = static_cast<const PageBox&>(*element).getHeight();
        break;
      case TAG_PageHR:
        item.height = 1;
        break;
    }
    items.push_back(std::move(item));
  }
  return items;
}

// How far each item of `filled` is below where it is in `plain`. The two must otherwise be the same page.
std::vector<int> movedBy(const Items& plain, const Items& filled) {
  std::vector<int> moved;
  EXPECT_EQ(plain.size(), filled.size());
  for (size_t i = 0; i < std::min(plain.size(), filled.size()); ++i) {
    EXPECT_EQ(plain[i].tag, filled[i].tag) << i;
    EXPECT_EQ(plain[i].x, filled[i].x) << i;
    EXPECT_EQ(plain[i].text, filled[i].text) << i;
    if (plain[i].tag != TAG_PageBox) {
      EXPECT_EQ(plain[i].height, filled[i].height) << i;
    }
    moved.push_back(filled[i].y - plain[i].y);
  }
  return moved;
}

std::string drawn(const Items& items) {
  std::string out;
  for (const Item& item : items) {
    out += "\n  " + std::to_string(item.tag) + " x" + std::to_string(item.x) + " y" + std::to_string(item.y) + " h" +
           std::to_string(item.height) + " " + item.text;
  }
  return out;
}

int footOf(const Items& items) {
  int foot = 0;
  for (const Item& item : items) foot = std::max(foot, item.foot());
  return foot;
}

class PageFill : public testing::Test {
 protected:
  fs::path work;
  int books = 0;
  int words = 0;
  int width = 130;
  int height = 250;  // ten lines and 10 px
  bool widowOrphanControl = true;
  bool vertical = false;
  TextScale lineCompression;
  std::string css;
  std::vector<SyntheticFile> files;

  void SetUp() override {
    work = fs::temp_directory_path() / ("page_fill_" + std::to_string(getpid()) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
  }
  void TearDown() override { fs::remove_all(work); }

  Section::BuildParams params(const bool fill) const {
    Section::BuildParams p;
    p.viewportWidth = static_cast<uint16_t>(width);
    p.viewportHeight = static_cast<uint16_t>(height);
    p.lineCompression = lineCompression;
    p.embeddedStyle = true;
    p.widowOrphanControl = widowOrphanControl;
    p.pageFill = fill;
    if (vertical) {
      p.verticalText = VerticalText::On;
      std::swap(p.viewportWidth, p.viewportHeight);
    }
    return p;
  }

  std::string word() {
    const int n = words++;
    return "aaaa" + std::to_string(n / 100 % 10) + std::to_string(n / 10 % 10) + std::to_string(n % 10);
  }
  std::string text(const int lines) {
    std::string out;
    for (int i = 0; i < lines; ++i) out += (i ? " " : "") + word();
    return out;
  }
  std::string para(const int lines) { return "<p>" + text(lines) + "</p>"; }

  std::shared_ptr<Epub> book(const std::string& body) {
    std::vector<SyntheticFile> extra = files;
    extra.push_back({"style.css", "text/css", "p, h2, div, hr, table { margin: 0; text-indent: 0; }" + css});
    return syntheticBookFromDocument(
        work, books++,
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>C"
        "</title><link rel=\"stylesheet\" type=\"text/css\" href=\"style.css\"/></head><body>\n" +
            body + "\n</body></html>\n",
        extra);
  }

  std::vector<Items> pagesOf(const std::shared_ptr<Epub>& epub, const bool fill, const bool arena) {
    GfxRenderer renderer;
    Section section(epub, 0, renderer);
    std::unique_ptr<BuildArena> lent;
    if (arena) {
      lent = std::make_unique<BuildArena>(52272);
      section.setExternalBuildScratch(lent.get());
    }
    EXPECT_TRUE(section.createSectionFile(params(fill), {}, /*skipEviction=*/true));
    EXPECT_TRUE(section.loadSectionFile(params(fill)));
    std::vector<Items> pages;
    for (uint16_t n = 0; n < section.pageCount; ++n) {
      section.currentPage = n;
      const auto page = section.loadPageFromSectionFile();
      EXPECT_TRUE(page) << n;
      pages.push_back(page ? itemsOf(*page) : Items{});
    }
    return pages;
  }

  struct Layouts {
    std::vector<Items> plain, filled;
    std::vector<std::vector<int>> moved;  // per page, per element
  };
  // `body` laid out without and with Page Fill, the latter in a lent arena too.
  Layouts layout(const std::string& body) {
    const auto epub = book(body);
    Layouts out{pagesOf(epub, false, false), pagesOf(epub, true, false), {}};
    const std::vector<Items> arena = pagesOf(epub, true, true);
    EXPECT_EQ(out.plain.size(), out.filled.size());
    EXPECT_EQ(out.filled.size(), arena.size());
    for (size_t n = 0; n < std::min({out.plain.size(), out.filled.size(), arena.size()}); ++n) {
      SCOPED_TRACE("page " + std::to_string(n));
      out.moved.push_back(movedBy(out.plain[n], out.filled[n]));
      for (const int by : movedBy(out.filled[n], arena[n])) EXPECT_EQ(0, by) << "the lent build's page differs";
    }
    return out;
  }
};

}  // namespace

TEST_F(PageFill, AFullPageEndsAtTheFoot) {
  const Layouts got = layout(para(25));
  ASSERT_EQ(3u, got.moved.size());
  for (int n = 0; n < 2; ++n) {
    EXPECT_EQ(240, footOf(got.plain[n]));
    EXPECT_EQ(250, footOf(got.filled[n]));
    EXPECT_EQ((std::vector<int>{0, 1, 2, 3, 4, 5, 6, 7, 8, 10}), got.moved[n]) << "page " << n;
  }
  EXPECT_EQ((std::vector<int>{0, 0, 0, 0, 0}), got.moved[2]) << "the chapter's last page";
}

TEST_F(PageFill, SpaceGoesBetweenParagraphsAsBetweenTheirLines) {
  css = "p { margin-bottom: 7px; }";
  height = 7 * kLine + 2 * 7 + 12;  // three paragraphs, 3 + 2 + 2 lines, and the last one's margin
  const Layouts got = layout(para(3) + para(2) + para(2) + para(2));
  ASSERT_EQ(2u, got.moved.size());
  EXPECT_EQ((std::vector<int>{0, 2, 4, 6, 8, 10, 12}), got.moved[0]);
  EXPECT_EQ(height, footOf(got.filled[0]));
}

TEST_F(PageFill, APageThatWouldNeedMoreIsLeftAsItIs) {
  height = 7 * kLine + 6 * kMostPerGap;
  Layouts got = layout(para(12));
  ASSERT_EQ(2u, got.moved.size());
  EXPECT_EQ((std::vector<int>{0, 3, 6, 9, 12, 15, 18}), got.moved[0]);
  height++;
  got = layout(para(12));
  ASSERT_EQ(2u, got.moved.size());
  EXPECT_EQ((std::vector<int>{0, 0, 0, 0, 0, 0, 0}), got.moved[0]);
}

// A paragraph of three lines goes over whole from a page with room for two of them: two lines are left at the foot.
TEST_F(PageFill, APageAWidowEndedEarlyIsLeftAsItIs) {
  height = 6 * kLine + 6;
  const std::string body = para(1) + para(1) + para(1) + para(1) + para(3);
  Layouts got = layout(body);
  ASSERT_EQ(2u, got.moved.size());
  EXPECT_EQ((std::vector<int>{0, 0, 0, 0}), got.moved[0]);
  widowOrphanControl = false;
  got = layout(body);
  ASSERT_EQ(2u, got.moved.size());
  EXPECT_EQ((std::vector<int>{0, 1, 2, 3, 4, 6}), got.moved[0]);
}

TEST_F(PageFill, APageTheBookEndsIsLeftAsItIs) {
  css = ".new { page-break-before: always; }";
  const Layouts got = layout(para(10) + "<p class=\"new\">" + text(3) + "</p>");
  ASSERT_EQ(2u, got.moved.size());
  EXPECT_EQ(240, footOf(got.plain[0])) << "as full as a page can be";
  EXPECT_EQ(std::vector<int>(10, 0), got.moved[0]);
}

TEST_F(PageFill, AFloatedPictureKeepsItsPlaceBesideItsLines) {
  files.push_back({"p.png", "image/png", syntheticPngHeader(60, 60)});
  css = ".left { float: left; }";
  width = 190;  // two words a line, one beside the picture
  const Layouts got =
      layout(para(6) + "<div class=\"left\"><img src=\"p.png\" alt=\"\"/></div><p>" + text(7) + "</p>" + para(24));
  ASSERT_GE(got.moved.size(), 2u);
  const Items& plain = got.plain[0];
  const auto picture = std::find_if(plain.begin(), plain.end(), [](const Item& i) { return i.tag == TAG_PageImage; });
  ASSERT_NE(plain.end(), picture);
  ASSERT_EQ(3 * kLine, picture->y);
  EXPECT_EQ(250, footOf(got.filled[0])) << drawn(got.filled[0]);
  const int by = got.moved[0][static_cast<size_t>(picture - plain.begin())];
  int beside = 0;
  for (size_t i = 0; i < plain.size(); ++i) {
    if (plain[i].tag != TAG_PageLine || plain[i].y < picture->y || plain[i].y >= picture->foot()) continue;
    EXPECT_EQ(by, got.moved[0][i]) << plain[i].text;
    ++beside;
  }
  EXPECT_EQ(3, beside) << drawn(plain);
}

TEST_F(PageFill, ADropCapKeepsItsPlaceBesideItsLines) {
  css = ".dc { float: left; font-size: 3em; }";
  height = 12 * kLine + 11;
  const Layouts got = layout(para(4) + "<p><span class=\"dc\">I</span>" + text(6) + "</p>" + para(14));
  ASSERT_GE(got.moved.size(), 2u);
  const Items& plain = got.plain[0];
  const auto cap = std::find_if(plain.begin(), plain.end(), [](const Item& i) { return i.text.rfind("I@", 0) == 0; });
  ASSERT_NE(plain.end(), cap);
  const size_t first = static_cast<size_t>(cap - plain.begin()) + 1;  // the line it was placed with
  ASSERT_LT(first, plain.size());
  ASSERT_LT(cap->y, plain[first].y) << "its glyphs start above the line, where the order on the page decides";
  EXPECT_EQ(height, footOf(got.filled[0]));
  const int by = got.moved[0][first - 1];
  EXPECT_GT(by, 0);
  for (size_t i = first; i < plain.size() && plain[i].x > 0; ++i) EXPECT_EQ(by, got.moved[0][i]) << plain[i].text;
}

TEST_F(PageFill, AFrameGrowsWithTheLinesInIt) {
  css = ".box { border-top: 1px solid; border-bottom: 1px solid; padding: 6px 0; }";
  height = 9 * kLine + 14 + 10;
  const Layouts got = layout(para(3) + "<div class=\"box\">" + para(2) + para(2) + "</div>" + para(6));
  ASSERT_EQ(2u, got.moved.size());
  const Items& plain = got.plain[0];
  const Items& filled = got.filled[0];
  ASSERT_EQ(10u, plain.size());
  ASSERT_EQ(TAG_PageBox, plain[3].tag);
  EXPECT_EQ(height, footOf(filled));
  // No space between the text and the frame, inside or outside.
  for (const auto& page : {plain, filled}) {
    EXPECT_EQ(page[2].foot(), page[3].y) << "above it";
    EXPECT_EQ(page[3].y + 7, page[4].y) << "its first line";
    EXPECT_EQ(page[7].foot() + 7, page[3].foot()) << "its last line";
    EXPECT_EQ(page[3].foot(), page[8].y) << "below it";
  }
  EXPECT_GT(filled[3].height, plain[3].height);
}

TEST_F(PageFill, AFrameCutByThePageEndsWithItsLastLine) {
  css = ".box { border: 1px solid; padding: 6px 0; }";
  height = 8 * kLine + 7 + 9;
  const Layouts got = layout(para(2) + "<div class=\"box\">" + para(12) + "</div>");
  ASSERT_GE(got.moved.size(), 2u);
  const Items& filled = got.filled[0];
  const auto box = std::find_if(filled.begin(), filled.end(), [](const Item& i) { return i.tag == TAG_PageBox; });
  ASSERT_NE(filled.end(), box);
  EXPECT_EQ(filled.back().foot(), box->foot());
  EXPECT_EQ(height, box->foot());
}

TEST_F(PageFill, NothingIsAddedBesideARuleOrATable) {
  css = "hr { margin: 5px 0; } td { border: 1px solid; }";
  height = 9 * kLine + 80;
  const Layouts got = layout(para(3) + "<hr/>" + para(3) + "<table><tr><td>a</td><td>b</td></tr></table>" + para(12));
  ASSERT_GE(got.moved.size(), 2u);
  const Items& plain = got.plain[0];
  EXPECT_EQ(height, footOf(got.filled[0]));
  int pieces = 0;
  for (size_t i = 1; i + 1 < plain.size(); ++i) {
    if (plain[i].tag == TAG_PageLine) continue;
    EXPECT_EQ(got.moved[0][i - 1], got.moved[0][i]) << "the line above";
    EXPECT_EQ(got.moved[0][i + 1], got.moved[0][i]) << "the line below";
    ++pieces;
  }
  EXPECT_EQ(2, pieces);
}

// A line with a picture in it is as tall as the picture: no space above it, and its picture moves with it.
TEST_F(PageFill, APictureInALineMovesWithIt) {
  files.push_back({"p.png", "image/png", syntheticPngHeader(20, 40)});
  const Layouts got =
      layout(para(3) + "<p>" + word() + " <img src=\"p.png\" alt=\"\" style=\"width:20px;height:40px\"/> " + text(5) +
             "</p>" + para(12));
  ASSERT_GE(got.moved.size(), 2u);
  const Items& plain = got.plain[0];
  const auto picture = std::find_if(plain.begin(), plain.end(), [](const Item& i) { return i.tag == TAG_PageImage; });
  ASSERT_NE(plain.end(), picture);
  const size_t at = static_cast<size_t>(picture - plain.begin());
  ASSERT_GT(at, 0u);
  EXPECT_EQ(got.moved[0][at - 1], got.moved[0][at]);
  EXPECT_EQ(250, footOf(got.filled[0])) << drawn(got.filled[0]);
}

TEST_F(PageFill, AVerticalPageIsLeftAsItIs) {
  vertical = true;
  const Layouts got = layout(para(40));
  ASSERT_GE(got.moved.size(), 2u);
  for (const auto& page : got.moved) EXPECT_EQ(std::vector<int>(page.size(), 0), page);
}

// The Layout panel's one page: full, it is filled as the chapter's own page is; ended where the chapter's next page
// begins (PagePreview::breakAt), its foot is not where the text ends.
TEST_F(PageFill, APreviewsPageIsFilledAsTheChaptersIs) {
  const auto epub = book(para(25));
  const std::vector<Items> plain = pagesOf(epub, false, false);
  const std::vector<Items> filled = pagesOf(epub, true, false);
  GfxRenderer renderer;
  const auto preview = [&](PagePreview place) {
    Section section(epub, 0, renderer);
    section.setPagePreview(&place);
    EXPECT_TRUE(section.createSectionFile(params(true), {}, /*skipEviction=*/false));
    const auto page = section.loadPageFromSectionFile();
    EXPECT_TRUE(page);
    return page ? itemsOf(*page) : Items{};
  };
  const Items full = preview(PagePreview{});
  for (const int by : movedBy(filled[0], full)) EXPECT_EQ(0, by);

  PagePreview cut;
  cut.breakAt = 7 * 7;  // the eighth word: each is seven characters, and a space counts for nothing
  const Items ended = preview(cut);
  ASSERT_EQ(7u, ended.size());
  for (size_t i = 0; i < ended.size(); ++i) EXPECT_EQ(plain[0][i].y, ended[i].y);
}

// Under a tight line spacing the page fills by the lines' advance, as it is broken by it.
TEST_F(PageFill, ATightLineSpacingIsFilledByItsAdvance) {
  lineCompression = TextScale::percent(75);  // 18 px a line, and a gap may grow by 3 px
  height = 10 * 18 + 9;
  const Layouts got = layout(para(25));
  ASSERT_EQ(3u, got.moved.size());
  EXPECT_EQ((std::vector<int>{0, 1, 2, 3, 4, 5, 6, 7, 8, 9}), got.moved[0]);
}

namespace {

struct Book {
  std::string path;
};
// In the test's name, which must not be the path of whoever runs it.
void PrintTo(const Book& book, std::ostream* const os) { *os << fs::path(book.path).stem().string(); }

std::vector<Book> corpus() {
  std::vector<Book> paths;
  for (const auto& entry : fs::directory_iterator(CORPUS_DIR)) {
    if (entry.path().extension() == ".epub") paths.push_back({entry.path().string()});
  }
  std::sort(paths.begin(), paths.end(), [](const Book& a, const Book& b) { return a.path < b.path; });
  return paths;
}

class PageFillCorpus : public testing::TestWithParam<Book> {
 protected:
  fs::path work;
  void SetUp() override {
    work = fs::temp_directory_path() /
           ("page_fill_corpus_" + std::to_string(getpid()) + "_" + fs::path(GetParam().path).stem().string());
    fs::remove_all(work);
  }
  void TearDown() override { fs::remove_all(work); }

  std::string dump(const char* name, const pipeline_harness::Profile& profile,
                   const pipeline_harness::PageStatFn& visit = {}) {
    std::ostringstream out;
    EXPECT_TRUE(pipeline_harness::runAndDump(GetParam().path, (work / name).string(), profile, out, {}, {}, visit))
        << name;
    return out.str();
  }
};

}  // namespace

// A small page, which gives the corpus as many full pages in as many shapes as it can.
TEST_P(PageFillCorpus, OnlyTheLinesDistancesChange) {
  for (const bool widows : {true, false}) {
    SCOPED_TRACE(widows ? "with widow control" : "without widow control");
    pipeline_harness::Profile profile;
    profile.viewportWidth = 300;
    profile.viewportHeight = 397;
    profile.widowOrphanControl = widows;
    std::vector<Items> plain, filled;
    const auto into = [](std::vector<Items>& pages) {
      return [&pages](int, uint16_t, const Page& page) { pages.push_back(itemsOf(page)); };
    };
    const std::string off = dump(widows ? "off" : "off2", profile, into(plain));
    profile.pageFill = true;
    const std::string on = dump(widows ? "on" : "on2", profile, into(filled));
    profile.lentArenaBytes = 52272;
    EXPECT_EQ(on, dump(widows ? "lent" : "lent2", profile)) << "the lent build's pages differ";

    // Everything but where a line, a picture or a table stands, and how high a frame is.
    const auto withoutHeights = [](const std::string& dumped) {
      static const std::regex tops(" y=-?[0-9]+"), frames("( BOX.*) h=[0-9]+");
      return std::regex_replace(std::regex_replace(dumped, tops, ""), frames, "$1");
    };
    EXPECT_EQ(withoutHeights(off), withoutHeights(on));
    ASSERT_EQ(plain.size(), filled.size());
    for (size_t n = 0; n < plain.size(); ++n) {
      const std::vector<int> moved = movedBy(plain[n], filled[n]);
      EXPECT_TRUE(std::is_sorted(moved.begin(), moved.end())) << "page " << n << ": something changed its order";
      EXPECT_TRUE(moved.empty() || moved.front() == 0) << "page " << n << ": its top moved";
      // What reached past the foot before (a picture cut by it, a tall glyph) may; nothing else.
      const int foot = std::max<int>(profile.viewportHeight, footOf(plain[n]));
      EXPECT_LE(footOf(filled[n]), foot) << "page " << n;
    }
  }
}

INSTANTIATE_TEST_SUITE_P(Books, PageFillCorpus, testing::ValuesIn(corpus()), [](const auto& info) {
  std::string name = fs::path(info.param.path).stem().string();
  std::replace_if(name.begin(), name.end(), [](const unsigned char c) { return !std::isalnum(c); }, '_');
  return name;
});
