// A chapter whose build ran out of memory is kept with the pages it got, and says so. That file used to be served at
// every later open, with memory to spare or not, so the end of the chapter stayed missing for good. It is built once
// more now, beside the file that is there: only a build that got further takes its place (Section::rebuildBesideCut).
// The file remembers the try, so a chapter the heap can never hold opens at once from then on. A chapter cut off by a
// fault of its own (broken markup) is left as it is: it would end at the same place every time.
#include <Arduino.h>
#include <HalStorage.h>
#include <esp_heap_caps.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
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

// A table whose text a test can refuse its memory.
constexpr size_t kCellsPerTable = 2;
constexpr char kTable[] = "<table>\n<tr><td>cell</td><td>cell</td></tr>\n</table>\n";

// Paragraphs over several pages, a table, as many paragraphs again, and a second table near the end.
std::string body() {
  return paragraphs("lead", kLeadParagraphs) + kTable + paragraphs("tail", kTailParagraphs) + kTable + "<p>end</p>\n";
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

  // The chapter as a build leaves it that gets no memory for the first table's text.
  uint16_t buildCut(const Section::BuildParams& p = pages()) {
    const auto cut = section();
    tableCellTextsLeft() = 0;
    EXPECT_TRUE(cut->createSectionFile(p, {}, /*skipEviction=*/true));
    tableCellTextsLeft() = SIZE_MAX;
    EXPECT_TRUE(cut->isTruncatedCache());
    EXPECT_GT(cut->pageCount, 2);
    return cut->pageCount;
  }

  fs::path sectionPath(const std::string& name) const {
    for (const auto& entry : fs::recursive_directory_iterator(work)) {
      if (entry.path().filename().string() == name) return entry.path();
    }
    ADD_FAILURE() << name << " is not there";
    return {};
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

// A read the card fails once ended the chapter there for good. It is built again as one the heap cut is.
TEST(CutChapterRebuild, AChapterNotReadToItsEndIsBuiltAgain) {
  Book book("unread", paragraphs("lead", 400));
  uint16_t wholePages = 0;
  {
    // Leaves the chapter's text on the card too, which the next build reads 1 KB at a time.
    const auto whole = book.section();
    ASSERT_TRUE(whole->createSectionFile(pages(), {}, /*skipEviction=*/true));
    ASSERT_FALSE(whole->isTruncatedCache());
    wholePages = whole->pageCount;
    ASSERT_TRUE(whole->clearCache());
  }
  {
    const auto cut = book.section();
    HalFile::failReadAt = 3 * 1024;
    HalFile::failReadAtTimes = 1;
    const bool built = cut->createSectionFile(pages(), {}, /*skipEviction=*/true);
    const bool failed = HalFile::failReadAt == -1;
    HalFile::failReadAt = -1;
    HalFile::failReadAtTimes = -1;
    ASSERT_TRUE(failed) << "the read never came";
    ASSERT_TRUE(built);
  }
  const auto section = book.section();
  ASSERT_TRUE(section->loadSectionFile(pages()));
  EXPECT_TRUE(section->isTruncatedCache());
  EXPECT_LT(section->pageCount, wholePages);
  EXPECT_GT(section->pageCount, 2);
  ChapterRebuilds rebuilds;
  EXPECT_TRUE(rebuilds.due(*section, 0));
  ASSERT_TRUE(section->rebuildBesideCut());
  const bool built = section->createSectionFile(pages(), {}, /*skipEviction=*/true);
  ASSERT_TRUE(section->settleRebuild(built));
  EXPECT_FALSE(section->isTruncatedCache());
  EXPECT_EQ(section->pageCount, wholePages);
  EXPECT_EQ(lastWord(*section), "lead399");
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
  ASSERT_TRUE(section->rebuildBesideCut());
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
  EXPECT_TRUE(section->isTruncatedCache());
  EXPECT_EQ(section->pageCount, cutPages);
  EXPECT_EQ(book.sectionFiles(), files);
  ChapterRebuilds next;
  EXPECT_FALSE(next.due(*section, 0)) << "a chapter the heap can never hold opens at once from now on";
}

// The try is on the card before the build starts: one that crashes or loses its power is not begun again at the next
// open, and at the one after that.
TEST(CutChapterRebuild, ARebuildThatNeverEndedIsNotBegunAgain) {
  Book book("never_ended");
  const uint16_t cutPages = book.buildCut();
  {
    const auto section = book.section();
    ASSERT_TRUE(section->loadSectionFile(pages()));
    ASSERT_TRUE(section->rebuildBesideCut());
  }
  const auto later = book.section();
  ASSERT_TRUE(later->loadSectionFile(pages()));
  EXPECT_EQ(later->pageCount, cutPages);
  EXPECT_TRUE(later->isTruncatedCache()) << "the reader still says that the chapter may be cut short";
  EXPECT_NE(lastWord(*later), "no page");
  ChapterRebuilds next;
  EXPECT_FALSE(next.due(*later, 0));
}

// More pages than before, and still not all: kept, and worth another try another time.
TEST(CutChapterRebuild, ABuildThatGetsFurtherButNotToTheEndIsKeptAndDueAgain) {
  Book book("a_bit_further");
  const uint16_t cutPages = book.buildCut();
  const auto section = book.section();
  ASSERT_TRUE(section->loadSectionFile(pages()));
  ASSERT_TRUE(section->rebuildBesideCut());
  tableCellTextsLeft() = kCellsPerTable;
  const bool built = section->createSectionFile(pages(), {}, /*skipEviction=*/true);
  tableCellTextsLeft() = SIZE_MAX;
  ASSERT_TRUE(section->settleRebuild(built));
  const auto later = book.section();
  ASSERT_TRUE(later->loadSectionFile(pages()));
  EXPECT_GT(later->pageCount, cutPages);
  EXPECT_TRUE(later->isCutForHeap());
  ChapterRebuilds next;
  EXPECT_TRUE(next.due(*later, 0));
}

// A build that finds no memory for a page with the book's style goes on without it, under that layout's name. Such a
// chapter in the place of the styled one would be built again at every entry.
TEST(CutChapterRebuild, AChapterWithoutTheBooksStyleDoesNotReplaceTheStyledOne) {
  Book book("styled");
  Section::BuildParams styled = pages();
  styled.embeddedStyle = true;
  const uint16_t cutPages = book.buildCut(styled);
  const auto files = book.sectionFiles();
  const auto section = book.section();
  ASSERT_TRUE(section->loadSectionFile(styled));
  ASSERT_TRUE(section->rebuildBesideCut());
  const bool built = section->createSectionFile(pages(), {}, /*skipEviction=*/true);
  EXPECT_TRUE(built);
  EXPECT_FALSE(section->settleRebuild(built));
  EXPECT_EQ(book.sectionFiles(), files);
  ASSERT_TRUE(section->loadSectionFile(styled));
  EXPECT_FALSE(section->isEmbeddedStyleFallback());
  EXPECT_EQ(section->pageCount, cutPages);
}

// The card does not take the mark: no rebuild, and the chapter is read as it is.
TEST(CutChapterRebuild, WithoutTheMarkThereIsNoRebuild) {
  Book book("no_mark");
  const uint16_t cutPages = book.buildCut();
  const auto section = book.section();
  ASSERT_TRUE(section->loadSectionFile(pages()));
  HalFile::failWritesFrom = 0;
  EXPECT_FALSE(section->rebuildBesideCut());
  HalFile::failWritesFrom = -1;
  EXPECT_EQ(section->pageCount, cutPages);
  EXPECT_NE(lastWord(*section), "no page") << "the pages load again after the try";
  EXPECT_TRUE(section->settleRebuild(true)) << "no rebuild was begun";
  EXPECT_EQ(section->pageCount, cutPages);
}

// What a power cut leaves of a rebuild goes with the next build of the chapter.
TEST(CutChapterRebuild, LeftoversOfARebuildAreRemoved) {
  Book book("leftovers");
  book.buildCut();
  const auto files = book.sectionFiles();
  for (const char* suffix : {".new", ".old"}) {
    fs::copy_file(book.sectionPath(files.at(0)), fs::path(book.sectionPath(files.at(0)).string() + suffix));
  }
  ASSERT_EQ(book.sectionFiles().size(), 3u);
  ASSERT_TRUE(book.section()->createSectionFile(pages(), {}, /*skipEviction=*/false));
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

// The save at each page turn has the page and the page count, no text: what a book has after a crash or a reset. The
// text comes from the cut chapter while it is still loaded.
TEST(CutChapterRebuild, APositionSavedWithoutItsTextStaysOnItsPageToo) {
  Book book("position_no_text");
  const uint16_t cutPages = book.buildCut();
  const auto section = book.section();
  ASSERT_TRUE(section->loadSectionFile(pages()));
  std::vector<EpubNavigationTarget> targets;
  for (uint16_t pg = 0; pg < cutPages; ++pg) {
    targets.push_back(EpubNavigationTarget::makeSavedPage(0, pg, cutPages, 0));
    EXPECT_TRUE(targets.back().pinToText(*section, 0));
    EXPECT_FALSE(targets.back().pinToText(*section, 0)) << "it has its text now";
  }
  ASSERT_TRUE(section->rebuildBesideCut());
  const bool built = section->createSectionFile(pages(), {}, /*skipEviction=*/true);
  ASSERT_TRUE(section->settleRebuild(built));
  ASSERT_GT(section->pageCount, cutPages);
  for (uint16_t pg = 0; pg < cutPages; ++pg) {
    section->currentPage = 0;
    targets[pg].resolveInto(*section, 0);
    EXPECT_EQ(section->currentPage, pg);
  }
}

// A page of another layout, of another chapter, or no page at all has no text in this one.
TEST(CutChapterRebuild, OnlyAPageOfTheLoadedLayoutTakesItsText) {
  Book book("position_other");
  const uint16_t cutPages = book.buildCut();
  const auto section = book.section();
  ASSERT_TRUE(section->loadSectionFile(pages()));
  EXPECT_FALSE(EpubNavigationTarget::makeSavedPage(0, 1, cutPages + 1, 0).pinToText(*section, 0));
  EXPECT_FALSE(EpubNavigationTarget::makeSavedPage(1, 1, cutPages, 0).pinToText(*section, 0));
  EXPECT_FALSE(EpubNavigationTarget::makeSavedPage(0, cutPages, cutPages, 0).pinToText(*section, 0));
  EXPECT_FALSE(EpubNavigationTarget::makePage(1).pinToText(*section, 0));
  EXPECT_FALSE(EpubNavigationTarget::makeLastPage().pinToText(*section, 0));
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

// A chapter the heap had no room for with the book's style is laid out without it, and was built again with the style
// at every entry, the reader waiting each time. The same file comes from a reader who had the style switched off, and
// has to get it at once when it is switched on.
namespace {

Section::BuildParams withStyle() {
  Section::BuildParams p = pages();
  p.embeddedStyle = true;
  return p;
}

// The chapter as it is built with `p` when the style's memory is not there.
void buildShortOfMemory(Book& book, const Section::BuildParams& p) {
  const HostLargestFreeBlock tight(12 * 1024 - 64);  // under Section's gate for a style, enough for all the rest
  const auto section = book.section();
  ASSERT_TRUE(section->createSectionFile(p, {}, /*skipEviction=*/true));
  ASSERT_FALSE(section->isTruncatedCache());
  EXPECT_EQ(section->isEmbeddedStyleFallback(), p.embeddedStyle);
  EXPECT_EQ(section->isCssLowHeapDegraded(), p.embeddedStyle);
}

// What the reader does with the chapter when it is entered: whether it builds it with the style.
bool entered(Book& book, ChapterRebuilds& session, const Section::BuildParams& p) {
  const auto section = book.section();
  EXPECT_TRUE(section->loadSectionFile(p));
  return ChapterRebuilds::wantsStyle(*section, session.due(*section, 0));
}

std::string bytesOf(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}

}  // namespace

TEST(ChapterWithoutStyle, OneTheHeapHadNoRoomForIsBuiltOnceASession) {
  Book book("style_no_room");
  buildShortOfMemory(book, withStyle());
  const auto files = book.sectionFiles();
  for (int session = 0; session < 3; ++session) {
    ChapterRebuilds rebuilds;
    EXPECT_TRUE(entered(book, rebuilds, withStyle()));
    buildShortOfMemory(book, withStyle());  // and again it did not fit
    EXPECT_EQ(book.sectionFiles(), files);
    EXPECT_FALSE(entered(book, rebuilds, withStyle()));
    EXPECT_FALSE(entered(book, rebuilds, withStyle()));
  }
}

TEST(ChapterWithoutStyle, WithRoomForItTheChapterGetsItsStyle) {
  Book book("style_fits_later");
  buildShortOfMemory(book, withStyle());
  {
    const auto section = book.section();
    ASSERT_TRUE(section->loadSectionFile(withStyle()));
    ASSERT_TRUE(section->createSectionFile(withStyle(), {}, /*skipEviction=*/true));
    EXPECT_FALSE(section->isEmbeddedStyleFallback()) << "it was, when it was loaded";
    EXPECT_FALSE(section->isCssLowHeapDegraded());
  }
  const auto later = book.section();
  ASSERT_TRUE(later->loadSectionFile(withStyle()));
  EXPECT_FALSE(later->isEmbeddedStyleFallback());
  EXPECT_FALSE(later->isCssLowHeapDegraded());
}

// The reader switched the style on: at once, also in a session in which the chapter has had its build. A file of an
// older firmware looks the same, whatever left its style out: it is built once, and carries the mark from then on.
TEST(ChapterWithoutStyle, OneFromBeforeTheMarkIsBuiltAtOnceAndThenOnceASession) {
  Book book("style_switched_on");
  {
    const auto off = book.section();
    ASSERT_TRUE(off->createSectionFile(pages(), {}, /*skipEviction=*/true));
    EXPECT_FALSE(off->isEmbeddedStyleFallback());
    EXPECT_FALSE(off->isCssLowHeapDegraded());
  }
  ChapterRebuilds rebuilds;
  rebuilds.note(0);
  EXPECT_TRUE(entered(book, rebuilds, withStyle()));
  buildShortOfMemory(book, withStyle());
  EXPECT_FALSE(entered(book, rebuilds, withStyle()));
  ChapterRebuilds next;
  EXPECT_TRUE(entered(book, next, withStyle()));
  EXPECT_FALSE(entered(book, next, withStyle()));
}

// Both at once: the style did not fit, and the reader has it switched off. Nothing is missing from the chapter then,
// and it is not built again. Switched on again, the chapter is what it was: one whose style did not fit.
TEST(ChapterWithoutStyle, SwitchedOffAndOnAgainItIsNotBuiltAtEveryEntry) {
  Book book("style_off_and_on");
  buildShortOfMemory(book, withStyle());
  ChapterRebuilds rebuilds;
  {
    const auto off = book.section();
    ASSERT_TRUE(off->loadSectionFile(pages()));
    EXPECT_FALSE(off->isEmbeddedStyleFallback());
    EXPECT_FALSE(off->isCssLowHeapDegraded());
    EXPECT_FALSE(rebuilds.due(*off, 0));
  }
  EXPECT_FALSE(entered(book, rebuilds, pages()));
  EXPECT_TRUE(entered(book, rebuilds, withStyle()));
  EXPECT_FALSE(entered(book, rebuilds, withStyle()));
  // Laid out anew while it is switched off, the file is the reader's again: with the style at the next switch.
  buildShortOfMemory(book, pages());
  EXPECT_TRUE(entered(book, rebuilds, withStyle()));
}

// The try is on the card before it starts: a build with style that comes to nothing, or never ends, is not begun at
// every entry either. The pages without style stay.
TEST(ChapterWithoutStyle, ATryThatNeverEndedCounts) {
  Book book("style_never_ended");
  uint16_t plainPages = 0;
  {
    const auto off = book.section();
    ASSERT_TRUE(off->createSectionFile(pages(), {}, /*skipEviction=*/true));
    plainPages = off->pageCount;
  }
  {
    const auto section = book.section();
    ASSERT_TRUE(section->loadSectionFile(withStyle()));
    ASSERT_FALSE(section->isCssLowHeapDegraded());
    section->noteStyleTry();
    EXPECT_TRUE(section->isCssLowHeapDegraded());
  }
  ChapterRebuilds rebuilds;
  EXPECT_TRUE(entered(book, rebuilds, withStyle()));
  EXPECT_FALSE(entered(book, rebuilds, withStyle()));
  const auto later = book.section();
  ASSERT_TRUE(later->loadSectionFile(withStyle()));
  EXPECT_EQ(later->pageCount, plainPages);
  EXPECT_FALSE(later->isTruncatedCache());
  EXPECT_NE(lastWord(*later), "no page");
}

// The reader does not keep a build that goes without the style while there is more memory to be had, and shows no page
// of it: it says so before there is one. Where the heap gate refused the style that is after its first slice.
TEST(ChapterWithoutStyle, ABuildThatGoesWithoutItSaysSoBeforeItHasAPage) {
  Book book("style_says_so");
  const auto section = book.section();
  const host_clock::Ticking tick(1);
  {
    const HostLargestFreeBlock tight(12 * 1024 - 64);
    ASSERT_EQ(section->stepSectionBuild(withStyle(), /*budgetMs=*/1), Section::BuildStep::More);
  }
  EXPECT_TRUE(section->activeBuildLeavesStyleOut());
  EXPECT_TRUE(section->activeBuildCssDegraded());
  EXPECT_EQ(section->activeBuildPageCount(), 0);
  section->abortSectionBuild();
  EXPECT_FALSE(section->activeBuildLeavesStyleOut());
  // Not one that has it, and not one nobody asked to have it.
  ASSERT_EQ(section->stepSectionBuild(withStyle(), /*budgetMs=*/1), Section::BuildStep::More);
  EXPECT_FALSE(section->activeBuildLeavesStyleOut());
  section->abortSectionBuild();
  ASSERT_EQ(section->stepSectionBuild(pages(), /*budgetMs=*/1), Section::BuildStep::More);
  EXPECT_FALSE(section->activeBuildLeavesStyleOut());
}

// The other way to it: the build with the style ran out of memory with no page to show for it, and began anew without.
TEST(ChapterWithoutStyle, ABuildBegunAnewWithoutItIsOneItDidNotFit) {
  Book book("style_begun_anew", kTable + paragraphs("tail", kTailParagraphs));
  {
    const auto section = book.section();
    const host_clock::Ticking tick(1);
    tableCellTextsLeft() = 0;
    Section::BuildStep step = Section::BuildStep::More;
    for (int i = 0; i < 100000 && step == Section::BuildStep::More && !section->activeBuildLeavesStyleOut(); ++i) {
      EXPECT_EQ(section->activeBuildPageCount(), 0);
      step = section->stepSectionBuild(withStyle(), /*budgetMs=*/1);
    }
    tableCellTextsLeft() = SIZE_MAX;
    ASSERT_EQ(step, Section::BuildStep::More);
    ASSERT_TRUE(section->activeBuildLeavesStyleOut());
    EXPECT_EQ(section->activeBuildPageCount(), 0);
    while (step == Section::BuildStep::More) step = section->stepSectionBuild(withStyle(), /*budgetMs=*/1);
    ASSERT_EQ(step, Section::BuildStep::Done);
    EXPECT_TRUE(section->isEmbeddedStyleFallback());
    EXPECT_TRUE(section->isCssLowHeapDegraded());
    EXPECT_FALSE(section->isTruncatedCache());
  }
  ChapterRebuilds rebuilds;
  EXPECT_TRUE(entered(book, rebuilds, withStyle()));
  EXPECT_FALSE(entered(book, rebuilds, withStyle()));
}

// A chapter that is there without the style is built again only with it. Where that comes to nothing, at the heap gate
// or once it has begun, its file is what it was: it is not written anew, which a power cut would leave with no pages.
TEST(ChapterWithoutStyle, ABuildThatNeedsTheStyleLeavesTheFileWithoutItAlone) {
  Book book("style_required", kTable + paragraphs("tail", kTailParagraphs));
  buildShortOfMemory(book, withStyle());
  const auto files = book.sectionFiles();
  ASSERT_EQ(files.size(), 1u);
  const fs::path path = book.sectionPath(files.front());
  const std::string before = bytesOf(path);
  ASSERT_FALSE(before.empty());
  Section::BuildParams needed = withStyle();
  needed.styleRequired = true;
  enum class Refused { AtTheGate, WithNoPage };
  for (const Refused refused : {Refused::AtTheGate, Refused::WithNoPage}) {
    SCOPED_TRACE(static_cast<int>(refused));
    const auto section = book.section();
    ASSERT_TRUE(section->loadSectionFile(withStyle()));
    EXPECT_TRUE(ChapterRebuilds::lacksOnlyStyle(*section));
    if (refused == Refused::AtTheGate) {
      const HostLargestFreeBlock tight(12 * 1024 - 64);
      EXPECT_FALSE(section->createSectionFile(needed, {}, /*skipEviction=*/false));
    } else {
      tableCellTextsLeft() = 0;
      EXPECT_FALSE(section->createSectionFile(needed, {}, /*skipEviction=*/false));
      tableCellTextsLeft() = SIZE_MAX;
    }
    EXPECT_EQ(book.sectionFiles(), files);
    EXPECT_TRUE(bytesOf(path) == before);
    ASSERT_TRUE(section->loadSectionFile(withStyle()));
    EXPECT_GT(section->pageCount, 0);
    EXPECT_TRUE(section->isEmbeddedStyleFallback());
  }
  // With room for it, it is the build it would be without the word.
  const auto section = book.section();
  ASSERT_TRUE(section->loadSectionFile(withStyle()));
  ASSERT_TRUE(section->createSectionFile(needed, {}, /*skipEviction=*/false));
  EXPECT_FALSE(section->isEmbeddedStyleFallback());
  EXPECT_FALSE(ChapterRebuilds::lacksOnlyStyle(*section));
  EXPECT_FALSE(section->isTruncatedCache());
}

// One that is cut off as well can come out longer without the style: any build is worth having.
TEST(ChapterWithoutStyle, OneThatIsCutOffAsWellLacksMore) {
  Book book("style_and_cut");
  {
    const HostLargestFreeBlock tight(12 * 1024 - 64);
    book.buildCut(withStyle());
  }
  const auto section = book.section();
  ASSERT_TRUE(section->loadSectionFile(withStyle()));
  EXPECT_TRUE(section->isEmbeddedStyleFallback());
  EXPECT_TRUE(section->isCutForHeap());
  EXPECT_FALSE(ChapterRebuilds::lacksOnlyStyle(*section));
  // And one whose file is gone has nothing to keep.
  buildShortOfMemory(book, withStyle());
  ASSERT_TRUE(section->loadSectionFile(withStyle()));
  EXPECT_TRUE(ChapterRebuilds::lacksOnlyStyle(*section));
  section->clearCache();
  EXPECT_FALSE(ChapterRebuilds::lacksOnlyStyle(*section));
}
