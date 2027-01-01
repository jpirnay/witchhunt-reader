// A chapter whose build ran out of memory is kept with the pages it got, and says so. That file used to be served at
// every later open, with memory to spare or not, so the end of the chapter stayed missing for good. It is built once
// more now, beside the file that is there: only a build that got further takes its place (Section::createSectionFile).
// The file remembers the try, so a chapter the heap can never hold opens at once from then on. A chapter cut off by a
// fault of its own (markup that is not read past: a comment that never ends) is left as it is: it would end at the same
// place every time.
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
#include <optional>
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
    EXPECT_TRUE(ChapterRebuilds::canComeOutBetter(*cut)) << "the look-ahead throws it away";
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

std::string bytesOf(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}

}  // namespace

TEST(CutChapterRebuild, AChapterCutForWantOfMemorySaysSoWhenItIsOpenedAgain) {
  Book book("says_so");
  const uint16_t cutPages = book.buildCut();
  const auto section = book.section();
  ASSERT_TRUE(section->loadSectionFile(pages()));
  EXPECT_EQ(section->pageCount, cutPages);
  EXPECT_TRUE(section->isTruncatedCache());
  EXPECT_TRUE(section->isCutForHeap());
  EXPECT_EQ(section->cut(), Section::Cut::Memory);
  EXPECT_TRUE(section->endsBeforeItsText()) << "its last page is not the book's end";
}

TEST(CutChapterRebuild, AWholeChapterIsNotBuiltAgain) {
  Book book("whole");
  const auto section = book.section();
  ASSERT_TRUE(section->createSectionFile(pages(), {}, /*skipEviction=*/true));
  ASSERT_TRUE(section->loadSectionFile(pages()));
  EXPECT_FALSE(section->isCutForHeap());
  EXPECT_EQ(section->cut(), Section::Cut::None);
  EXPECT_FALSE(section->endsBeforeItsText());
  ChapterRebuilds rebuilds;
  EXPECT_FALSE(rebuilds.due(*section, 0));
}

// An error that is read past costs the chapter nothing, and it has nothing to say about it.
TEST(CutChapterRebuild, AChapterWithAMarkupErrorIsWhole) {
  Book good("good", paragraphs("lead", kLeadParagraphs) + "<p>odd</p>" + paragraphs("tail", kTailParagraphs));
  const auto expected = good.section();
  ASSERT_TRUE(expected->createSectionFile(pages(), {}, /*skipEviction=*/true));
  Book book("mended", paragraphs("lead", kLeadParagraphs) + "<p>odd</b></p>" + paragraphs("tail", kTailParagraphs));
  const auto section = book.section();
  ASSERT_TRUE(section->createSectionFile(pages(), {}, /*skipEviction=*/true));
  EXPECT_FALSE(section->isTruncatedCache());
  EXPECT_EQ(section->cut(), Section::Cut::None);
  EXPECT_EQ(section->pageCount, expected->pageCount);
  EXPECT_EQ(lastWord(*section), "tail" + std::to_string(kTailParagraphs - 1));
}

// One that took text with it has: the "<" began no tag, and what came behind it was read as attributes, as browsers do.
// The chapter goes on.
TEST(CutChapterRebuild, AChapterWhoseMarkupTookTextSaysSo) {
  Book book("text_lost",
            paragraphs("lead", kLeadParagraphs) + "<p>five <six seven eight</p>" + paragraphs("tail", kTailParagraphs));
  const auto section = book.section();
  ASSERT_TRUE(section->createSectionFile(pages(), {}, /*skipEviction=*/true));
  ASSERT_TRUE(section->loadSectionFile(pages()));
  EXPECT_EQ(section->cut(), Section::Cut::Markup);
  EXPECT_FALSE(section->endsBeforeItsText());
  EXPECT_FALSE(ChapterRebuilds::canComeOutBetter(*section));
  EXPECT_EQ(lastWord(*section), "tail" + std::to_string(kTailParagraphs - 1));
}

// A comment that never ends cuts the chapter off at the same place in every build.
TEST(CutChapterRebuild, AChapterCutByItsOwnMarkupIsNotBuiltAgain) {
  Book book("broken", paragraphs("lead", kLeadParagraphs) + "<p>odd<!-- </p>" + paragraphs("tail", kTailParagraphs));
  const auto section = book.section();
  ASSERT_TRUE(section->createSectionFile(pages(), {}, /*skipEviction=*/true));
  ASSERT_TRUE(section->isTruncatedCache()) << "the fixture must be cut off by its markup";
  EXPECT_FALSE(ChapterRebuilds::canComeOutBetter(*section)) << "the look-ahead keeps it";
  ASSERT_TRUE(section->loadSectionFile(pages()));
  EXPECT_TRUE(section->isTruncatedCache());
  EXPECT_EQ(section->cut(), Section::Cut::Markup) << "what the note over it says";
  EXPECT_FALSE(section->endsBeforeItsText()) << "no build gets further: the book can be finished";
  EXPECT_FALSE(section->isCutForHeap());
  ChapterRebuilds rebuilds;
  EXPECT_FALSE(rebuilds.due(*section, 0));
  // The reader's own build follows a look-ahead that was cut off: as much of the chapter is no failed build.
  const uint16_t cutPages = section->pageCount;
  EXPECT_TRUE(section->createSectionFile(pages(), {}, /*skipEviction=*/false));
  EXPECT_EQ(section->pageCount, cutPages);
  EXPECT_EQ(book.sectionFiles().size(), 1u);
}

// The reader takes a chapter without a page for one it could not lay out, and does not end the book there. One whose
// file is empty or breaks off at once has nothing to lay out: as a book's last, it kept the book from being finished.
TEST(ChapterWithoutPages, SaysWhetherItHasText) {
  Book book("no_pages");
  const std::string head = "<?xml version=\"1.0\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\">";
  int index = 1;
  for (const std::string& document : {std::string(), head + "<body><!-- <p>text</p></body></html>", head + "<body>"}) {
    book.epub = syntheticBookFromDocument(book.work, index++, document);
    for (const bool styled : {false, true}) {
      SCOPED_TRACE("document '" + document + (styled ? "' with" : "' without") + " the book's style");
      auto params = pages();
      params.embeddedStyle = styled;
      const auto section = book.section();
      EXPECT_FALSE(section->createSectionFile(params, {}, /*skipEviction=*/true));
      EXPECT_EQ(section->pageCount, 0);
      EXPECT_FALSE(section->loadSectionFile(params));
      section->dropLayout();
      EXPECT_TRUE(section->hasNoText()) << "still known when the reader asks";
      EXPECT_EQ(section->breaksBeforeItsText(), !document.empty()) << "only a file without a byte is called empty";
    }
  }
}

TEST(ChapterWithoutPages, DoesNotTakeAFailureForAnEmptyChapter) {
  Book book("failed");
  const auto section = book.section();
  {
    const FreeHeap starved(4 * 1024);
    EXPECT_FALSE(section->createSectionFile(pages(), {}, /*skipEviction=*/true));
  }
  EXPECT_FALSE(section->hasNoText()) << "no memory";
  HalFile::failWritesFrom = 0;
  EXPECT_FALSE(section->createSectionFile(pages(), {}, /*skipEviction=*/true));
  HalFile::failWritesFrom = -1;
  EXPECT_FALSE(section->hasNoText()) << "the card";
  EXPECT_FALSE(section->breaksBeforeItsText());
  EXPECT_TRUE(section->createSectionFile(pages(), {}, /*skipEviction=*/true));
  EXPECT_FALSE(section->hasNoText());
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
  ASSERT_TRUE(section->noteCutTry());
  const bool built = section->createSectionFile(pages(), {}, /*skipEviction=*/true);
  ASSERT_TRUE(built);
  EXPECT_FALSE(section->isTruncatedCache());
  EXPECT_EQ(section->pageCount, wholePages);
  EXPECT_EQ(lastWord(*section), "lead399");
}

// Nor is any other stop the book's fault, but the two that come at the same place every time. Here the card, once the
// columns of a table were measured from the text ahead of it: the parse cannot go back to where it was. Taken for an
// error in the markup, the chapter stayed cut for good.
TEST(CutChapterRebuild, AStopAfterATableWasMeasuredIsBuiltAgain) {
  std::string table = "<table>";
  for (int row = 0; row < 40; ++row) {
    table += "<tr><td>cell " + std::to_string(row) + "</td><td>and the one beside it</td></tr>\n";
  }
  table += "</table>\n";
  Book book("table_ahead", paragraphs("lead", kLeadParagraphs) + table + paragraphs("tail", kTailParagraphs));
  uint16_t wholePages = 0;
  {
    const auto whole = book.section();
    ASSERT_TRUE(whole->createSectionFile(pages(), {}, /*skipEviction=*/true));
    ASSERT_FALSE(whole->isTruncatedCache());
    wholePages = whole->pageCount;
    ASSERT_TRUE(whole->clearCache());
  }
  // The parse is fed whole blocks of the file, so where it goes back to is the end of one of them.
  int cuts = 0;
  for (long at = 1024; at < 64 * 1024; at += 1024) {
    SCOPED_TRACE("seeks to " + std::to_string(at) + " fail");
    const auto section = book.section();
    HalFile::failSeekAt = at;
    const bool built = section->createSectionFile(pages(), {}, /*skipEviction=*/true);
    HalFile::failSeekAt = -1;
    if (built && section->isTruncatedCache()) {
      ++cuts;
      EXPECT_LT(section->pageCount, wholePages);
      EXPECT_EQ(section->cut(), Section::Cut::Memory);
      EXPECT_TRUE(ChapterRebuilds::canComeOutBetter(*section));
    }
    if (built) ASSERT_TRUE(section->clearCache());
  }
  EXPECT_GT(cuts, 0) << "no seek back was hit: the test checks nothing";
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
  ASSERT_TRUE(section->noteCutTry());
  EXPECT_EQ(book.sectionFiles(), files) << "the cut chapter stays on the card while the new one is built";
  const bool built = section->createSectionFile(pages(), {}, /*skipEviction=*/true);
  ASSERT_TRUE(built);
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
  section->noteCutTry();
  tableCellTextsLeft() = 0;
  const bool built = section->createSectionFile(pages(), {}, /*skipEviction=*/true);
  tableCellTextsLeft() = SIZE_MAX;
  EXPECT_FALSE(built);
  EXPECT_EQ(section->pageCount, 0);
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
    ASSERT_TRUE(section->noteCutTry());
  }
  const auto later = book.section();
  ASSERT_TRUE(later->loadSectionFile(pages()));
  EXPECT_EQ(later->pageCount, cutPages);
  EXPECT_TRUE(later->isTruncatedCache()) << "the reader still says that the chapter may be cut short";
  EXPECT_FALSE(later->isCutForHeap());
  EXPECT_EQ(later->cut(), Section::Cut::Memory) << "tried again or not, it was the memory";
  EXPECT_TRUE(later->endsBeforeItsText());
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
  ASSERT_TRUE(section->noteCutTry());
  tableCellTextsLeft() = kCellsPerTable;
  const bool built = section->createSectionFile(pages(), {}, /*skipEviction=*/true);
  tableCellTextsLeft() = SIZE_MAX;
  ASSERT_TRUE(built);
  const auto later = book.section();
  ASSERT_TRUE(later->loadSectionFile(pages()));
  EXPECT_GT(later->pageCount, cutPages);
  EXPECT_TRUE(later->isCutForHeap());
  ChapterRebuilds next;
  EXPECT_TRUE(next.due(*later, 0));
}

// The style fitted, the end of the chapter did not, and a build without the style gets there. The chapter with the
// style is loaded first, so it goes: its missing end would stay hidden behind it.
TEST(CutChapterRebuild, AWholeChapterWithoutTheBooksStyleReplacesACutOneWithIt) {
  Book book("styled");
  Section::BuildParams styled = pages();
  styled.embeddedStyle = true;
  const uint16_t cutPages = book.buildCut(styled);
  const auto files = book.sectionFiles();
  const auto section = book.section();
  ASSERT_TRUE(section->loadSectionFile(styled));
  ASSERT_TRUE(section->noteCutTry());
  {
    const HostLargestFreeBlock tight(12 * 1024 - 64);  // under Section's gate for a style, enough for all the rest
    ASSERT_TRUE(section->createSectionFile(styled, {}, /*skipEviction=*/false));
  }
  EXPECT_EQ(book.sectionFiles().size(), 1u);
  EXPECT_NE(book.sectionFiles(), files);
  ASSERT_TRUE(section->loadSectionFile(styled));
  EXPECT_TRUE(section->isEmbeddedStyleFallback());
  EXPECT_FALSE(section->isTruncatedCache());
  EXPECT_GT(section->pageCount, cutPages);
  EXPECT_EQ(lastWord(*section), "end");
  // Built again with its style, once a session: as far as the memory goes the same as before, and then not kept.
  ChapterRebuilds next;
  EXPECT_TRUE(next.due(*section, 0));
  const auto now = book.sectionFiles();
  tableCellTextsLeft() = 0;
  EXPECT_FALSE(section->createSectionFile(styled, {}, /*skipEviction=*/false));
  tableCellTextsLeft() = SIZE_MAX;
  EXPECT_EQ(book.sectionFiles(), now);
  ASSERT_TRUE(section->loadSectionFile(styled));
  EXPECT_EQ(lastWord(*section), "end");
}

// The card does not take the mark: no rebuild, and the chapter is read as it is.
TEST(CutChapterRebuild, WithoutTheMarkThereIsNoRebuild) {
  Book book("no_mark");
  const uint16_t cutPages = book.buildCut();
  const auto section = book.section();
  ASSERT_TRUE(section->loadSectionFile(pages()));
  HalFile::failWritesFrom = 0;
  EXPECT_FALSE(section->noteCutTry());
  HalFile::failWritesFrom = -1;
  EXPECT_EQ(section->pageCount, cutPages);
  EXPECT_NE(lastWord(*section), "no page") << "the pages load again after the try";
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

// The power went between the two renames that put a new file in the old one's place: the old one is only there under
// the name it was set aside with. It goes back, and is there to read if the next build fails. A new file that is not
// all there does not take its place, wherever the writing of it ended.
TEST(CutChapterRebuild, AFileLeftAsideGoesBack) {
  Book book("aside");
  const auto section = book.section();
  ASSERT_TRUE(section->createSectionFile(pages(), {}, /*skipEviction=*/true));
  const uint16_t whole = section->pageCount;
  const auto files = book.sectionFiles();
  const fs::path file = book.sectionPath(files.at(0));
  const std::string bytes = bytesOf(file);
  // Its header says "no pages" until it is finished: the count is written last.
  std::string begun = bytes;
  constexpr size_t kPageCountAt = 46;
  ASSERT_EQ(static_cast<uint8_t>(begun[kPageCountAt]) | static_cast<uint8_t>(begun[kPageCountAt + 1]) << 8, whole);
  begun[kPageCountAt] = begun[kPageCountAt + 1] = 0;
  for (const std::string& unfinished :
       {std::string(), bytes.substr(0, 10), bytes.substr(0, 80), bytes.substr(0, bytes.size() / 2), begun}) {
    SCOPED_TRACE(unfinished.size());
    std::ofstream(file.string() + ".new", std::ios::binary) << unfinished;
    fs::rename(file, fs::path(file.string() + ".old"));
    EXPECT_FALSE(section->loadSectionFile(pages()));
    GfxRenderer::starvedCodepoint = 'e';
    EXPECT_FALSE(section->createSectionFile(pages(), {}, /*skipEviction=*/false));
    GfxRenderer::starvedCodepoint = 0;
    EXPECT_EQ(book.sectionFiles(), files);
    EXPECT_TRUE(bytesOf(file) == bytes);
    ASSERT_TRUE(section->loadSectionFile(pages()));
    EXPECT_EQ(section->pageCount, whole);
    EXPECT_EQ(lastWord(*section), "end");
    section->dropLayout();
  }
}

// Without a page of its own a build fails, and the reader would show an empty chapter where there were pages to read.
TEST(CutChapterRebuild, ABuildThatFailsLeavesTheCutOne) {
  Book book("fails");
  const uint16_t cutPages = book.buildCut();
  const auto files = book.sectionFiles();
  const auto section = book.section();
  ASSERT_TRUE(section->loadSectionFile(pages()));
  section->noteCutTry();
  bool built = true;
  {
    const FreeHeap starved(4 * 1024);
    built = section->createSectionFile(pages(), {}, /*skipEviction=*/true);
  }
  EXPECT_FALSE(built) << "the fixture must fail to lay out a single page";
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
  section->noteCutTry();
  EXPECT_TRUE(section->createSectionFile(pages(), {}, /*skipEviction=*/false));
  EXPECT_EQ(book.sectionFiles(), files);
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
  section->noteCutTry();
  const bool built = section->createSectionFile(pages(), {}, /*skipEviction=*/true);
  ASSERT_TRUE(built);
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
  ASSERT_TRUE(section->noteCutTry());
  const bool built = section->createSectionFile(pages(), {}, /*skipEviction=*/true);
  ASSERT_TRUE(built);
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
  section->noteCutTry();
  const bool built = section->createSectionFile(pages(), {}, /*skipEviction=*/true);
  ASSERT_TRUE(built);
  ASSERT_GT(section->pageCount, cutPages);
  StarAnchoring::settleKnown(store, *section, 0);
  ASSERT_EQ(store.count(), cutPages);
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

// Under Section's gate for a style, enough for all the rest.
constexpr uint32_t kNoRoomForStyle = 12 * 1024 - 64;

// The chapter as it is built with `p` when the style's memory is not there.
void buildShortOfMemory(Book& book, const Section::BuildParams& p) {
  const HostLargestFreeBlock tight(kNoRoomForStyle);
  const auto section = book.section();
  ASSERT_TRUE(section->createSectionFile(p, {}, /*skipEviction=*/true));
  ASSERT_FALSE(section->isTruncatedCache());
  EXPECT_EQ(section->isEmbeddedStyleFallback(), p.embeddedStyle);
  EXPECT_EQ(section->isCssLowHeapDegraded(), p.embeddedStyle);
}

// Tried again, and the style does not fit again: the file without it lacks nothing else, and stays.
void tryShortOfMemory(Book& book) {
  const HostLargestFreeBlock tight(kNoRoomForStyle);
  EXPECT_FALSE(book.section()->createSectionFile(withStyle(), {}, /*skipEviction=*/true));
}

// What the reader does with the chapter when it is entered: whether it builds it with the style.
bool entered(Book& book, ChapterRebuilds& session, const Section::BuildParams& p) {
  const auto section = book.section();
  EXPECT_TRUE(section->loadSectionFile(p));
  const bool builds = ChapterRebuilds::wantsStyle(*section, session.due(*section, 0));
  if (builds) section->noteStyleTry();
  return builds;
}

}  // namespace

TEST(ChapterWithoutStyle, OneTheHeapHadNoRoomForIsBuiltOnceASession) {
  Book book("style_no_room");
  buildShortOfMemory(book, withStyle());
  const auto files = book.sectionFiles();
  for (int session = 0; session < 3; ++session) {
    ChapterRebuilds rebuilds;
    EXPECT_TRUE(entered(book, rebuilds, withStyle()));
    tryShortOfMemory(book);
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
  tryShortOfMemory(book);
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

// A chapter that is there without the style is built again only with it: laid out without it once more it would come
// out the same. Its file is not touched, however often the style does not fit, and though it is the oldest.
TEST(ChapterWithoutStyle, AFileThatLacksOnlyTheStyleIsNotWrittenAnew) {
  Book book("style_only");
  buildShortOfMemory(book, withStyle());
  const auto one = book.sectionFiles();
  ASSERT_EQ(one.size(), 1u);
  const fs::path path = book.sectionPath(one.front());
  const std::string before = bytesOf(path);
  const auto written = fs::last_write_time(path);
  for (uint16_t width = 300; width < 370; width += 10) {
    Section::BuildParams other = pages();
    other.viewportWidth = width;
    ASSERT_TRUE(book.section()->createSectionFile(other, {}, /*skipEviction=*/true));
  }
  const auto files = book.sectionFiles();
  ASSERT_EQ(files.size(), 8u) << "more layouts than a build leaves";
  for (int tries = 0; tries < 2; ++tries) {
    const auto section = book.section();
    ASSERT_TRUE(section->loadSectionFile(withStyle()));
    {
      const HostLargestFreeBlock tight(12 * 1024 - 64);
      EXPECT_FALSE(section->createSectionFile(withStyle(), {}, /*skipEviction=*/false));
    }
    EXPECT_EQ(book.sectionFiles(), files);
    EXPECT_TRUE(bytesOf(path) == before);
    EXPECT_EQ(fs::last_write_time(path), written);
    ASSERT_TRUE(section->loadSectionFile(withStyle()));
    EXPECT_TRUE(section->isEmbeddedStyleFallback());
    EXPECT_EQ(lastWord(*section), "end");
  }
}

// The reader's tries at one entry, each with more memory than the one before.
TEST(ChapterWithoutStyle, TheTriesOfOneEntryKeepWhatTheFirstLeft) {
  Book book("style_tries");
  const auto section = book.section();
  {
    const HostLargestFreeBlock tight(12 * 1024 - 64);
    // A build that fails at its end leaves nothing, and the next must not count on it.
    GfxRenderer::starvedCodepoint = 'e';
    EXPECT_FALSE(section->createSectionFile(withStyle(), {}, /*skipEviction=*/false));
    GfxRenderer::starvedCodepoint = 0;
    EXPECT_FALSE(section->isEmbeddedStyleFallback());
    EXPECT_TRUE(book.sectionFiles().empty());
    EXPECT_TRUE(section->createSectionFile(withStyle(), {}, /*skipEviction=*/false));
    EXPECT_TRUE(section->isEmbeddedStyleFallback());
    const auto files = book.sectionFiles();
    EXPECT_FALSE(section->createSectionFile(withStyle(), {}, /*skipEviction=*/false));
    EXPECT_EQ(book.sectionFiles(), files);
    ASSERT_TRUE(section->loadSectionFile(withStyle()));
    EXPECT_EQ(lastWord(*section), "end");
  }
  EXPECT_TRUE(section->createSectionFile(withStyle(), {}, /*skipEviction=*/false)) << "with room for it";
  EXPECT_FALSE(section->isEmbeddedStyleFallback());
}

// A build never costs the reader pages there were: every kind of file a chapter can have, and every way a build of it
// can come to nothing or to less.
namespace {

enum class There { Nothing, Whole, Lacking, Cut, Plain, PlainLacking, PlainCut };
enum class Short { StyleRefused, Cut, NoGlyphMemory, CardFull, NoSetupMemory, GivenUp };

const char* nameOf(const There there) {
  switch (there) {
    case There::Nothing:
      return "nothing";
    case There::Whole:
      return "whole";
    case There::Lacking:
      return "lacking";
    case There::Cut:
      return "cut";
    case There::Plain:
      return "plain";
    case There::PlainLacking:
      return "plain_lacking";
    case There::PlainCut:
      return "plain_cut";
  }
  return "";
}

const char* nameOf(const Short why) {
  switch (why) {
    case Short::StyleRefused:
      return "style_refused";
    case Short::Cut:
      return "cut";
    case Short::NoGlyphMemory:
      return "no_glyph_memory";
    case Short::CardFull:
      return "card_full";
    case Short::NoSetupMemory:
      return "no_setup_memory";
    case Short::GivenUp:
      return "given_up";
  }
  return "";
}

void putThere(Book& book, const There there) {
  if (there == There::Nothing) return;
  std::optional<HostLargestFreeBlock> tight;
  if (there == There::Plain || there == There::PlainLacking || there == There::PlainCut) tight.emplace(12 * 1024 - 64);
  if (there == There::Cut || there == There::PlainCut) {
    book.buildCut(withStyle());
  } else {
    ASSERT_TRUE(book.section()->createSectionFile(withStyle(), {}, /*skipEviction=*/true));
  }
  if (there == There::Lacking || there == There::PlainLacking) {
    const auto section = book.section();
    ASSERT_TRUE(section->loadSectionFile(withStyle()));
    section->noteUnreadablePage();
  }
}

bool buildShort(Section& section, const Short why) {
  switch (why) {
    case Short::StyleRefused: {
      const HostLargestFreeBlock tight(12 * 1024 - 64);
      return section.createSectionFile(withStyle(), {}, /*skipEviction=*/false);
    }
    case Short::Cut: {
      tableCellTextsLeft() = 0;
      const bool built = section.createSectionFile(withStyle(), {}, /*skipEviction=*/false);
      tableCellTextsLeft() = SIZE_MAX;
      return built;
    }
    case Short::NoGlyphMemory: {
      GfxRenderer::starvedCodepoint = 'e';
      const bool built = section.createSectionFile(withStyle(), {}, /*skipEviction=*/false);
      GfxRenderer::starvedCodepoint = 0;
      return built;
    }
    case Short::CardFull: {
      HalFile::failWritesFrom = 600;
      const bool built = section.createSectionFile(withStyle(), {}, /*skipEviction=*/false);
      HalFile::failWritesFrom = -1;
      return built;
    }
    case Short::NoSetupMemory: {
      sectionSetupFaults().refuseParser = true;
      const bool built = section.createSectionFile(withStyle(), {}, /*skipEviction=*/false);
      sectionSetupFaults().refuseParser = false;
      return built;
    }
    case Short::GivenUp: {
      const host_clock::Ticking tick(1);
      Section::BuildStep step = Section::BuildStep::More;
      while (step == Section::BuildStep::More && section.activeBuildPageCount() == 0) {
        step = section.stepSectionBuild(withStyle(), /*budgetMs=*/1);
      }
      EXPECT_EQ(step, Section::BuildStep::More);
      section.abortSectionBuild();
      return false;
    }
  }
  return false;
}

}  // namespace

TEST(ABuildThatComesToLess, CostsNoPages) {
  for (const There there :
       {There::Whole, There::Lacking, There::Cut, There::Plain, There::PlainLacking, There::PlainCut}) {
    for (const Short why : {Short::StyleRefused, Short::Cut, Short::NoGlyphMemory, Short::CardFull,
                            Short::NoSetupMemory, Short::GivenUp}) {
      const std::string where = std::string(nameOf(there)) + "_" + nameOf(why);
      SCOPED_TRACE(where);
      Book book("less_" + where);
      putThere(book, there);
      const auto files = book.sectionFiles();
      ASSERT_EQ(files.size(), 1u);
      const std::string before = bytesOf(book.sectionPath(files.front()));
      const auto section = book.section();
      ASSERT_TRUE(section->loadSectionFile(withStyle()));
      const uint16_t pagesBefore = section->pageCount;
      const std::string endBefore = lastWord(*section);
      ASSERT_NE(endBefore, "no page");
      section->dropLayout();  // as the reader leaves it for a rebuild

      // Without the style there is room for the rest: more than a cut chapter has, and all of one that lacks something.
      const bool better =
          why == Short::StyleRefused && there != There::Whole && there != There::Lacking && there != There::Plain;
      EXPECT_EQ(buildShort(*section, why), better);
      ASSERT_EQ(book.sectionFiles().size(), 1u) << "one file, and nothing left beside it";
      if (!better) {
        EXPECT_EQ(book.sectionFiles(), files);
        EXPECT_TRUE(bytesOf(book.sectionPath(files.front())) == before);
      }
      const auto later = book.section();
      ASSERT_TRUE(later->loadSectionFile(withStyle()));
      EXPECT_GE(later->pageCount, pagesBefore);
      EXPECT_EQ(lastWord(*later), better ? "end" : endBefore);
    }
  }
}

// The card takes the pages and is full before the tables behind them, or has room for all but the last bytes. The
// header goes into a sector there is, so such a file said that it was whole, and took the good one's place.
TEST(ABuildThatComesToLess, OneShortOfItsTablesTakesNoFilesPlace) {
  Book book("tables");
  const auto section = book.section();
  ASSERT_TRUE(section->createSectionFile(pages(), {}, /*skipEviction=*/true));
  const auto files = book.sectionFiles();
  const fs::path path = book.sectionPath(files.front());
  const std::string before = bytesOf(path);
  const auto size = static_cast<long>(before.size());
  // Down to the copy of the chapter's text, the largest other file of a build: past it only this one has bytes.
  const long others = static_cast<long>(body().size()) + 1024;
  ASSERT_LT(others, size * 3 / 4);
  for (long room = size - 1; room > others; room -= 37) {
    SCOPED_TRACE("room for " + std::to_string(room) + " of " + std::to_string(size) + " bytes");
    HalFile::failWritesFrom = room;
    EXPECT_FALSE(section->createSectionFile(pages(), {}, /*skipEviction=*/false));
    HalFile::failWritesFrom = -1;
    EXPECT_TRUE(section->cardRefused());
    ASSERT_EQ(book.sectionFiles(), files);
    ASSERT_TRUE(bytesOf(path) == before);
  }
  ASSERT_TRUE(section->loadSectionFile(pages()));
  EXPECT_EQ(lastWord(*section), "end");
}

// The first build of a chapter has nothing to fall back on. What it gets is kept, and one that fails leaves nothing.
TEST(ABuildThatComesToLess, LeavesNothingBehindWhereThereWasNoFile) {
  for (const Short why :
       {Short::StyleRefused, Short::Cut, Short::NoGlyphMemory, Short::CardFull, Short::NoSetupMemory, Short::GivenUp}) {
    SCOPED_TRACE(nameOf(why));
    Book book(std::string("first_") + nameOf(why));
    const bool hasPages = why == Short::StyleRefused || why == Short::Cut;
    const auto section = book.section();
    EXPECT_EQ(buildShort(*section, why), hasPages);
    EXPECT_EQ(book.sectionFiles().size(), hasPages ? 1u : 0u);
    EXPECT_EQ(book.section()->loadSectionFile(withStyle()), hasPages);
  }
}

// Whole, but with a table row written as paragraphs: no match for the chapter that has its table, and good enough for
// one that lacks as much.
TEST(ABuildThatComesToLess, OneThatLacksWhatTheFileHasIsNotKept) {
  Book book("lacks_a_table");
  const auto short_ = [&book] {
    const auto section = book.section();
    cellLinesLeft() = 0;
    const bool built = section->createSectionFile(pages(), {}, /*skipEviction=*/false);
    cellLinesLeft() = SIZE_MAX;
    EXPECT_EQ(section->isTableRowDegraded() && built, built);
    return built;
  };
  ASSERT_TRUE(short_()) << "the first one is better than nothing";
  EXPECT_TRUE(short_()) << "no worse than what is there";
  {
    const auto section = book.section();
    ASSERT_TRUE(section->loadSectionFile(pages()));
    ASSERT_TRUE(section->isTableRowDegraded()) << "the fixture must demote a row";
    ASSERT_TRUE(section->createSectionFile(pages(), {}, /*skipEviction=*/false));
    EXPECT_FALSE(section->isTableRowDegraded());
  }
  EXPECT_FALSE(short_());
  const auto later = book.section();
  ASSERT_TRUE(later->loadSectionFile(pages()));
  EXPECT_FALSE(later->isTableRowDegraded());
  EXPECT_EQ(lastWord(*later), "end");
}

// A page that does not load however often it is asked for: the chapter is built again, and until that is done the other
// pages stay.
TEST(ABuildThatComesToLess, AFileWithAPageThatDoesNotLoadIsBuiltAgain) {
  Book book("unreadable_page");
  {
    const auto section = book.section();
    ASSERT_TRUE(section->createSectionFile(pages(), {}, /*skipEviction=*/true));
    section->noteUnreadablePage();
    EXPECT_NE(lastWord(*section), "no page");
  }
  ChapterRebuilds session;
  const auto section = book.section();
  ASSERT_TRUE(section->loadSectionFile(pages()));
  EXPECT_FALSE(section->isTruncatedCache()) << "its other pages are all there";
  EXPECT_TRUE(session.due(*section, 0));
  ASSERT_TRUE(section->createSectionFile(pages(), {}, /*skipEviction=*/false));
  ASSERT_TRUE(section->loadSectionFile(pages()));
  EXPECT_FALSE(session.due(*section, 0));
  ChapterRebuilds next;
  EXPECT_FALSE(next.due(*section, 0));
}

// The look-ahead throws away what came out short: the reader's own build has more memory. Not what took the place of a
// file there was, which is gone.
TEST(ABuildThatComesToLess, WhatTookAFilesPlaceIsNotThrownAway) {
  Book book("discard");
  {
    const auto section = book.section();
    tableCellTextsLeft() = 0;
    ASSERT_TRUE(section->createSectionFile(pages(), {}, /*skipEviction=*/false));
    tableCellTextsLeft() = SIZE_MAX;
    section->discardBuild();
    EXPECT_TRUE(book.sectionFiles().empty());
  }
  const uint16_t cutPages = book.buildCut();
  {
    const auto section = book.section();
    tableCellTextsLeft() = kCellsPerTable;
    ASSERT_TRUE(section->createSectionFile(pages(), {}, /*skipEviction=*/false));
    tableCellTextsLeft() = SIZE_MAX;
    section->discardBuild();
    EXPECT_EQ(section->pageCount, 0);
  }
  const auto later = book.section();
  ASSERT_TRUE(later->loadSectionFile(pages()));
  EXPECT_GT(later->pageCount, cutPages);
}

// A chapter laid out for the first time asks the card for no file of its own: the look through its folder said there is
// none. Where nobody looked, or there is one, it is asked for.
TEST(ABuildThatComesToLess, AFirstBuildAsksForNoFile) {
  Book book("first_costs_nothing");
  std::vector<std::string> asked;
  const auto asks = [&](const Section::BuildParams& p, const bool skipEviction) {
    asked.clear();
    HalStorage::lookUpLog = &asked;
    EXPECT_TRUE(book.section()->createSectionFile(p, {}, skipEviction));
    HalStorage::lookUpLog = nullptr;
    return std::count_if(asked.begin(), asked.end(), [](const std::string& path) {
      const std::string name = fs::path(path).filename().string();
      return name.rfind("0_", 0) == 0;
    });
  };
  EXPECT_EQ(asks(pages(), /*skipEviction=*/false), 0) << "its folder is new";
  Section::BuildParams other = pages();
  other.viewportWidth = 300;
  EXPECT_EQ(asks(other, /*skipEviction=*/false), 0) << "another layout of it is there";
  EXPECT_GT(asks(other, /*skipEviction=*/false), 0);
  other.viewportWidth = 310;
  EXPECT_EQ(asks(other, /*skipEviction=*/true), 1);
}

// The folder's listing broke off, as at a sector the card cannot read: a file may be there all the same.
TEST(ABuildThatComesToLess, AListingCutShortSaysNothingAboutTheFile) {
  Book book("listing_cut");
  const auto section = book.section();
  ASSERT_TRUE(section->createSectionFile(pages(), {}, /*skipEviction=*/true));
  const auto files = book.sectionFiles();
  const std::string folder = Epub::spineCacheDir(book.epub->getCachePath(), 0);
  HalFile::cutListings[folder] = 0;
  GfxRenderer::starvedCodepoint = 'e';
  EXPECT_FALSE(section->createSectionFile(pages(), {}, /*skipEviction=*/false));
  GfxRenderer::starvedCodepoint = 0;
  HalFile::cutListings.clear();
  EXPECT_EQ(book.sectionFiles(), files);
  EXPECT_TRUE(section->loadSectionFile(pages()));
}

// A read or a seek the card refuses while the chapter is loaded says nothing about its file. It was removed as one of
// another layout, and where the build after it failed too, there was nothing left to read.
TEST(ABuildThatComesToLess, AFileTheCardDoesNotGiveIsNotRemoved) {
  Book book("load_error");
  ASSERT_TRUE(book.section()->createSectionFile(pages(), {}, /*skipEviction=*/true));
  const auto files = book.sectionFiles();
  const fs::path path = book.sectionPath(files.front());
  const std::string before = bytesOf(path);
  int refused = 0;
  for (long at = 0; at < static_cast<long>(before.size()); ++at) {
    HalFile::failReadAt = at;
    HalFile::failReadAtTimes = 1;
    const bool loaded = book.section()->loadSectionFile(pages());
    refused += loaded ? 0 : 1;
    ASSERT_EQ(book.sectionFiles(), files) << "a read refused at " << at;
  }
  HalFile::failReadAt = -1;
  HalFile::failReadAtTimes = -1;
  EXPECT_GE(refused, 6) << "the header's version, layout, status, page count and table, and the table itself";

  std::vector<size_t> seeks;
  HalFile::seekLog = &seeks;
  ASSERT_TRUE(book.section()->loadSectionFile(pages()));
  HalFile::seekLog = nullptr;
  ASSERT_FALSE(seeks.empty());
  for (const size_t at : seeks) {
    HalFile::failSeekAt = static_cast<long>(at);
    book.section()->loadSectionFile(pages());
    HalFile::failSeekAt = -1;
    ASSERT_EQ(book.sectionFiles(), files) << "a seek refused to " << at;
  }
  EXPECT_TRUE(bytesOf(path) == before);
  EXPECT_TRUE(book.section()->loadSectionFile(pages()));
}

// One that was read and is wrong goes, as before: another format's, and one that ends in its header or its table.
TEST(ABuildThatComesToLess, AFileThatIsWrongIsRemoved) {
  Book book("wrong_file");
  ASSERT_TRUE(book.section()->createSectionFile(pages(), {}, /*skipEviction=*/true));
  const fs::path path = book.sectionPath(book.sectionFiles().front());
  const std::string whole = bytesOf(path);
  std::string other = whole;
  other[0] = static_cast<char>(other[0] + 1);
  for (const std::string& wrong : {other, std::string(), whole.substr(0, 10), whole.substr(0, whole.size() / 2)}) {
    SCOPED_TRACE(wrong.size());
    std::ofstream(path, std::ios::binary) << wrong;
    EXPECT_FALSE(book.section()->loadSectionFile(pages()));
    EXPECT_TRUE(book.sectionFiles().empty());
  }
}

// A file the card gives nothing of may still be the whole chapter: only a build that is that too takes its place. What
// a lesser one has is shown all the same, from beside it.
TEST(ABuildThatComesToLess, BesideAFileThatCannotBeRead) {
  Book book("unread_file");
  ASSERT_TRUE(book.section()->createSectionFile(pages(), {}, /*skipEviction=*/true));
  const auto files = book.sectionFiles();
  const fs::path path = book.sectionPath(files.front());
  const std::string before = bytesOf(path);

  HalFile::failReadsOf = files.front();
  for (const bool discarded : {true, false}) {
    const auto section = book.section();
    EXPECT_FALSE(section->loadSectionFile(pages()));
    tableCellTextsLeft() = 0;
    EXPECT_TRUE(section->createSectionFile(pages(), {}, /*skipEviction=*/false));
    tableCellTextsLeft() = SIZE_MAX;
    EXPECT_GT(section->pageCount, 2);
    EXPECT_NE(lastWord(*section), "no page");
    EXPECT_EQ(book.sectionFiles().size(), 2u);
    if (discarded) {
      section->discardBuild();
      EXPECT_EQ(book.sectionFiles(), files);
    }
    EXPECT_TRUE(bytesOf(path) == before);
  }
  HalFile::failReadsOf.clear();
  {
    const auto section = book.section();
    ASSERT_TRUE(section->loadSectionFile(pages())) << "the card gives it again";
    EXPECT_EQ(lastWord(*section), "end");
  }
  // For good, that file is worth nothing: the next whole chapter clears it away, and what was left beside it.
  HalFile::failReadsOf = files.front();
  EXPECT_TRUE(book.section()->createSectionFile(pages(), {}, /*skipEviction=*/false));
  HalFile::failReadsOf.clear();
  EXPECT_EQ(book.sectionFiles(), files);
  const auto section = book.section();
  ASSERT_TRUE(section->loadSectionFile(pages()));
  EXPECT_EQ(lastWord(*section), "end");
}

// Every read of the file of this name fails: all of it, or from the table behind its pages on. A chain of clusters that
// ends too early leaves the header readable, which says that the chapter is whole.
class UnreadableFile {
 public:
  UnreadableFile(Book& book, const std::string& file, const Section::BuildParams& params, const bool tableOnly) {
    if (tableOnly) {
      std::vector<size_t> seeks;
      HalFile::seekLog = &seeks;
      EXPECT_TRUE(book.section()->loadSectionFile(params));
      HalFile::seekLog = nullptr;
      // The first place a load goes to.
      if (!seeks.empty()) HalFile::failReadsOfFrom = static_cast<long>(seeks.front());
      EXPECT_GT(HalFile::failReadsOfFrom, 100);
    }
    HalFile::failReadsOf = file;
  }
  ~UnreadableFile() {
    HalFile::failReadsOf.clear();
    HalFile::failReadsOfFrom = 0;
  }
};

// A chain of clusters that ends before the file does makes a file unreadable for good. Up to its next build a chapter
// is read from beside it; then the pages there are take its place, so that it is not laid out at every entry, and a
// build that fails costs none of them.
TEST(ABuildThatComesToLess, AFileThatStaysUnreadableIsGivenUp) {
  for (int round = 0; round < 4; ++round) {
    const bool nextFails = (round & 1) != 0;
    const bool tableOnly = (round & 2) != 0;
    SCOPED_TRACE(round);
    // A comment that never ends: every build of the chapter ends at the same place, and none is whole.
    Book book("unread_for_good_" + std::to_string(round),
              paragraphs("lead", kLeadParagraphs) + "<p>odd<!-- </p>" + paragraphs("tail", kTailParagraphs));
    ASSERT_TRUE(book.section()->createSectionFile(pages(), {}, /*skipEviction=*/true));
    const auto files = book.sectionFiles();
    const UnreadableFile fault(book, files.front(), pages(), tableOnly);
    uint16_t shown = 0;
    {
      const auto first = book.section();
      EXPECT_FALSE(first->loadSectionFile(pages()));
      EXPECT_TRUE(first->createSectionFile(pages(), {}, /*skipEviction=*/false));
      shown = first->pageCount;
      EXPECT_GT(shown, 2);
      EXPECT_EQ(book.sectionFiles().size(), 2u);
    }
    {
      const auto second = book.section();
      EXPECT_FALSE(second->loadSectionFile(pages()));
      sectionSetupFaults().refuseParser = nextFails;
      EXPECT_EQ(second->createSectionFile(pages(), {}, /*skipEviction=*/false), !nextFails);
      sectionSetupFaults().refuseParser = false;
    }
    const auto third = book.section();
    EXPECT_TRUE(third->loadSectionFile(pages())) << "no build at this entry";
    EXPECT_EQ(third->pageCount, shown);
    EXPECT_NE(lastWord(*third), "no page");
    EXPECT_EQ(book.sectionFiles(), files);
  }
}

// The file with the book's style cannot be read, and there is no memory to lay the chapter out with it: the one without
// it is what there is to read, at every entry.
TEST(ABuildThatComesToLess, WithoutTheStyleWhereTheFileWithItCannotBeRead) {
  for (const bool tableOnly : {false, true}) {
    SCOPED_TRACE(tableOnly);
    Book book("styled_unread_" + std::to_string(tableOnly));
    ASSERT_TRUE(book.section()->createSectionFile(withStyle(), {}, /*skipEviction=*/true));
    const auto styled = book.sectionFiles();
    const std::string before = bytesOf(book.sectionPath(styled.front()));
    const UnreadableFile fault(book, styled.front(), withStyle(), tableOnly);
    for (int entry = 0; entry < 3; ++entry) {
      SCOPED_TRACE(entry);
      const auto section = book.section();
      EXPECT_EQ(section->loadSectionFile(withStyle()), entry > 0);
      const HostLargestFreeBlock tight(kNoRoomForStyle);
      EXPECT_EQ(section->createSectionFile(withStyle(), {}, /*skipEviction=*/false), entry == 0);
      const auto later = book.section();
      ASSERT_TRUE(later->loadSectionFile(withStyle()));
      EXPECT_TRUE(later->isEmbeddedStyleFallback());
      EXPECT_EQ(lastWord(*later), "end");
      EXPECT_EQ(book.sectionFiles().size(), 2u);
    }
    EXPECT_TRUE(bytesOf(book.sectionPath(styled.front())) == before);
    // With room for the style again, the chapter has it.
    EXPECT_TRUE(book.section()->createSectionFile(withStyle(), {}, /*skipEviction=*/false));
    const auto later = book.section();
    ASSERT_TRUE(later->loadSectionFile(withStyle()));
    EXPECT_FALSE(later->isEmbeddedStyleFallback());
  }
}

// The new file cannot take its place: the card refuses the first move, the second, or the way back as well.
TEST(ABuildThatComesToLess, OneTheCardDoesNotMoveIsReadWhereItIs) {
  for (const int moves : {0, 1}) {
    SCOPED_TRACE(moves);
    Book book("no_move_" + std::to_string(moves));
    const uint16_t cutPages = book.buildCut();
    const auto files = book.sectionFiles();
    uint16_t whole = 0;
    {
      const auto section = book.section();
      HalStorage::failRenamesAfter = moves;
      EXPECT_TRUE(section->createSectionFile(pages(), {}, /*skipEviction=*/false));
      HalStorage::failRenamesAfter = -1;
      whole = section->pageCount;
      EXPECT_GT(whole, cutPages);
      EXPECT_EQ(lastWord(*section), "end");
    }
    // The next build comes to nothing. What was there before is there still, or, where the replace had begun, the new
    // file has its place.
    const auto later = book.section();
    later->loadSectionFile(pages());
    later->dropLayout();
    sectionSetupFaults().refuseParser = true;
    EXPECT_FALSE(later->createSectionFile(pages(), {}, /*skipEviction=*/false));
    sectionSetupFaults().refuseParser = false;
    EXPECT_EQ(book.sectionFiles(), files);
    ASSERT_TRUE(later->loadSectionFile(pages()));
    EXPECT_EQ(later->pageCount, moves == 0 ? cutPages : whole);
  }
}

// With the book's style and without it a page holds more or less text: the one that got further is not the one with
// more pages.
TEST(ABuildThatComesToLess, OfTwoCutLayoutsTheOneWithMoreTextStays) {
  const auto spaced = [](const char* tag, const int count) {
    std::string out;
    for (int i = 0; i < count; ++i) {
      out += "<p style=\"margin-bottom: 90px\">" + std::string(tag) + std::to_string(i) + "</p>\n";
    }
    return out;
  };
  Book book("more_text", spaced("lead", kLeadParagraphs) + kTable + spaced("tail", 8) + kTable + "<p>end</p>\n");
  const uint16_t styledPages = book.buildCut(withStyle());
  const auto styled = book.sectionFiles();
  const auto section = book.section();
  {
    const HostLargestFreeBlock tight(kNoRoomForStyle);
    tableCellTextsLeft() = kCellsPerTable;
    EXPECT_TRUE(section->createSectionFile(withStyle(), {}, /*skipEviction=*/false));
    tableCellTextsLeft() = SIZE_MAX;
  }
  ASSERT_LT(section->pageCount, styledPages) << "the fixture's style must take more pages for less text";
  EXPECT_EQ(book.sectionFiles().size(), 1u);
  EXPECT_NE(book.sectionFiles(), styled);
  const auto later = book.section();
  ASSERT_TRUE(later->loadSectionFile(withStyle()));
  EXPECT_TRUE(later->isEmbeddedStyleFallback());
  EXPECT_EQ(lastWord(*later).substr(0, 4), "tail");
}

// The reader walked out of the chapter while it was built again, or that build came to less: it is still owed one,
// though it has had its turn. Not where what is there now lacks nothing.
TEST(ChapterRebuildsOwed, UntilABuildHasComeToItsEnd) {
  Book book("owed");
  book.buildCut();
  const auto section = book.section();
  ASSERT_TRUE(section->loadSectionFile(pages()));
  ChapterRebuilds session;
  ASSERT_TRUE(session.due(*section, 5));
  session.owe(5);
  EXPECT_FALSE(session.due(*section, 6) && session.due(*section, 6)) << "another chapter has its own turn, once";
  EXPECT_TRUE(session.due(*section, 5));
  EXPECT_FALSE(session.due(*section, 5)) << "once for each time it is owed";
  session.owe(5);
  session.settled(5);
  EXPECT_FALSE(session.due(*section, 5));
  // The file is marked as tried by then, and is due by its missing end alone.
  ASSERT_TRUE(section->noteCutTry());
  EXPECT_FALSE(ChapterRebuilds().due(*section, 5));
  session.owe(5);
  EXPECT_TRUE(session.due(*section, 5));
  // Another layout of the chapter, and whole.
  ASSERT_TRUE(section->createSectionFile(pages(), {}, /*skipEviction=*/false));
  session.owe(5);
  EXPECT_FALSE(session.due(*section, 5));
}

// The page first, and the build behind it (SecondTry): the file on screen is read on while the chapter is built again,
// and what comes of that waits until the reader turns a page or enters the chapter anew. Whatever happens in between,
// the pages there were are there, and a chapter that could be made whole gets another try.
namespace {

// The chapter as the reader has it on screen.
std::unique_ptr<Section> shownOf(Book& book, const Section::BuildParams& p = pages()) {
  auto shown = book.section();
  EXPECT_TRUE(shown->loadSectionFile(p));
  return shown;
}

std::unique_ptr<Section> tryOf(Book& book) {
  auto tried = book.section();
  tried->holdBeside();
  return tried;
}

bool dueNextTime(Book& book, const Section::BuildParams& p = pages()) {
  ChapterRebuilds next;
  return next.due(*shownOf(book, p), 0);
}

}  // namespace

TEST(ASecondTry, WaitsBesideTheFileThatIsRead) {
  Book book("second_waits");
  const uint16_t cutPages = book.buildCut();
  const auto files = book.sectionFiles();
  auto shown = shownOf(book);
  ASSERT_TRUE(shown->beginTry());
  EXPECT_FALSE(dueNextTime(book)) << "a build that crashes is not begun again at every open";
  auto tried = tryOf(book);
  ASSERT_TRUE(tried->createSectionFile(pages(), {}, /*skipEviction=*/false));
  EXPECT_FALSE(tried->isTruncatedCache());
  const uint16_t whole = tried->pageCount;
  EXPECT_TRUE(SecondTry::better(*tried, *shown));
  const Section::Held held = tried->held();
  EXPECT_EQ(held.spine, 0);
  EXPECT_TRUE(held.moves);
  EXPECT_FALSE(held.drops);
  tried.reset();

  // On screen nothing has changed.
  EXPECT_EQ(shown->pageCount, cutPages);
  EXPECT_NE(lastWord(*shown), "no page");
  EXPECT_NE(lastWord(*shown), "end");
  EXPECT_EQ(shownOf(book)->pageCount, cutPages);

  // The power goes now: the file waits under a name nobody looks for, so the chapter has to be due again.
  shown->takeBackTry();
  EXPECT_TRUE(shown->isCutForHeap());
  EXPECT_TRUE(dueNextTime(book));

  shown.reset();
  ASSERT_TRUE(Section::takePlace(*book.epub, held));
  EXPECT_EQ(book.sectionFiles(), files) << "one file, under the name a later open looks for";
  const auto later = shownOf(book);
  EXPECT_FALSE(later->isTruncatedCache());
  EXPECT_EQ(later->pageCount, whole);
  EXPECT_EQ(lastWord(*later), "end");
}

// The chapter without the book's style, whole, is a file of its own name: there is nothing to move, and the cut one
// with the style, which would be loaded first, goes only when the reader is off it.
TEST(ASecondTry, TheCutFileWithTheStyleGoesOnlyThen) {
  Book book("second_plain");
  const uint16_t cutPages = book.buildCut(withStyle());
  auto shown = shownOf(book, withStyle());
  auto tried = tryOf(book);
  {
    const HostLargestFreeBlock tight(kNoRoomForStyle);
    ASSERT_TRUE(tried->createSectionFile(withStyle(), {}, /*skipEviction=*/false));
  }
  EXPECT_TRUE(SecondTry::better(*tried, *shown));
  const Section::Held held = tried->held();
  EXPECT_FALSE(held.moves);
  EXPECT_TRUE(held.drops);
  tried.reset();
  EXPECT_EQ(shown->pageCount, cutPages);
  EXPECT_NE(lastWord(*shown), "no page");
  EXPECT_EQ(shownOf(book, withStyle())->pageCount, cutPages);
  shown.reset();
  ASSERT_TRUE(Section::takePlace(*book.epub, held));
  EXPECT_EQ(book.sectionFiles().size(), 1u);
  const auto later = shownOf(book, withStyle());
  EXPECT_TRUE(later->isEmbeddedStyleFallback());
  EXPECT_FALSE(later->isTruncatedCache());
  EXPECT_EQ(lastWord(*later), "end");
}

TEST(ASecondTry, ThatComesToNoMoreLeavesNothing) {
  Book book("second_no_more");
  const uint16_t cutPages = book.buildCut();
  const auto files = book.sectionFiles();
  auto shown = shownOf(book);
  ASSERT_TRUE(shown->beginTry());
  auto tried = tryOf(book);
  tableCellTextsLeft() = 0;
  EXPECT_FALSE(tried->createSectionFile(pages(), {}, /*skipEviction=*/false));
  tableCellTextsLeft() = SIZE_MAX;
  EXPECT_LT(tried->held().spine, 0);
  EXPECT_TRUE(Section::takePlace(*book.epub, tried->held())) << "nothing to do";
  tried.reset();
  EXPECT_EQ(book.sectionFiles(), files);
  EXPECT_NE(lastWord(*shown), "no page");
  // That was all the memory there is: the next open does not try again.
  shown->endTry();
  shown.reset();
  EXPECT_FALSE(dueNextTime(book));
  EXPECT_EQ(shownOf(book)->pageCount, cutPages);
}

// A page turn, a press or another screen takes the memory back at any slice. What the build has written so far goes,
// the pages on screen stay, and the chapter is tried again: here, by the look-ahead's next quiet moment, or at the next
// open.
TEST(ASecondTry, InterruptedAnywhereCostsNothing) {
  // Long enough for many slices: a build stops only between two pieces of the chapter's file.
  Book book("second_interrupted", paragraphs("lead", kLeadParagraphs) + kTable + paragraphs("tail", 1500));
  const uint16_t cutPages = book.buildCut();
  const auto files = book.sectionFiles();
  const host_clock::Ticking tick(1);
  auto shown = shownOf(book);
  int interrupted = 0;
  for (int slices = 1; slices < 400; slices = slices * 2 + 1) {
    SCOPED_TRACE(slices);
    ASSERT_TRUE(shown->beginTry());
    auto tried = tryOf(book);
    auto step = Section::BuildStep::More;
    for (int i = 0; i < slices && step == Section::BuildStep::More; ++i) {
      step = tried->stepSectionBuild(pages(), /*budgetMs=*/1);
    }
    if (step != Section::BuildStep::More) break;
    interrupted++;
    tried.reset();
    EXPECT_EQ(book.sectionFiles(), files);
    EXPECT_EQ(shown->pageCount, cutPages);
    EXPECT_NE(lastWord(*shown), "no page");
    shown->takeBackTry();
  }
  EXPECT_GT(interrupted, 2) << "the fixture must take more slices";
  // Left without another word, as when the reader goes to another chapter or closes the book.
  ASSERT_TRUE(shown->beginTry());
  shown.reset();
  EXPECT_TRUE(dueNextTime(book));
  EXPECT_EQ(shownOf(book)->pageCount, cutPages);
}

// The card does not take the mark: the build is not begun, as a crash in it would come back at every open.
TEST(ASecondTry, IsNotBegunWithoutItsMark) {
  Book book("second_no_mark");
  book.buildCut();
  const auto shown = shownOf(book);
  HalFile::failWritesFrom = 0;
  EXPECT_FALSE(shown->beginTry());
  HalFile::failWritesFrom = -1;
  EXPECT_NE(lastWord(*shown), "no page");
  // A chapter that lacks something else has no such mark, and needs none.
  Book plain("second_plain_no_mark");
  buildShortOfMemory(plain, withStyle());
  HalFile::failWritesFrom = 0;
  EXPECT_TRUE(shownOf(plain, withStyle())->beginTry());
  HalFile::failWritesFrom = -1;
}

// The card refuses the move, before it has begun or half-way. The reader then owes the chapter a build and makes it at
// once (settleHeldLayout()): the whole chapter is shown, whether the card moves files again by then or not.
TEST(ASecondTry, ThatTheCardDoesNotMoveIsMadeOnceMore) {
  int books = 0;
  for (const int moves : {0, 1}) {
    for (const bool movesAgain : {true, false}) {
      SCOPED_TRACE(std::to_string(moves) + (movesAgain ? ", then the card moves files again" : ", and none after"));
      Book book("second_no_move_" + std::to_string(books++));
      const uint16_t cutPages = book.buildCut();
      ChapterRebuilds session;
      ASSERT_TRUE(session.due(*shownOf(book), 0));
      auto tried = tryOf(book);
      ASSERT_TRUE(tried->createSectionFile(pages(), {}, /*skipEviction=*/false));
      const uint16_t whole = tried->pageCount;
      const Section::Held held = tried->held();
      tried.reset();
      HalStorage::failRenamesAfter = moves;
      EXPECT_FALSE(Section::takePlace(*book.epub, held));
      HalStorage::failRenamesAfter = movesAgain ? -1 : 0;
      session.owe(0);

      const auto section = book.section();
      const bool there = section->loadSectionFile(pages());
      EXPECT_EQ(there, moves == 0) << "moved half-way, the chapter has no file under its name";
      if (there) {
        EXPECT_EQ(section->pageCount, cutPages);
        EXPECT_TRUE(session.due(*section, 0));
        section->dropLayout();
      }
      EXPECT_TRUE(section->createSectionFile(pages(), {}, /*skipEviction=*/false));
      HalStorage::failRenamesAfter = -1;
      EXPECT_EQ(section->pageCount, whole);
      EXPECT_EQ(lastWord(*section), "end");
      const auto later = shownOf(book);
      EXPECT_TRUE(later->pageCount == whole || dueNextTime(book)) << later->pageCount;
    }
  }
}

// The card does not give the file that is to be replaced, and the new one gets further without being whole. Nobody can
// say which has more of the book, so the new one does not take its place: the chapter is built once more, too.
TEST(ASecondTry, BesideAFileThatCannotBeReadIsMadeOnceMore) {
  Book book("second_unread");
  const uint16_t cutPages = book.buildCut();
  const auto files = book.sectionFiles();
  const fs::path path = book.sectionPath(files.front());
  const std::string before = bytesOf(path);
  ChapterRebuilds session;
  auto shown = shownOf(book);
  ASSERT_TRUE(session.due(*shown, 0));

  HalFile::failReadsOf = files.front();
  auto tried = tryOf(book);
  tableCellTextsLeft() = kCellsPerTable;
  EXPECT_TRUE(tried->createSectionFile(pages(), {}, /*skipEviction=*/false));
  tableCellTextsLeft() = SIZE_MAX;
  EXPECT_TRUE(tried->isTruncatedCache());
  EXPECT_GT(tried->pageCount, cutPages);
  EXPECT_TRUE(SecondTry::better(*tried, *shown));
  const Section::Held held = tried->held();
  EXPECT_EQ(held.spine, 0) << "the reader waits for a layout of this chapter";
  tried.reset();
  shown.reset();
  EXPECT_FALSE(Section::takePlace(*book.epub, held));
  HalFile::failReadsOf.clear();
  EXPECT_TRUE(bytesOf(path) == before);

  session.owe(0);
  const auto section = shownOf(book);
  EXPECT_EQ(section->pageCount, cutPages);
  EXPECT_TRUE(session.due(*section, 0));
  section->dropLayout();
  EXPECT_TRUE(section->createSectionFile(pages(), {}, /*skipEviction=*/false));
  EXPECT_EQ(lastWord(*section), "end");
  EXPECT_EQ(book.sectionFiles(), files);
}

// Moved half-way, and the build after it is broken off as well: its start has put back what there was.
TEST(ASecondTry, MovedHalfWayIsPutBackByTheNextBuildsStart) {
  Book book("second_half_way");
  book.buildCut();
  auto tried = tryOf(book);
  ASSERT_TRUE(tried->createSectionFile(pages(), {}, /*skipEviction=*/false));
  const uint16_t whole = tried->pageCount;
  const Section::Held held = tried->held();
  tried.reset();
  HalStorage::failRenamesAfter = 1;
  EXPECT_FALSE(Section::takePlace(*book.epub, held));
  HalStorage::failRenamesAfter = -1;
  {
    const host_clock::Ticking tick(1);
    EXPECT_EQ(book.section()->stepSectionBuild(pages(), /*budgetMs=*/1), Section::BuildStep::More);
  }
  const auto later = shownOf(book);
  EXPECT_EQ(later->pageCount, whole);
  EXPECT_EQ(lastWord(*later), "end");
}

// A result thrown away takes its own file only.
TEST(ASecondTry, ThrownAwayLeavesTheFileThatIsRead) {
  Book book("second_thrown_away");
  book.buildCut();
  const auto files = book.sectionFiles();
  const auto shown = shownOf(book);
  auto tried = tryOf(book);
  ASSERT_TRUE(tried->createSectionFile(pages(), {}, /*skipEviction=*/false));
  tried->discardBuild();
  tried.reset();
  EXPECT_EQ(book.sectionFiles(), files);
  EXPECT_NE(lastWord(*shown), "no page");
}

// Built twice in one go, as when picture headers are read after the first: the second build's file is the one kept.
TEST(ASecondTry, MadeOnceMoreIsHeldOnce) {
  Book book("second_twice");
  book.buildCut();
  const auto files = book.sectionFiles();
  auto tried = tryOf(book);
  ASSERT_TRUE(tried->createSectionFile(pages(), {}, /*skipEviction=*/false));
  tried->dropLayout();
  ASSERT_TRUE(tried->createSectionFile(pages(), {}, /*skipEviction=*/false));
  const Section::Held held = tried->held();
  EXPECT_TRUE(held.moves);
  tried.reset();
  ASSERT_TRUE(Section::takePlace(*book.epub, held));
  EXPECT_EQ(book.sectionFiles(), files);
  EXPECT_EQ(lastWord(*shownOf(book)), "end");
}

// Which memory it gets, and when it is over.
TEST(ASecondTry, GetsTheMemoryThereIs) {
  using Memory = SecondTry::Memory;
  Book book("second_memory");
  book.buildCut();
  const auto cut = shownOf(book);
  SecondTry owed;
  EXPECT_FALSE(owed.owed(0));
  EXPECT_FALSE(owed.owed(-1));
  owed.owe(3, *cut, /*mayRelease=*/true);
  EXPECT_TRUE(owed.owed(3));
  EXPECT_FALSE(owed.owed(4));
  EXPECT_EQ(owed.memory(), Memory::Released) << "cut short with less, so the most there is";
  owed.ended(/*whole=*/false);
  EXPECT_FALSE(owed.owed(3)) << "there is no more to give";

  owed.owe(3, *cut, /*mayRelease=*/false);
  EXPECT_EQ(owed.memory(), Memory::Lent) << "a board that keeps the buffer";
  EXPECT_FALSE(owed.releaseInstead());
  EXPECT_TRUE(owed.owed(3)) << "it waits";
  owed.ended(/*whole=*/false);
  EXPECT_FALSE(owed.owed(3));

  Book lacking("second_memory_lacking");
  ASSERT_TRUE(lacking.section()->createSectionFile(pages(), {}, /*skipEviction=*/true));
  shownOf(lacking)->noteUnreadablePage();
  const auto shown = shownOf(lacking);
  ASSERT_NE(ChapterRebuilds::lacksOf(*shown), 0);
  owed.owe(3, *shown, /*mayRelease=*/true);
  EXPECT_EQ(owed.memory(), Memory::Lent) << "the buffer that always comes back";
  owed.ended(/*whole=*/false);
  EXPECT_TRUE(owed.owed(3));
  EXPECT_EQ(owed.memory(), Memory::Released);
  owed.ended(/*whole=*/false);
  EXPECT_FALSE(owed.owed(3));
  owed.owe(3, *shown, /*mayRelease=*/true);
  owed.ended(/*whole=*/true);
  EXPECT_FALSE(owed.owed(3));

  // Whole now, against the one with a page that did not load.
  const auto tried = tryOf(lacking);
  ASSERT_TRUE(tried->createSectionFile(pages(), {}, /*skipEviction=*/false));
  EXPECT_TRUE(SecondTry::better(*tried, *shown));
  EXPECT_FALSE(SecondTry::better(*shown, *shown)) << "as much as before is no gain";
}

// Whether the reader's place is on a page the cut file has: only then is there one to show first.
// The display's second buffer as the C3 has it: with the Bluetooth radio, which is asked to give it back.
struct DisplayWithRadio {
  bool atRadio = false;
  bool radioLetsGo = true;
  std::vector<std::string>* steps = nullptr;
  mutable bool home = true;

  bool standingLendHeld() const { return atRadio && !home; }
  bool hasSecondaryBuffer() const { return home; }
  bool reclaimSecondaryBuffer() const {
    steps->push_back("reclaim");
    home = radioLetsGo;
    return home;
  }
};

// While a page turner is connected the radio has the buffer. A try begun without it ran in what was left of the heap,
// came to nothing, and the chapter counted as one that no memory helps.
TEST(ASecondTry, HasTheRadioGiveTheBufferBackFirst) {
  using Memory = SecondTry::Memory;
  using Steps = std::vector<std::string>;
  Book cutBook("second_radio");
  cutBook.buildCut();
  const auto cut = shownOf(cutBook);
  Book lacking("second_radio_lacking");
  ASSERT_TRUE(lacking.section()->createSectionFile(pages(), {}, /*skipEviction=*/true));
  shownOf(lacking)->noteUnreadablePage();
  const auto whole = shownOf(lacking);

  Steps steps;
  const auto showPage = [&steps] { steps.push_back("page"); };
  bool room = true;
  const auto heapForLend = [&steps, &room] {
    steps.push_back("heap");
    return room;
  };

  for (const bool radioLetsGo : {true, false}) {
    SCOPED_TRACE(radioLetsGo ? "the radio stops" : "the radio does not stop");
    DisplayWithRadio display{.atRadio = true, .radioLetsGo = radioLetsGo, .steps = &steps, .home = false};
    SecondTry owed;
    owed.owe(3, *cut, /*mayRelease=*/true);
    steps.clear();
    const auto memory = owed.memoryNow(display, showPage, heapForLend);
    EXPECT_EQ(steps, (Steps{"page", "reclaim"})) << "the block comes home as a copy of the write buffer";
    EXPECT_EQ(memory, radioLetsGo ? std::optional(Memory::Released) : std::nullopt);
    EXPECT_EQ(display.hasSecondaryBuffer(), radioLetsGo) << "or there is nothing to release";
    EXPECT_TRUE(owed.owed(3));

    display.home = false;
    owed.owe(3, *whole, /*mayRelease=*/true);
    steps.clear();
    EXPECT_EQ(owed.memoryNow(display, showPage, heapForLend), radioLetsGo ? std::optional(Memory::Lent) : std::nullopt);
    EXPECT_EQ(steps, radioLetsGo ? (Steps{"page", "reclaim", "heap"}) : (Steps{"page", "reclaim"}))
        << "the heap is asked with the radio's own memory back in it";
    EXPECT_EQ(owed.memory(), Memory::Lent) << "it waits, with nothing given up";
  }

  // No radio: the page made ready in the write buffer stays there.
  DisplayWithRadio display{.steps = &steps};
  SecondTry owed;
  owed.owe(3, *whole, /*mayRelease=*/true);
  steps.clear();
  EXPECT_EQ(owed.memoryNow(display, showPage, heapForLend), std::optional(Memory::Lent));
  EXPECT_EQ(steps, (Steps{"heap"}));
  room = false;
  EXPECT_EQ(owed.memoryNow(display, showPage, heapForLend), std::optional(Memory::Released));
  owed.owe(3, *whole, /*mayRelease=*/false);
  EXPECT_EQ(owed.memoryNow(display, showPage, heapForLend), std::nullopt) << "a board that keeps the buffer waits";
  EXPECT_TRUE(owed.owed(3));
}

TEST(ASecondTry, IsBehindAPageOnlyWhereTheFileHasIt) {
  using Target = EpubNavigationTarget;
  Book book("second_is_in", "<p id=\"early\">here</p>" + paragraphs("lead", kLeadParagraphs) +
                                "<table id=\"refused\">\n<tr><td id=\"cell\">cell</td><td>cell</td></tr>\n</table>\n" +
                                paragraphs("tail", kTailParagraphs) + "<p id=\"late\">there</p>" + kTable);
  const int cutPages = book.buildCut();
  const auto cut = shownOf(book);
  const auto lastStart = cut->getVisibleTextOffsetForPage(static_cast<uint16_t>(cutPages - 1));
  ASSERT_TRUE(lastStart);
  const auto saved = [&](const int page, const int count) {
    Target t = Target::makePage(page);
    t.cachedSpineIdx = 0;
    t.cachedPageCount = count;
    return t;
  };
  EXPECT_TRUE(Target::makePage(0).isIn(*cut, 0)) << "a chapter turned into";
  EXPECT_FALSE(Target::makePage(3).isIn(*cut, 0)) << "a number without its layout";
  EXPECT_TRUE(saved(cutPages - 1, cutPages).isIn(*cut, 0)) << "saved in this very file";
  EXPECT_FALSE(saved(2, cutPages + 30).isIn(*cut, 0));
  EXPECT_FALSE(Target::makeLastPage().isIn(*cut, 0)) << "the chapter's last page is not the cut file's";
  EXPECT_FALSE(Target::makePercent(ProgressPpb::of(1, 2)).isIn(*cut, 0)) << "of all of the chapter";
  EXPECT_TRUE(Target::makeVisibleOffset(*lastStart - 1).isIn(*cut, 0));
  EXPECT_FALSE(Target::makeVisibleOffset(*lastStart + 100000).isIn(*cut, 0)) << "on its last page stands for the rest";
  EXPECT_TRUE(Target::makeAnchor("early").isIn(*cut, 0));
  EXPECT_FALSE(Target::makeAnchor("late").isIn(*cut, 0));
  // Read, but not in the file: that is where the memory ran out.
  EXPECT_FALSE(Target::makeAnchor("refused").isIn(*cut, 0));
  EXPECT_FALSE(Target::makeAnchor("cell").isIn(*cut, 0));

  const auto whole = book.section();
  ASSERT_TRUE(whole->createSectionFile(pages(), {}, /*skipEviction=*/false));
  ASSERT_FALSE(whole->isTruncatedCache());
  EXPECT_TRUE(Target::makeLastPage().isIn(*whole, 0));
  EXPECT_TRUE(Target::makeAnchor("late").isIn(*whole, 0));
  EXPECT_TRUE(Target::makeAnchor("cell").isIn(*whole, 0));
}

// The reader is at the cut file's last page and turns on: into the rest of the chapter, which was not there before. The
// page it lands on starts no later than what is new, and is not one read before it.
TEST(ASecondTry, TheTurnPastTheCutGoesOnWhereItWas) {
  int books = 0;
  for (int lead = kLeadParagraphs; lead < kLeadParagraphs + 16; ++lead) {  // the cut at each height of a page
    SCOPED_TRACE(lead);
    Book book("second_past_" + std::to_string(books++),
              paragraphs("lead", lead) + kTable + paragraphs("tail", kTailParagraphs) + "<p>end</p>\n");
    const int cutPages = book.buildCut();
    auto cut = shownOf(book);
    cut->currentPage = cutPages - 1;
    const auto target = EpubNavigationTarget::turnOffPage(*cut, 0, /*forward=*/true);
    ASSERT_TRUE(target);
    EXPECT_FALSE(target->isIn(*cut, 0)) << "not to be answered by the cut file";
    cut.reset();  // as the reader does: a file that is open does not give up its place

    const auto whole = book.section();
    ASSERT_TRUE(whole->createSectionFile(pages(), {}, /*skipEviction=*/false));
    ASSERT_TRUE(whole->loadSectionFile(pages()));
    ASSERT_FALSE(whole->isTruncatedCache());
    target->resolveInto(*whole, 0);
    const int landed = whole->currentPage;
    // The same layout up to the cut, so the pages before the cut one's last are the same.
    EXPECT_GE(landed, cutPages - 1);
    EXPECT_LE(landed, cutPages);

    EpubNavigationTarget further = *target;
    further.thenPages = 3;
    further.resolveInto(*whole, 0);
    EXPECT_EQ(whole->currentPage, std::min(landed + 3, whole->pageCount - 1));
    further.thenPages = -1000;
    further.resolveInto(*whole, 0);
    EXPECT_EQ(whole->currentPage, 0);
  }
}

// Out of the chapter there is no other layout to turn into.
TEST(ASecondTry, ATurnOutOfTheChapterIsAnOrdinaryOne) {
  Book book("second_out");
  ASSERT_TRUE(book.section()->createSectionFile(pages(), {}, /*skipEviction=*/true));
  const auto whole = shownOf(book);
  EXPECT_FALSE(EpubNavigationTarget::turnOffPage(*whole, 0, /*forward=*/false));
  whole->currentPage = whole->pageCount - 1;
  EXPECT_FALSE(EpubNavigationTarget::turnOffPage(*whole, 0, /*forward=*/true));
  const auto back = EpubNavigationTarget::turnOffPage(*whole, 0, /*forward=*/false);
  ASSERT_TRUE(back);
  EXPECT_TRUE(back->turnsWithin(0));
  EXPECT_FALSE(back->turnsWithin(1));
  EXPECT_EQ(whole->currentPage, whole->pageCount - 1) << "the page on screen stays the current one";
}
