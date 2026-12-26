// A chapter whose build ran out of memory is kept with the pages it got, and says so. That file used to be served at
// every later open, with memory to spare or not, so the end of the chapter stayed missing for good. It is built once
// more per session now (ChapterRebuilds), beside the file that is there: only a build that got further takes its place
// (Section::rebuildBesideCut). A chapter cut off by a fault of its own (broken markup) is left as it is: it would end
// at the same place every time.
#include <Arduino.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "Epub.h"
#include "Epub/Page.h"
#include "Epub/Section.h"
#include "Epub/parsers/ChapterHtmlSlimParser.h"
#include "GfxRenderer.h"
#include "SyntheticBook.h"
#include "src/BookmarkStore.h"
#include "src/StarAnchoring.h"
#include "src/activities/reader/ChapterRebuilds.h"
#include "src/activities/reader/EpubNavigationTarget.h"

namespace fs = std::filesystem;

namespace {

constexpr int kLeadParagraphs = 40;
constexpr int kTailParagraphs = 40;

Section::BuildParams pages() {
  Section::BuildParams p;
  p.fontId = 0;
  p.lineCompression = TextScale();
  p.viewportWidth = 480;
  p.viewportHeight = 96;
  p.fontSizeNormalization = false;
  p.embeddedStyle = false;
  return p;
}

std::string paragraphs(const char* tag, const int count) {
  std::string out;
  for (int i = 0; i < count; ++i) out += "<p>" + std::string(tag) + std::to_string(i) + "</p>\n";
  return out;
}

// Paragraphs over several pages, a table whose text a test can refuse its memory, and as many paragraphs again.
std::string body() {
  return paragraphs("lead", kLeadParagraphs) + "<table>\n<tr><td>cell</td><td>cell</td></tr>\n</table>\n" +
         paragraphs("tail", kTailParagraphs) + "<p>end</p>\n";
}

struct Book {
  fs::path work;
  std::shared_ptr<Epub> epub;
  GfxRenderer renderer;

  explicit Book(const std::string& tag, const std::string& chapter = body())
      : work(fs::temp_directory_path() / ("cut_chapter_rebuild_" + std::to_string(static_cast<long>(getpid()))) / tag) {
    fs::remove_all(work);
    fs::create_directories(work);
    epub = syntheticBook(work, 0, chapter);
  }
  ~Book() {
    epub.reset();
    std::error_code ignored;
    fs::remove_all(work, ignored);
  }
  Book(const Book&) = delete;
  Book& operator=(const Book&) = delete;

  std::unique_ptr<Section> section() { return std::make_unique<Section>(epub, 0, renderer); }

  // The chapter as a build leaves it that gets no memory for the table's text.
  uint16_t buildCut() {
    const auto cut = section();
    tableCellTextsLeft() = 0;
    EXPECT_TRUE(cut->createSectionFile(pages(), {}, /*skipEviction=*/true));
    tableCellTextsLeft() = SIZE_MAX;
    EXPECT_TRUE(cut->isTruncatedCache());
    EXPECT_GT(cut->pageCount, 2);
    return cut->pageCount;
  }

  // The chapter's files, by name.
  std::vector<std::string> sectionFiles() const {
    std::vector<std::string> names;
    for (const auto& entry : fs::recursive_directory_iterator(work)) {
      const std::string name = entry.path().filename().string();
      if (entry.is_regular_file() && name.find(".bin") != std::string::npos && name.rfind("0_", 0) == 0) {
        names.push_back(name);
      }
    }
    std::sort(names.begin(), names.end());
    return names;
  }
};

std::string lastWord(Section& section) {
  section.currentPage = section.pageCount - 1;
  const auto page = section.loadPageFromSectionFile();
  if (!page) return "no page";
  std::string last;
  for (const auto& el : page->elements) {
    if (el->getTag() != TAG_PageLine) continue;
    const auto& block = static_cast<const PageLine&>(*el).getBlock();
    if (block && block->valid() && block->wordCount() > 0) last = block->wordText(block->wordCount() - 1);
  }
  return last;
}

// Puts the heap back however the test ends.
struct FreeHeap {
  explicit FreeHeap(const uint32_t bytes) : before(ESP.getFreeHeap()) { ESP.setFreeHeap(bytes); }
  ~FreeHeap() { ESP.setFreeHeap(before); }
  FreeHeap(const FreeHeap&) = delete;
  FreeHeap& operator=(const FreeHeap&) = delete;
  uint32_t before;
};

}  // namespace

TEST(CutChapterRebuild, AChapterCutForWantOfMemorySaysSoWhenItIsOpenedAgain) {
  Book book("says_so");
  const uint16_t cutPages = book.buildCut();
  const auto section = book.section();
  ASSERT_TRUE(section->loadSectionFile(pages()));
  EXPECT_EQ(section->pageCount, cutPages);
  EXPECT_TRUE(section->isTruncatedCache());
  EXPECT_TRUE(section->isCutForHeap());
}

TEST(CutChapterRebuild, AWholeChapterIsNotBuiltAgain) {
  Book book("whole");
  const auto section = book.section();
  ASSERT_TRUE(section->createSectionFile(pages(), {}, /*skipEviction=*/true));
  ASSERT_TRUE(section->loadSectionFile(pages()));
  EXPECT_FALSE(section->isCutForHeap());
  ChapterRebuilds rebuilds;
  EXPECT_FALSE(rebuilds.due(*section, 0));
}

// Broken markup ends the chapter at the same place in every build.
TEST(CutChapterRebuild, AChapterCutByItsOwnMarkupIsNotBuiltAgain) {
  Book book("broken", paragraphs("lead", kLeadParagraphs) + "<p>odd</b></p>" + paragraphs("tail", kTailParagraphs));
  const auto section = book.section();
  ASSERT_TRUE(section->createSectionFile(pages(), {}, /*skipEviction=*/true));
  ASSERT_TRUE(section->isTruncatedCache()) << "the fixture must be cut off by its markup";
  ASSERT_TRUE(section->loadSectionFile(pages()));
  EXPECT_TRUE(section->isTruncatedCache());
  EXPECT_FALSE(section->isCutForHeap());
  ChapterRebuilds rebuilds;
  EXPECT_FALSE(rebuilds.due(*section, 0));
}

TEST(CutChapterRebuild, ACutChapterIsDueOncePerSession) {
  Book book("once");
  book.buildCut();
  const auto section = book.section();
  ASSERT_TRUE(section->loadSectionFile(pages()));
  ChapterRebuilds session;
  EXPECT_TRUE(session.due(*section, 5));
  EXPECT_FALSE(session.due(*section, 5));
  // Back and forth over the border of two cut chapters: one build each, not one per crossing.
  EXPECT_TRUE(session.due(*section, 6));
  EXPECT_FALSE(session.due(*section, 5));
  EXPECT_FALSE(session.due(*section, 6));
  ChapterRebuilds next;
  EXPECT_TRUE(next.due(*section, 5));
}

// A chapter this session built itself, and got no further with, has had its build.
TEST(CutChapterRebuild, AChapterBuiltThisSessionIsNotBuiltAgain) {
  Book book("built_now");
  book.buildCut();
  const auto section = book.section();
  ASSERT_TRUE(section->loadSectionFile(pages()));
  ChapterRebuilds session;
  session.note(5);
  EXPECT_FALSE(session.due(*section, 5));
}

// The list has an end; past it nothing is built again, rather than anything twice.
TEST(CutChapterRebuild, AFullListBuildsNothingTwice) {
  Book book("full");
  book.buildCut();
  const auto section = book.section();
  ASSERT_TRUE(section->loadSectionFile(pages()));
  ChapterRebuilds session;
  constexpr int kChapters = 200;
  int first = 0;
  for (int spine = 0; spine < kChapters; ++spine) first += session.due(*section, spine) ? 1 : 0;
  EXPECT_GE(first, 16);
  for (int spine = 0; spine < kChapters; ++spine) EXPECT_FALSE(session.due(*section, spine)) << spine;
}

TEST(CutChapterRebuild, ABuildThatGetsFurtherTakesTheCutOnesPlace) {
  Book book("further");
  const uint16_t cutPages = book.buildCut();
  const auto files = book.sectionFiles();
  ASSERT_EQ(files.size(), 1u);

  const auto section = book.section();
  ASSERT_TRUE(section->loadSectionFile(pages()));
  section->rebuildBesideCut();
  EXPECT_EQ(book.sectionFiles(), files) << "the cut chapter stays on the card while the new one is built";
  const bool built = section->createSectionFile(pages(), {}, /*skipEviction=*/true);
  EXPECT_TRUE(built);
  ASSERT_TRUE(section->settleRebuild(built));
  EXPECT_FALSE(section->isTruncatedCache());
  EXPECT_GT(section->pageCount, cutPages);
  EXPECT_EQ(lastWord(*section), "end");
  EXPECT_EQ(book.sectionFiles(), files) << "one file, under the name a later open looks for";

  const auto later = book.section();
  ASSERT_TRUE(later->loadSectionFile(pages()));
  EXPECT_FALSE(later->isTruncatedCache());
  EXPECT_EQ(lastWord(*later), "end");
}

TEST(CutChapterRebuild, ABuildThatGetsNoFurtherLeavesTheCutOne) {
  Book book("no_further");
  const uint16_t cutPages = book.buildCut();
  const auto files = book.sectionFiles();
  const auto section = book.section();
  ASSERT_TRUE(section->loadSectionFile(pages()));
  section->rebuildBesideCut();
  tableCellTextsLeft() = 0;
  const bool built = section->createSectionFile(pages(), {}, /*skipEviction=*/true);
  tableCellTextsLeft() = SIZE_MAX;
  EXPECT_TRUE(built);
  EXPECT_FALSE(section->settleRebuild(built));
  ASSERT_TRUE(section->loadSectionFile(pages()));
  EXPECT_TRUE(section->isCutForHeap());
  EXPECT_EQ(section->pageCount, cutPages);
  EXPECT_EQ(book.sectionFiles(), files);
}

// Without a page of its own a build fails, and the reader would show an empty chapter where there were pages to read.
TEST(CutChapterRebuild, ABuildThatFailsLeavesTheCutOne) {
  Book book("fails");
  const uint16_t cutPages = book.buildCut();
  const auto files = book.sectionFiles();
  const auto section = book.section();
  ASSERT_TRUE(section->loadSectionFile(pages()));
  section->rebuildBesideCut();
  bool built = true;
  {
    const FreeHeap starved(4 * 1024);
    built = section->createSectionFile(pages(), {}, /*skipEviction=*/true);
  }
  EXPECT_FALSE(built) << "the fixture must fail to lay out a single page";
  EXPECT_FALSE(section->settleRebuild(built));
  ASSERT_TRUE(section->loadSectionFile(pages()));
  EXPECT_EQ(section->pageCount, cutPages);
  EXPECT_NE(lastWord(*section), "no page");
  EXPECT_EQ(book.sectionFiles(), files);
}

// A build makes room by removing the chapter's oldest layouts, and the cut one can be the oldest.
TEST(CutChapterRebuild, ARebuildRemovesNoOtherLayout) {
  Book book("eviction");
  book.buildCut();
  for (uint16_t width = 300; width < 370; width += 10) {
    Section::BuildParams other = pages();
    other.viewportWidth = width;
    ASSERT_TRUE(book.section()->createSectionFile(other, {}, /*skipEviction=*/true));
  }
  const auto files = book.sectionFiles();
  ASSERT_EQ(files.size(), 8u) << "more layouts than a build leaves";
  const auto section = book.section();
  ASSERT_TRUE(section->loadSectionFile(pages()));
  section->rebuildBesideCut();
  const bool built = section->createSectionFile(pages(), {}, /*skipEviction=*/false);
  EXPECT_TRUE(section->settleRebuild(built));
  EXPECT_EQ(book.sectionFiles(), files);
}

// Any other build is not the business of settleRebuild().
TEST(CutChapterRebuild, ABuildThatIsNoRebuildSettlesAsItIs) {
  Book book("no_rebuild");
  const auto section = book.section();
  const bool built = section->createSectionFile(pages(), {}, /*skipEviction=*/true);
  EXPECT_TRUE(section->settleRebuild(built));
  EXPECT_GT(section->pageCount, 0);
  EXPECT_FALSE(section->settleRebuild(false));
  EXPECT_GT(section->pageCount, 0);
}

// The pages the cut chapter had are laid out as before: a position saved on one of them stays on that page, though the
// chapter has more pages now.
TEST(CutChapterRebuild, ASavedPositionStaysOnItsPageWhenTheChapterGetsLonger) {
  Book book("position");
  const uint16_t cutPages = book.buildCut();
  std::vector<uint32_t> offsets;
  {
    const auto cut = book.section();
    ASSERT_TRUE(cut->loadSectionFile(pages()));
    for (uint16_t pg = 0; pg < cutPages; ++pg) offsets.push_back(cut->getVisibleTextOffsetForPage(pg).value_or(0));
  }
  const auto section = book.section();
  ASSERT_TRUE(section->loadSectionFile(pages()));
  section->rebuildBesideCut();
  const bool built = section->createSectionFile(pages(), {}, /*skipEviction=*/true);
  ASSERT_TRUE(section->settleRebuild(built));
  ASSERT_GT(section->pageCount, cutPages);
  for (uint16_t pg = 0; pg < cutPages; ++pg) {
    const auto target = EpubNavigationTarget::makeSavedPage(0, pg, cutPages, 0, offsets[pg]);
    section->currentPage = 0;
    target.resolveInto(*section, 0);
    EXPECT_EQ(section->currentPage, pg);
  }
}

TEST(CutChapterRebuild, BookmarksStayOnTheirPagesWhenTheChapterGetsLonger) {
  Book book("bookmarks");
  const uint16_t cutPages = book.buildCut();
  BookmarkStore store;
  store.load(book.epub->getCachePath());
  const auto section = book.section();
  ASSERT_TRUE(section->loadSectionFile(pages()));
  for (uint16_t pg = 0; pg < cutPages; ++pg) {
    ASSERT_TRUE(store.toggle(0, pg, StarAnchoring::forPage(*section, pg)));
  }
  section->rebuildBesideCut();
  const bool built = section->createSectionFile(pages(), {}, /*skipEviction=*/true);
  ASSERT_TRUE(section->settleRebuild(built));
  ASSERT_GT(section->pageCount, cutPages);
  StarAnchoring::settleKnown(store, *section, 0);
  ASSERT_EQ(store.getAnchors().size(), cutPages);
  for (uint16_t pg = 0; pg < section->pageCount; ++pg) {
    EXPECT_EQ(store.has(0, pg), pg < cutPages) << "page " << pg;
  }
}
