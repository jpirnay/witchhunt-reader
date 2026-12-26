// A Markdown file opened as a book. What it shares with a plain text file is in TxtBookTest; here is what the format
// adds: headings inside a spine item, which do not start a page, and the code block an item can start in.
#include <HalStorage.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <system_error>
#include <vector>

#include "Epub.h"
#include "Epub/Page.h"
#include "Epub/Section.h"
#include "Epub/TextBook.h"
#include "GfxRenderer.h"

namespace fs = std::filesystem;

namespace {

class StringPrint final : public Print {
 public:
  size_t write(const uint8_t byte) override { return write(&byte, 1); }
  size_t write(const uint8_t* data, const size_t size) override {
    text.append(reinterpret_cast<const char*>(data), size);
    return size;
  }
  std::string text;
};

struct MdBook : testing::Test {
  fs::path work;
  std::string path;
  GfxRenderer renderer;

  void SetUp() override {
    work = fs::temp_directory_path() / ("md_book_" + std::to_string(getpid()) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work / "cache");
    path = (work / "Notes.md").generic_string();
  }
  void TearDown() override {
    std::error_code ec;  // Windows keeps a just-closed file busy for a moment; a leftover temp dir is harmless
    fs::remove_all(work, ec);
  }

  std::shared_ptr<Epub> book(const std::string& text) const {
    std::ofstream(path, std::ios::binary) << text;
    auto epub = std::make_shared<Epub>(path, (work / "cache").string());
    EXPECT_TRUE(epub->load(true, false));
    return epub;
  }
  static Section::BuildParams params() {
    Section::BuildParams p;
    p.fontId = 1;
    p.viewportWidth = 460;
    p.viewportHeight = 760;
    p.embeddedStyle = true;
    p.codeStyle = true;
    return p;
  }
  static std::string html(const Epub& epub, const int spine) {
    StringPrint out;
    EXPECT_TRUE(epub.readItemContentsToStream(epub.getSpineItem(spine).href, out, 1024));
    return out.text;
  }
};

// `count` sections of a heading and `lines` lines each, under one `#`.
std::string sections(const int count, const int lines) {
  std::string text = "# All\n\n";
  for (int i = 0; i < count; ++i) {
    text += "## Section " + std::to_string(i) + "\n\n";
    for (int line = 0; line < lines; ++line) text += "It rained on the town, and on the hills behind it.\n\n";
  }
  return text;
}

std::string anchorOf(const std::string& text, const std::string& heading) {
  return "h" + std::to_string(text.find(heading));
}

TEST(MdHref, SaysItsRangeAndWhatItStartsIn) {
  for (const txt_source::Range range : {txt_source::Range{0, 0, 0}, {12, 4096, 3}, {1, UINT32_MAX, 0x1FF}, {5, 6, 1}}) {
    txt_source::Range back;
    const std::string href = txt_source::hrefOf("md", range);
    ASSERT_TRUE(txt_source::parseHref(href, back)) << href;
    EXPECT_EQ(back.begin, range.begin);
    EXPECT_EQ(back.end, range.end);
    EXPECT_EQ(back.state, range.state);
  }
  txt_source::Range out;
  for (const char* href :
       {"md/", "md/1-2s.html", "md/1-2s70000.html", "md/1-2s3x.html", "md/2-1.html", "xmd/1-2.html"}) {
    EXPECT_FALSE(txt_source::parseHref(href, out)) << href;
  }
}

TEST_F(MdBook, ItsHeadingsAreItsContents) {
  const std::string text =
      "Before.\n\n# One\n\nText.\n\n## Two *b*\n\nText.\n\n#### Three\n\nText.\n\n# Four\n\nText.\n";
  const auto epub = book(text);
  EXPECT_EQ(epub->format(), BookFormat::Markdown);
  EXPECT_FALSE(epub->hasSyncPositions());
  EXPECT_EQ(epub->getTitle(), "Notes");
  EXPECT_NE(epub->getCachePath().find("/txt_"), std::string::npos) << "the folder of its cover and its old place";
  EXPECT_EQ(epub->getSpineItemsCount(), 3) << "only a # starts one";

  struct Entry {
    const char* title;
    int level;
    int spine;
    std::string anchor;
  };
  const Entry expected[] = {{"One", 1, 1, ""},
                            {"Two b", 2, 1, anchorOf(text, "## Two")},
                            {"Three", 3, 1, anchorOf(text, "#### Three")},
                            {"Four", 1, 2, ""}};
  ASSERT_EQ(epub->getTocItemsCount(), 4);
  for (int i = 0; i < 4; ++i) {
    const auto entry = epub->getTocItem(i);
    EXPECT_EQ(entry.title, expected[i].title);
    EXPECT_EQ(entry.level, expected[i].level) << entry.title;
    EXPECT_EQ(entry.spineIndex, expected[i].spine) << entry.title;
    EXPECT_EQ(entry.anchor, expected[i].anchor) << entry.title;
    if (!entry.anchor.empty()) {
      EXPECT_NE(html(*epub, entry.spineIndex).find("id=\"" + entry.anchor + "\""), std::string::npos);
    }
  }
}

TEST_F(MdBook, ItsNameIsItsTitle) {
  std::ofstream(path, std::ios::binary) << "# One\n";
  Epub epub(path, (work / "cache").string());
  ASSERT_TRUE(epub.loadForMetadata());
  EXPECT_EQ(epub.getTitle(), "Notes");
}

// In an EPUB a contents entry is a chapter, and its page starts with it (TocSharedPage).
TEST_F(MdBook, ShortSectionsShareAPage) {
  const std::string text = sections(5, 1);
  const auto epub = book(text);
  ASSERT_EQ(epub->getSpineItemsCount(), 1);
  EXPECT_FALSE(epub->tocAnchorsStartPages());
  Section section(epub, 0, renderer);
  ASSERT_TRUE(section.createSectionFile(params(), {}, /*skipEviction=*/true));
  EXPECT_EQ(section.pageCount, 1);
  EXPECT_EQ(section.getTocIndexForPage(0), 5) << "the last one begun on the page";
}

TEST_F(MdBook, EachHeadingIsFoundOnItsPage) {
  const std::string text = sections(40, 3);
  const auto epub = book(text);
  ASSERT_EQ(epub->getSpineItemsCount(), 1);
  ASSERT_EQ(epub->getTocItemsCount(), 41);
  Section section(epub, 0, renderer);
  ASSERT_TRUE(section.createSectionFile(params(), {}, /*skipEviction=*/true));
  Section loaded(epub, 0, renderer);
  ASSERT_TRUE(loaded.loadSectionFile(params()));
  EXPECT_GT(loaded.pageCount, 3);
  EXPECT_LT(loaded.pageCount, 20) << "a page a section";

  std::vector<int> starts = {0};  // of the TOC's entries, the # among them
  for (int i = 1; i <= 40; ++i) {
    const auto page = loaded.getPageForAnchor(epub->getTocItem(i).anchor);
    ASSERT_TRUE(page.has_value()) << i;
    EXPECT_GE(static_cast<int>(*page), starts.back()) << i;
    starts.push_back(*page);
  }
  EXPECT_EQ(starts.back(), loaded.pageCount - 1);
  for (int page = 0; page < loaded.pageCount; ++page) {
    const auto after = std::upper_bound(starts.begin(), starts.end(), page);
    EXPECT_EQ(loaded.getTocIndexForPage(page), static_cast<int>(after - starts.begin()) - 1) << page;
  }
}

// Its headings start no page, and name the pages they are on all the same.
TEST_F(MdBook, EachHeadingNamesItsPageWhileItIsLaidOut) {
  const auto epub = book(sections(40, 3));
  Section live(epub, 0, renderer);
  std::vector<int> named;  // each page as the slice that finished it left it
  auto step = Section::BuildStep::More;
  {
    const host_clock::Ticking tick(1);
    for (int i = 0; i < 200000 && step == Section::BuildStep::More; ++i) {
      step = live.stepSectionBuild(params(), /*budgetMs=*/1, {}, /*skipEviction=*/true);
      if (!live.hasActiveBuild()) continue;
      for (int page = static_cast<int>(named.size()); page < live.activeBuildPageCount(); ++page) {
        named.push_back(live.getTocIndexForPage(page));
      }
    }
  }
  ASSERT_EQ(step, Section::BuildStep::Done);
  ASSERT_GT(named.size(), 3u);
  Section loaded(epub, 0, renderer);
  ASSERT_TRUE(loaded.loadSectionFile(params()));
  EXPECT_LT(loaded.pageCount, 20) << "a page a section";
  for (size_t page = 0; page < named.size(); ++page) {
    EXPECT_EQ(named[page], loaded.getTocIndexForPage(static_cast<int>(page))) << page;
  }
}

// With no memory for the list of its headings the chapter is laid out all the same: they start no page in it.
TEST_F(MdBook, IsLaidOutWithoutRoomForItsHeadings) {
  const auto epub = book(sections(40, 3));
  Section whole(epub, 0, renderer);
  ASSERT_TRUE(whole.createSectionFile(params(), {}, /*skipEviction=*/true));
  const int pages = whole.pageCount;
  whole.clearCache();
  Section refused(epub, 0, renderer);
  sectionSetupFaults().refuseTocPoolHeap = true;
  const bool built = refused.createSectionFile(params(), {}, /*skipEviction=*/true);
  sectionSetupFaults() = {};
  ASSERT_TRUE(built);
  EXPECT_EQ(refused.pageCount, pages);
  EXPECT_GT(refused.getTocIndexForPage(pages - 1), refused.getTocIndexForPage(0)) << "the finished file names them";
}

// A code block too long for one item goes on in the next, which its href says.
TEST_F(MdBook, ACodeBlockGoesOnInTheNextItem) {
  std::string text = "Before.\n\n~~~~\n";
  for (int i = 0; i < 9000; ++i) text += "  int a" + std::to_string(i) + " = *b * *c;\n";
  text += "~~~~\n\nAfter *it*.\n";
  const auto epub = book(text);
  ASSERT_GE(epub->getSpineItemsCount(), 2);
  const std::string second = html(*epub, 1);
  EXPECT_NE(second.find("<body>\n<pre>  int a"), std::string::npos) << second.substr(0, 200);
  EXPECT_NE(second.find(" = *b * *c;"), std::string::npos);
  EXPECT_NE(html(*epub, epub->getSpineItemsCount() - 1).find("After <i>it</i>."), std::string::npos);
}

// With the reader's Embedded Style off too: a column's alignment is markup, no style.
TEST_F(MdBook, ATablesColumnIsAlignedAsItsMarksSay) {
  const auto epub = book("| Provisions | Ounces |\n| --- | --: |\n| Rice | 16 |\n");
  Section::BuildParams p = params();
  p.embeddedStyle = false;
  Section section(epub, 0, renderer);
  ASSERT_TRUE(section.createSectionFile(p, {}, /*skipEviction=*/true));
  ASSERT_TRUE(section.loadSectionFile(p));
  section.currentPage = 0;
  const auto page = section.loadPageFromSectionFile();
  ASSERT_TRUE(page);
  int found = 0;
  for (const auto& element : page->elements) {
    if (element->getTag() != TAG_PageTable) continue;
    for (const auto& row : static_cast<const PageTableFragment&>(*element).getRows()) {
      ASSERT_EQ(row.cells.size(), 2u);
      ASSERT_EQ(row.cells[1].lines.size(), 1u);
      EXPECT_EQ(row.cells[0].lines[0]->wordXpos(0), 0);
      EXPECT_GT(row.cells[1].lines[0]->wordXpos(0), 0) << row.cells[1].lines[0]->wordText(0);
      ++found;
    }
  }
  EXPECT_EQ(found, 2);
}

}  // namespace
