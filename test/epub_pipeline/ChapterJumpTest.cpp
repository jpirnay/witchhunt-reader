// Next Section, Previous Section and the chapter list in a book that is one file: its chapters are places in a file
// that takes seconds to lay out, and the reader does not wait for that to press the key again.
#include <Arduino.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "Epub.h"
#include "Epub/Page.h"
#include "Epub/Section.h"
#include "Epub/parsers/ChapterHtmlSlimParser.h"
#include "GfxRenderer.h"
#include "StoredZipWriter.h"
#include "src/activities/reader/ChapterJump.h"

namespace fs = std::filesystem;
using Kind = EpubNavigationTarget::Kind;

namespace {

constexpr int kFront = 0;  // the files
constexpr int kAll = 1;
constexpr int kEnd = 2;
constexpr int kChapters = 6;
constexpr int kFirst = 1;  // the contents: Front, the six chapters, one of no file, End
constexpr int kLast = kFirst + kChapters - 1;
constexpr int kNoFile = kLast + 1;
constexpr int kAfter = kNoFile + 1;

std::string document(const std::string& body) {
  return "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>C"
         "</title></head><body>" +
         body + "</body></html>\n";
}

std::string chapter(const int number) {
  std::string body = "<h1 id=\"c" + std::to_string(number) + "\">Chapter " + std::to_string(number) + "</h1>";
  for (int i = 0; i < 200; ++i) body += "<p>It rained on the town, and on the hills behind it, all day long.</p>\n";
  return body;
}

struct ChapterJumpTest : testing::Test {
  fs::path work;
  GfxRenderer renderer;
  std::shared_ptr<Epub> epub;

  // The reader, as EpubReaderActivity keeps it.
  int spine = kAll;
  std::unique_ptr<Section> section;
  EpubNavigationTarget target;
  bool restToCome = false;

  void SetUp() override {
    work = fs::temp_directory_path() / ("chapter_jump_" + std::to_string(getpid()) + "_" +
                                        testing::UnitTest::GetInstance()->current_test_info()->name());
    fs::remove_all(work);
    fs::create_directories(work);
    std::vector<std::pair<std::string, std::string>> contents = {{"front.xhtml", "Front"}};
    for (int i = 0; i < kChapters; ++i) {
      contents.push_back({"all.xhtml#c" + std::to_string(i), "Chapter " + std::to_string(i)});
    }
    contents.push_back({"not-in-this-sample.xhtml", "Not here"});
    contents.push_back({"end.xhtml", "End"});
    open(contents);
  }
  void TearDown() override {
    section.reset();
    epub.reset();
    std::error_code ec;  // Windows keeps a just-closed file busy for a moment; a leftover temp dir is harmless
    fs::remove_all(work, ec);
  }

  void open(const std::vector<std::pair<std::string, std::string>>& contents, std::string all = "") {
    test_zip::StoredZipWriter zip;
    zip.add("mimetype", "application/epub+zip");
    zip.add("META-INF/container.xml",
            "<?xml version=\"1.0\"?>\n<container version=\"1.0\" "
            "xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\"><rootfiles><rootfile full-path=\"content.opf\" "
            "media-type=\"application/oebps-package+xml\"/></rootfiles></container>\n");
    zip.add(
        "content.opf",
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\" "
        "unique-identifier=\"id\"><metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:identifier id=\"id\">"
        "jump</dc:identifier><dc:title>Jump</dc:title><dc:language>en</dc:language></metadata><manifest>"
        "<item id=\"nav\" href=\"nav.xhtml\" properties=\"nav\" media-type=\"application/xhtml+xml\"/>"
        "<item id=\"f\" href=\"front.xhtml\" media-type=\"application/xhtml+xml\"/>"
        "<item id=\"a\" href=\"all.xhtml\" media-type=\"application/xhtml+xml\"/>"
        "<item id=\"e\" href=\"end.xhtml\" media-type=\"application/xhtml+xml\"/></manifest>"
        "<spine><itemref idref=\"f\"/><itemref idref=\"a\"/><itemref idref=\"e\"/></spine></package>\n");
    std::string nav;
    for (const auto& [href, title] : contents) nav += "<li><a href=\"" + href + "\">" + title + "</a></li>";
    zip.add("nav.xhtml",
            document("<nav epub:type=\"toc\" xmlns:epub=\"http://www.idpf.org/2007/ops\"><ol>" + nav + "</ol></nav>"));
    if (all.empty()) {
      for (int i = 0; i < kChapters; ++i) all += chapter(i);
    }
    zip.add("front.xhtml", document("<p>Front.</p>"));
    zip.add("all.xhtml", document(all));
    zip.add("end.xhtml", document("<p>End.</p>"));
    const std::string path = (work / ("book" + std::to_string(contents.size()) + ".epub")).generic_string();
    zip.write(path);
    epub = std::make_shared<Epub>(path, (work / "cache").string());
    ASSERT_TRUE(epub->load(true));
    epub->setupCacheDir();
    ASSERT_EQ(epub->getTocItemsCount(), static_cast<int>(contents.size()));
  }

  static Section::BuildParams params() {
    Section::BuildParams p;
    p.fontId = 1;
    p.viewportWidth = 460;
    p.viewportHeight = 760;
    p.embeddedStyle = false;
    return p;
  }

  // EpubReaderActivity::jumpToChapter.
  void go(const ChapterJump& jump) {
    target = jump.target;
    if (!jump.staysInSection) {
      spine = jump.spine;
      section.reset();
      return;
    }
    if (!jump.page) return;
    section->currentPage = *jump.page;
    target = EpubNavigationTarget::makePage(*jump.page);
  }
  // Next Section or Previous Section. False when the press does nothing.
  bool press(const bool forward) {
    const auto entry = ChapterJump::entryAt(*epub, spine, section.get(), target);
    if (!entry) return false;
    const auto jump = ChapterJump::toNeighbour(*epub, spine, section.get(), target, *entry, forward, restToCome);
    if (jump) go(*jump);
    return jump.has_value();
  }
  // Lays the reader's file out in slices, as stepCurrentSectionBuild does, until `enough` or the end.
  void layOut(const std::function<bool()>& enough = [] { return false; }) {
    if (!section) section = std::make_unique<Section>(epub, spine, renderer);
    const host_clock::Ticking tick(1);
    for (int i = 0; i < 200000; ++i) {
      const auto step = section->stepSectionBuild(params(), /*budgetMs=*/1, {}, /*skipEviction=*/true);
      ASSERT_NE(step, Section::BuildStep::Failed);
      if (step == Section::BuildStep::Done) {
        if (target.kind == Kind::Page && !target.ofAnotherLayout() && section->currentPage >= section->pageCount) {
          ++spine;  // turned past the end meanwhile
          section.reset();
          target = EpubNavigationTarget::makePage(0);
          return;
        }
        target.resolveInto(*section, spine);
        target = EpubNavigationTarget::makePage(section->currentPage);
        return;
      }
      if (target.kind == Kind::TocIndex) {
        if (const auto page = section->activeBuildPageForTocIndex(target.tocIndex)) {
          section->currentPage = *page;
          target = EpubNavigationTarget::makePage(*page);
        }
      }
      if (enough()) return;
    }
    FAIL() << "the layout does not end";
  }
  // The file is being laid out, and the reader on its first page.
  void openAll() {
    spine = kAll;
    section.reset();
    target = EpubNavigationTarget::makePage(0);
    layOut([this] { return section->activeBuildPageCount() > 1; });
    ASSERT_TRUE(section->hasActiveBuild());
    ASSERT_FALSE(section->activeBuildPageForTocIndex(kFirst + 1)) << "fixture: the second chapter is still to come";
  }
  int chapterShown() const { return section->getTocIndexForPage(section->currentPage); }

  // The reader's file as a build leaves it that ran out of memory at a table in Chapter 2, loaded again.
  void openCut(const std::vector<std::pair<std::string, std::string>>& contents) {
    std::string all =
        chapter(0) + chapter(1) + chapter(2) + "<table id=\"t\"><tr><td>cell</td><td>cell</td></tr></table>";
    for (int i = 3; i < kChapters; ++i) all += chapter(i);
    ASSERT_NO_FATAL_FAILURE(open(contents, all));
    spine = kAll;
    section = std::make_unique<Section>(epub, spine, renderer);
    tableCellTextsLeft() = 0;
    const bool built = section->createSectionFile(params(), {}, /*skipEviction=*/true);
    tableCellTextsLeft() = SIZE_MAX;
    ASSERT_TRUE(built);
    section = std::make_unique<Section>(epub, spine, renderer);
    ASSERT_TRUE(section->loadSectionFile(params()));
    ASSERT_TRUE(section->isTruncatedCache());
    section->currentPage = 0;
    target = EpubNavigationTarget::makePage(0);
  }
  // The words of each page, those of its tables too.
  std::vector<std::string> wordsOfPages() {
    std::vector<std::string> shown;
    for (section->currentPage = 0; section->currentPage < section->pageCount; ++section->currentPage) {
      std::string words;
      const auto add = [&words](const auto& line) {
        for (uint16_t w = 0; line && w < line->wordCount(); ++w) words += std::string(line->wordText(w)) + " ";
      };
      const auto page = section->loadPageFromSectionFile();
      EXPECT_TRUE(page);
      if (!page) return shown;
      for (const auto& element : page->elements) {
        if (element->getTag() == TAG_PageLine) add(static_cast<const PageLine&>(*element).getBlock());
        if (element->getTag() != TAG_PageTable) continue;
        for (const auto& row : static_cast<const PageTableFragment&>(*element).getRows()) {
          for (const auto& cell : row.cells) {
            for (const auto& line : cell.lines) add(line);
          }
        }
      }
      shown.push_back(std::move(words));
    }
    return shown;
  }
  // In the cut file the id "m<n>" is on the page that shows "m<n>x", or on the one behind the last where none does.
  // How many ids there are of either kind.
  std::pair<int, int> expectIdsWhereTheirTextIs(const int count) {
    EXPECT_TRUE(section->isTruncatedCache());
    const auto shown = wordsOfPages();
    std::pair<int, int> onPagesAndBehind;
    for (int i = 0; i < count; ++i) {
      const std::string id = "m" + std::to_string(i);
      const auto page = section->getPageForAnchor(id);
      if (!page) continue;  // not read
      const auto at = std::find_if(shown.begin(), shown.end(),
                                   [&](const std::string& words) { return words.find(id + "x") != std::string::npos; });
      EXPECT_EQ(*page, at - shown.begin()) << id;
      ++(at == shown.end() ? onPagesAndBehind.second : onPagesAndBehind.first);
    }
    return onPagesAndBehind;
  }
  // The reader's file, laid out with no page to be had behind the first `pages`.
  void layOutPages(const size_t pages) {
    if (section) section->clearCache();  // a cut file does not take the place of a longer one
    section = std::make_unique<Section>(epub, kAll, renderer);
    pagesLeft() = pages;
    const bool built = section->createSectionFile(params(), {}, /*skipEviction=*/true);
    pagesLeft() = SIZE_MAX;
    ASSERT_TRUE(built);
    ASSERT_EQ(section->pageCount, pages);
  }
  // Its second layout ends at the same place, and nothing is to come any more: the file there was is loaded.
  void layOutToNoAvail() {
    section = std::make_unique<Section>(epub, spine, renderer);
    tableCellTextsLeft() = 0;
    const bool better = section->createSectionFile(params(), {}, /*skipEviction=*/true);
    tableCellTextsLeft() = SIZE_MAX;
    ASSERT_FALSE(better);
    section = std::make_unique<Section>(epub, spine, renderer);
    ASSERT_TRUE(section->loadSectionFile(params()));
    ASSERT_TRUE(section->isTruncatedCache());
    target.resolveInto(*section, spine);
    target = EpubNavigationTarget::makePage(section->currentPage);
    restToCome = false;
  }
};

}  // namespace

TEST_F(ChapterJumpTest, EachPressGoesOnFromTheChapterPressedForWhileTheFileIsLaidOut) {
  openAll();
  const Section* const laidOut = section.get();
  ASSERT_TRUE(press(true));
  ASSERT_TRUE(press(true));
  EXPECT_EQ(section.get(), laidOut) << "the layout goes on, from where it is";
  EXPECT_EQ(ChapterJump::entryAt(*epub, spine, section.get(), target), kFirst + 2);
  layOut();
  EXPECT_EQ(spine, kAll);
  EXPECT_EQ(chapterShown(), kFirst + 2);
  EXPECT_EQ(section->currentPage, section->getPageForTocIndex(kFirst + 2));
}

// The last of a file's chapters goes on in a file the contents do not name: that one is named after it, and the steps
// go from it. They went from the file's first chapter, back into the file before.
TEST_F(ChapterJumpTest, AFileWithoutAnEntryBelongsToTheLastChapterOfTheOneBefore) {
  open({{"front.xhtml", "Front"},
        {"all.xhtml#c0", "Chapter 0"},
        {"all.xhtml#c1", "Chapter 1"},
        {"all.xhtml#c2", "Chapter 2"}},
       chapter(0) + chapter(1) + chapter(2));
  const auto atTheEnd = [this] {
    spine = kEnd;
    section.reset();
    target = EpubNavigationTarget::makePage(0);
  };
  for (const bool laidOut : {false, true}) {
    SCOPED_TRACE(laidOut ? "laid out" : "not loaded");
    atTheEnd();
    if (laidOut) layOut();
    EXPECT_EQ(ChapterJump::entryAt(*epub, spine, section.get(), target), 3);
    ASSERT_TRUE(press(false));
    EXPECT_EQ(spine, kAll);
    EXPECT_EQ(target.tocIndex, 2);
    atTheEnd();
    if (laidOut) layOut();
    ASSERT_TRUE(press(true));
    EXPECT_EQ(spine, epub->getSpineItemsCount()) << "no chapter follows: the end of the book";
  }
}

TEST_F(ChapterJumpTest, EachPressGoesOnBeforeTheFileIsLoaded) {
  spine = kFront;
  section = std::make_unique<Section>(epub, spine, renderer);
  ASSERT_TRUE(section->createSectionFile(params(), {}, /*skipEviction=*/true));
  ASSERT_TRUE(press(true));
  EXPECT_FALSE(section);
  ASSERT_TRUE(press(true));
  ASSERT_TRUE(press(true));
  ASSERT_TRUE(press(false));
  layOut();
  EXPECT_EQ(spine, kAll);
  EXPECT_EQ(chapterShown(), kFirst + 1);
}

// Until the layout has the page jumped to, a sync has no place to send: the section stands on the page jumped from, or
// on the chapter's first, and that one went to the server.
TEST_F(ChapterJumpTest, ASyncHasNoPlaceBeforeTheLayoutComesToIt) {
  const auto isKnown = [this] {
    return target.placeKept(spine) || target.isOnBuiltPage(section ? section->activeBuildPageCount() : 0);
  };
  openAll();
  EXPECT_TRUE(isKnown()) << "the page being read";
  ASSERT_TRUE(press(true));
  ASSERT_TRUE(press(true));
  int slicesBefore = 0;
  layOut([&] {
    if (isKnown()) return true;
    ++slicesBefore;
    return false;
  });
  ASSERT_TRUE(section->hasActiveBuild()) << "fixture: more chapters follow";
  EXPECT_GT(slicesBefore, 1);
  const int page = section->currentPage;
  ASSERT_LT(page, section->activeBuildPageCount());
  const auto sent = section->activeBuildVisibleOffsetForPage(static_cast<uint16_t>(page));
  layOut();
  EXPECT_EQ(page, section->getPageForTocIndex(kFirst + 2));
  ASSERT_TRUE(sent);
  EXPECT_GT(*sent, 0u);
  EXPECT_EQ(sent, section->getVisibleTextOffsetForPage(static_cast<uint16_t>(page)));

  // Nor before the layout begins, but for the chapter's start.
  section.reset();
  target = EpubNavigationTarget::makeTocIndex(kFirst + 2);
  EXPECT_FALSE(isKnown());
  target = EpubNavigationTarget::makeAnchor("c2");
  EXPECT_FALSE(isKnown());
  target = EpubNavigationTarget::makePage(4);
  EXPECT_FALSE(isKnown());
  target = EpubNavigationTarget::makePage(0);
  EXPECT_TRUE(isKnown());
}

// Back into the chapter before, not laid out yet: its last page is its end, whatever number that will have.
TEST_F(ChapterJumpTest, TheLastPageOfAChapterIsSyncedAsItsEnd) {
  target = EpubNavigationTarget::makeLastPage();
  const auto sent = target.placeKept(kAll);
  const auto saved = target.placeToSave(kAll, nullptr);
  ASSERT_TRUE(sent);
  ASSERT_TRUE(saved);
  EXPECT_EQ(sent->page, saved->page);
  EXPECT_EQ(sent->pageCount, saved->pageCount);
  EXPECT_EQ(sent->page, sent->pageCount - 1);
}

TEST_F(ChapterJumpTest, ThePressBackTakesTheOneOnBack) {
  openAll();
  ASSERT_TRUE(press(true));
  ASSERT_TRUE(press(true));
  ASSERT_TRUE(press(false));
  EXPECT_EQ(ChapterJump::entryAt(*epub, spine, section.get(), target), kFirst + 1);
  ASSERT_TRUE(press(false));
  EXPECT_EQ(target.kind, Kind::Page) << "the first chapter is there already";
  EXPECT_EQ(section->currentPage, 0);
  layOut();
  EXPECT_EQ(section->currentPage, 0);
}

TEST_F(ChapterJumpTest, ToAChapterTheLayoutHasAtOnce) {
  openAll();
  layOut([this] { return section->activeBuildPageForTocIndex(kFirst + 3).has_value(); });
  ASSERT_TRUE(section->hasActiveBuild());
  const auto jump = ChapterJump::toEntry(*epub, spine, section.get(), kFirst + 2);
  ASSERT_TRUE(jump.page);
  go(jump);
  EXPECT_EQ(chapterShown(), kFirst + 2);
  layOut();
  EXPECT_EQ(section->currentPage, section->getPageForTocIndex(kFirst + 2));
}

// The page a chapter begins on is known before it is finished, and the jump goes there at once. A press then did
// nothing.
TEST_F(ChapterJumpTest, APressGoesOnFromAChapterWhosePageIsNotFinished) {
  openAll();
  int unfinished = 0;
  for (int entry = kFirst + 1; entry < kLast; ++entry) {
    layOut([&] { return section->activeBuildPageForTocIndex(entry).has_value(); });
    ASSERT_TRUE(section->hasActiveBuild());
    const auto jump = ChapterJump::toEntry(*epub, spine, section.get(), entry);
    ASSERT_TRUE(jump.page);
    if (*jump.page < section->activeBuildPageCount()) continue;
    ++unfinished;
    go(jump);
    EXPECT_EQ(ChapterJump::entryAt(*epub, spine, section.get(), target), entry);
    ASSERT_TRUE(press(true));
    EXPECT_EQ(target.tocIndex, entry + 1);
    ASSERT_TRUE(press(false));
    EXPECT_EQ(ChapterJump::entryAt(*epub, spine, section.get(), target), entry);
  }
  EXPECT_GT(unfinished, 0) << "fixture: no chapter begins on the page being laid out";
}

// A place in the text, as after a change of size or orientation: which chapter it is in, only the layout can tell. The
// press led on from the file's first chapter.
TEST_F(ChapterJumpTest, NoStepFromAChapterThatIsNotKnown) {
  openAll();
  target = EpubNavigationTarget::makeVisibleOffset(9000);
  EXPECT_FALSE(press(true));
  EXPECT_FALSE(press(false));
  target = EpubNavigationTarget::makePage(500);
  section->currentPage = 500;
  EXPECT_FALSE(press(true));
  // Where the file is one chapter, it is that one.
  spine = kEnd;
  section.reset();
  target = EpubNavigationTarget::makeVisibleOffset(2);
  ASSERT_TRUE(press(false));
  EXPECT_EQ(spine, kAll);
  EXPECT_EQ(target.tocIndex, kLast);
}

// Turned back into the file from the one after it.
TEST_F(ChapterJumpTest, FromTheLastPageStillToComeItIsTheLastChapter) {
  openAll();
  target = EpubNavigationTarget::makeLastPage();
  ASSERT_TRUE(press(false));
  EXPECT_EQ(target.kind, Kind::TocIndex);
  EXPECT_EQ(target.tocIndex, kLast - 1);
  target = EpubNavigationTarget::makeLastPage();
  ASSERT_TRUE(press(true));
  EXPECT_EQ(spine, kEnd);
}

// It counted as the first file of the book, and the step led there.
TEST_F(ChapterJumpTest, AnEntryThatNamesNoFileIsPassed) {
  EXPECT_EQ(epub->getSpineIndexForTocIndex(kNoFile), -1);
  spine = kAll;
  target = EpubNavigationTarget::makeLastPage();
  layOut();
  section->currentPage = section->pageCount - 1;
  ASSERT_EQ(chapterShown(), kLast);
  ASSERT_TRUE(press(true));
  EXPECT_EQ(spine, kEnd);
  EXPECT_EQ(target.tocIndex, kAfter);
  ASSERT_TRUE(press(false));
  EXPECT_EQ(spine, kAll);
  EXPECT_EQ(target.tocIndex, kLast);
}

TEST_F(ChapterJumpTest, PastTheLastChapterIsTheEndOfTheBook) {
  spine = kEnd;
  target = EpubNavigationTarget::makePage(0);
  ASSERT_TRUE(press(true));
  EXPECT_EQ(spine, epub->getSpineItemsCount());
}

// A part and its first chapter often name the same place. The second of them stood for the start of the file.
TEST_F(ChapterJumpTest, TwoEntriesOfOnePlaceBothLeadThere) {
  open({{"all.xhtml#c0", "Chapter 0"},
        {"all.xhtml#c2", "Part Two"},
        {"all.xhtml#c2", "Chapter 2"},
        {"all.xhtml#c3", "Chapter 3"},
        {"end.xhtml", "End"}});
  spine = kAll;
  target = EpubNavigationTarget::makePage(0);
  std::vector<int> named;
  layOut([&] {
    for (int page = static_cast<int>(named.size()); page < section->activeBuildPageCount(); ++page) {
      named.push_back(section->getTocIndexForPage(page));
    }
    return false;
  });
  ASSERT_TRUE(section->getPageForTocIndex(1));
  EXPECT_GT(*section->getPageForTocIndex(1), 0);
  EXPECT_EQ(section->getPageForTocIndex(2), section->getPageForTocIndex(1));
  EXPECT_EQ(section->getTocIndexForPage(0), 0);
  ASSERT_GT(named.size(), 3u);
  for (size_t page = 0; page < named.size(); ++page) {
    EXPECT_EQ(named[page], section->getTocIndexForPage(static_cast<int>(page))) << "page " << page;
  }
}

// The contents list names places in any order, and one the file does not have. That one stood for the file's first
// page: the pages there had its name, and Next Section from it led past the chapters before it.
TEST_F(ChapterJumpTest, APlaceTheFileDoesNotHave) {
  open({{"all.xhtml#c0", "Chapter 0"},
        {"all.xhtml#c1", "Chapter 1"},
        {"all.xhtml#nowhere", "Nowhere"},
        {"all.xhtml#c2", "Chapter 2"},
        {"end.xhtml", "End"}});
  spine = kAll;
  target = EpubNavigationTarget::makePage(0);
  layOut();
  EXPECT_EQ(chapterShown(), 0);
  EXPECT_FALSE(section->getPageForTocIndex(2));
  for (const int chapter : {1, 3}) {
    ASSERT_TRUE(press(true));
    EXPECT_EQ(chapterShown(), chapter);
    EXPECT_EQ(section->currentPage, section->getPageForTocIndex(chapter));
  }
  ASSERT_TRUE(press(false));
  EXPECT_EQ(chapterShown(), 1);
  // From the chapter list it opens the file, as there is no better place.
  go(ChapterJump::toEntry(*epub, spine, section.get(), 2));
  EXPECT_EQ(spine, kAll);
  layOut();
  EXPECT_EQ(section->currentPage, 0);
}

TEST_F(ChapterJumpTest, APlaceTheFileDoesNotHaveWhileItIsLaidOut) {
  open({{"all.xhtml#c0", "Chapter 0"},
        {"all.xhtml#c1", "Chapter 1"},
        {"all.xhtml#nowhere", "Nowhere"},
        {"all.xhtml#c2", "Chapter 2"},
        {"end.xhtml", "End"}});
  spine = kAll;
  target = EpubNavigationTarget::makePage(0);
  layOut([this] { return section->activeBuildPageForTocIndex(1).has_value(); });
  ASSERT_TRUE(section->hasActiveBuild());
  ASSERT_TRUE(press(true));
  const int at = section->currentPage;
  EXPECT_GT(at, 0);
  ASSERT_TRUE(press(true));
  EXPECT_EQ(target.tocIndex, 2);
  layOut();
  EXPECT_EQ(section->currentPage, at) << "the build ended without it: the reader stays";
  EXPECT_EQ(chapterShown(), 1);
}

TEST_F(ChapterJumpTest, ChaptersOutOfOrderAreSteppedThroughAsTheyStandInTheFile) {
  open({{"all.xhtml#c0", "Chapter 0"},
        {"all.xhtml#c3", "Chapter 3"},
        {"all.xhtml#c1", "Chapter 1"},
        {"end.xhtml", "End"}});
  spine = kAll;
  target = EpubNavigationTarget::makePage(0);
  layOut();
  for (const int chapter : {2, 1}) {
    ASSERT_TRUE(press(true));
    EXPECT_EQ(chapterShown(), chapter);
  }
  ASSERT_TRUE(press(true));
  EXPECT_EQ(spine, kEnd);
  EXPECT_EQ(target.tocIndex, 3);
}

// What the file has before the place its first entry names: a title page, a preface. Next Section from there passed
// that first chapter.
TEST_F(ChapterJumpTest, FromAPageBeforeTheFilesFirstChapterToThatChapter) {
  open({{"front.xhtml", "Front"}, {"all.xhtml#c2", "Chapter 2"}, {"all.xhtml#c3", "Chapter 3"}, {"end.xhtml", "End"}});
  const auto stepThrough = [this] {
    ASSERT_TRUE(press(true));
    layOut();
    EXPECT_GT(section->currentPage, 0);
    EXPECT_EQ(section->currentPage, section->getPageForTocIndex(1));
    ASSERT_TRUE(press(true));
    EXPECT_EQ(section->currentPage, section->getPageForTocIndex(2));
  };
  spine = kAll;
  target = EpubNavigationTarget::makePage(0);
  layOut([this] { return section->activeBuildPageCount() > 1; });
  ASSERT_TRUE(section->hasActiveBuild());
  ASSERT_FALSE(section->activeBuildPageForTocIndex(1)) << "fixture: the build has not come to the first chapter";
  {
    SCOPED_TRACE("while it is laid out");
    ASSERT_NO_FATAL_FAILURE(stepThrough());
  }
  section->currentPage = 1;
  target = EpubNavigationTarget::makePage(1);
  {
    SCOPED_TRACE("laid out");
    ASSERT_NO_FATAL_FAILURE(stepThrough());
  }
  section->currentPage = 1;
  target = EpubNavigationTarget::makePage(1);
  ASSERT_TRUE(press(false));
  EXPECT_EQ(spine, kFront);
}

// More ids behind the last text than wait for a line at once, the place of a contents entry among them. That entry
// begins a page, and those over the number were kept with it, though nothing came on it: Next Section said "Out of
// bounds", and pressed while the file was laid out it led into the next one. The others were on the last page all
// along.
TEST_F(ChapterJumpTest, APlaceBehindTheLastTextIsOnTheLastPage) {
  constexpr int kIds = 20;
  const auto idOf = [](const int i) { return i == kIds - 2 ? std::string("c1") : "n" + std::to_string(i); };
  std::string ids;
  for (int i = 0; i < kIds; ++i) ids += "<a id=\"" + idOf(i) + "\"></a>";
  open({{"front.xhtml", "Front"}, {"all.xhtml#c0", "Chapter 0"}, {"all.xhtml#c1", "Notes"}, {"end.xhtml", "End"}},
       chapter(0) + ids + "<p></p>");
  for (const bool whileLaidOut : {true, false}) {
    SCOPED_TRACE(whileLaidOut ? "while it is laid out" : "laid out");
    spine = kAll;
    section.reset();
    target = EpubNavigationTarget::makePage(0);
    layOut([&] { return whileLaidOut && section->activeBuildPageCount() > 1; });
    ASSERT_EQ(section->hasActiveBuild(), whileLaidOut);
    ASSERT_TRUE(press(true));
    if (whileLaidOut) layOut();
    ASSERT_EQ(spine, kAll);
    const int last = section->pageCount - 1;
    EXPECT_EQ(section->currentPage, last);
    EXPECT_EQ(chapterShown(), 2);
    for (int i = 0; i < kIds; ++i) EXPECT_EQ(section->getPageForAnchor(idOf(i)), last) << idOf(i);
    ASSERT_TRUE(press(true));
    EXPECT_EQ(spine, kEnd);
  }
}

// A step while the file is laid out passes the entries that share the page the reader is at.
TEST_F(ChapterJumpTest, EntriesOfOnePlaceAreOneStepWhileTheFileIsLaidOut) {
  open({{"all.xhtml#c0", "Part One"},
        {"all.xhtml#c0", "Chapter 0"},
        {"all.xhtml#c1", "Part Two"},
        {"all.xhtml#c1", "Chapter 1"},
        {"all.xhtml#c2", "Chapter 2"},
        {"end.xhtml", "End"}});
  spine = kAll;
  target = EpubNavigationTarget::makePage(0);
  layOut([this] { return section->activeBuildPageForTocIndex(2).has_value(); });
  ASSERT_TRUE(section->hasActiveBuild());
  // From the chapter list: the part, whose chapter begins on the same page.
  go(ChapterJump::toEntry(*epub, spine, section.get(), 2));
  const int at = section->currentPage;
  target = EpubNavigationTarget::makeTocIndex(2);
  ASSERT_TRUE(press(true));
  EXPECT_EQ(target.tocIndex, 4);
  EXPECT_NE(section->currentPage, 0);
  EXPECT_EQ(section->currentPage, at);
}

// No heap for the pages of a file's chapters: a step would start from the wrong one, but a jump from the chapter list
// still finds its page, on the card.
TEST_F(ChapterJumpTest, WithoutRoomForTheChaptersOnlyTheListLeadsToOne) {
  spine = kAll;
  target = EpubNavigationTarget::makePage(0);
  layOut();
  const auto third = section->getPageForTocIndex(kFirst + 3);
  ASSERT_TRUE(third);
  section = std::make_unique<Section>(epub, spine, renderer);
  {
    const HostLargestFreeBlock small(16);
    ASSERT_TRUE(section->loadSectionFile(params()));
  }
  ASSERT_FALSE(section->getPageForTocIndex(kFirst + 3)) << "fixture: there was room";
  EXPECT_FALSE(press(true));
  go(ChapterJump::toEntry(*epub, spine, section.get(), kFirst + 3));
  EXPECT_EQ(section->currentPage, *third);
}

// A Bible or a dictionary in one file. A heap whose largest block is eight bytes an entry has room for all of them; it
// took five times that, and more for ids of this length.
TEST_F(ChapterJumpTest, AFileOfManyHundredChapters) {
  constexpr int kMany = 900;
  std::vector<std::pair<std::string, std::string>> contents;
  std::string all;
  for (int i = 0; i < kMany; ++i) {
    const std::string id = "the-chapter-with-the-number-" + std::to_string(i);
    contents.push_back({"all.xhtml#" + id, "Chapter " + std::to_string(i)});
    all += "<h2 id=\"" + id + "\">" + std::to_string(i) + "</h2><p>Text.</p>";
  }
  open(contents, all);
  spine = kAll;
  target = EpubNavigationTarget::makePage(0);
  layOut();
  ASSERT_EQ(section->pageCount, kMany);
  Section loaded(epub, spine, renderer);
  {
    const HostLargestFreeBlock small(kMany * 8 + 64);
    ASSERT_TRUE(loaded.loadSectionFile(params()));
  }
  for (int i = 0; i < kMany; ++i) {
    ASSERT_EQ(section->getTocIndexForPage(i), i);
    ASSERT_EQ(loaded.getTocIndexForPage(i), i);
  }
}

// A file that ends where the memory ran out, shown while its second layout is still to come: a jump to what is behind
// the cut enters the file anew, which lays it out, and does not lead to the last page there is.
TEST_F(ChapterJumpTest, FromACutFileToAChapterItHas) {
  openCut(
      {{"front.xhtml", "Front"}, {"all.xhtml#c0", "Chapter 0"}, {"all.xhtml#c1", "Chapter 1"}, {"end.xhtml", "End"}});
  const auto jump = ChapterJump::toEntry(*epub, spine, section.get(), 2);
  EXPECT_TRUE(jump.staysInSection);
  EXPECT_EQ(jump.page, section->getPageForTocIndex(2));
  EXPECT_TRUE(jump.target.isIn(*section, spine));
}

TEST_F(ChapterJumpTest, FromACutFileToAChapterBehindTheCut) {
  openCut({{"front.xhtml", "Front"},
           {"all.xhtml#c1", "Chapter 1"},
           {"all.xhtml#t", "The table"},  // read, but not in the file
           {"all.xhtml#c4", "Chapter 4"},
           {"end.xhtml", "End"}});
  for (const int entry : {2, 3}) {
    SCOPED_TRACE(entry);
    const auto jump = ChapterJump::toEntry(*epub, spine, section.get(), entry);
    EXPECT_EQ(jump.spine, kAll);
    EXPECT_FALSE(jump.staysInSection);
    EXPECT_FALSE(jump.page);
    EXPECT_FALSE(jump.target.isIn(*section, spine));
  }
  go(ChapterJump::toEntry(*epub, spine, section.get(), 3));
  layOut();
  EXPECT_EQ(chapterShown(), 3);
}

// The pages before a file's first entry have its name, wherever it is.
TEST_F(ChapterJumpTest, FromACutFileToItsFirstChapterBehindTheCut) {
  openCut(
      {{"front.xhtml", "Front"}, {"all.xhtml#c3", "Chapter 3"}, {"all.xhtml#c4", "Chapter 4"}, {"end.xhtml", "End"}});
  EXPECT_EQ(chapterShown(), 1);
  const auto jump = ChapterJump::toEntry(*epub, spine, section.get(), 1);
  EXPECT_FALSE(jump.staysInSection);
  EXPECT_FALSE(jump.target.isIn(*section, spine));
  restToCome = true;
  ASSERT_TRUE(press(true));
  EXPECT_EQ(spine, kAll);
  layOut();
  EXPECT_EQ(chapterShown(), 1);
  EXPECT_GT(section->currentPage, 0);
}

TEST_F(ChapterJumpTest, NextSectionDoesNotPassTheChaptersBehindTheCut) {
  openCut({{"front.xhtml", "Front"},
           {"all.xhtml#c0", "Chapter 0"},
           {"all.xhtml#c1", "Chapter 1"},
           {"all.xhtml#c3", "Chapter 3"},
           {"all.xhtml#c4", "Chapter 4"},
           {"end.xhtml", "End"}});
  restToCome = true;
  ASSERT_TRUE(press(true));
  EXPECT_EQ(chapterShown(), 2) << "the file has this one";
  ASSERT_TRUE(press(true));
  EXPECT_EQ(spine, kAll);
  layOut();
  EXPECT_EQ(chapterShown(), 3);
}

// The build ran out of memory at this chapter: its id was read, its text is not in the file.
TEST_F(ChapterJumpTest, NextSectionFromTheLastPageLeadsToTheChapterAtTheCut) {
  openCut({{"front.xhtml", "Front"},
           {"all.xhtml#c1", "Chapter 1"},
           {"all.xhtml#t", "The table"},
           {"all.xhtml#c3", "Chapter 3"},
           {"end.xhtml", "End"}});
  section->currentPage = section->pageCount - 1;
  EXPECT_EQ(chapterShown(), 1);
  restToCome = true;
  ASSERT_TRUE(press(true));
  EXPECT_EQ(spine, kAll);
  EXPECT_EQ(target.tocIndex, 2);
  ASSERT_FALSE(section) << "laid out first";
  layOut();
  EXPECT_EQ(chapterShown(), 2);
}

// The same as the build left the file, before it is loaded again, and where the cut falls at the file's first entry,
// which has the name of the pages before it.
TEST_F(ChapterJumpTest, NextSectionLeadsToAChapterAtTheCutLoadedOrJustLaidOut) {
  const auto fromTheLastPage = [this](const std::vector<std::pair<std::string, std::string>>& contents, const int table,
                                      const int shown, const bool loaded) {
    SCOPED_TRACE(testing::Message() << "entry " << table << (loaded ? ", loaded" : ", as the build left it"));
    section.reset();
    epub.reset();
    fs::remove_all(work / "cache");  // a whole file stays before a cut one
    ASSERT_NO_FATAL_FAILURE(openCut(contents));
    if (!loaded) {
      section->clearCache();
      section = std::make_unique<Section>(epub, spine, renderer);
      tableCellTextsLeft() = 0;
      const bool built = section->createSectionFile(params(), {}, /*skipEviction=*/true);
      tableCellTextsLeft() = SIZE_MAX;
      ASSERT_TRUE(built);
      ASSERT_TRUE(section->isTruncatedCache());
    }
    section->currentPage = section->pageCount - 1;
    EXPECT_EQ(chapterShown(), shown);
    EXPECT_FALSE(section->findPageForTocIndex(table));
    restToCome = true;
    ASSERT_TRUE(press(true));
    EXPECT_EQ(spine, kAll);
    EXPECT_EQ(target.tocIndex, table);
    layOut();
    EXPECT_EQ(chapterShown(), table);
    restToCome = false;
  };
  fromTheLastPage({{"front.xhtml", "Front"},
                   {"all.xhtml#c1", "Chapter 1"},
                   {"all.xhtml#t", "The table"},
                   {"all.xhtml#c3", "Chapter 3"},
                   {"end.xhtml", "End"}},
                  2, 1, /*loaded=*/false);
  for (const bool loaded : {true, false}) {
    fromTheLastPage({{"front.xhtml", "Front"}, {"all.xhtml#t", "The table"}, {"end.xhtml", "End"}}, 1, 1, loaded);
  }
}

// Laid out again to no avail: the press leads to where the text stops, and the next one goes on behind the file.
TEST_F(ChapterJumpTest, NextSectionGoesOnBehindAFileThatStaysCut) {
  const auto twoPresses = [this](const char* chapter,
                                 const std::vector<std::pair<std::string, std::string>>& contents) {
    SCOPED_TRACE(chapter);
    ASSERT_NO_FATAL_FAILURE(openCut(contents));
    if (contents.size() > 3) section->currentPage = *section->getPageForTocIndex(1);
    restToCome = true;
    ASSERT_TRUE(press(true));
    ASSERT_EQ(spine, kAll);
    ASSERT_FALSE(section) << "laid out first";
    ASSERT_NO_FATAL_FAILURE(layOutToNoAvail());
    EXPECT_EQ(section->currentPage, section->pageCount - 1);
    ASSERT_TRUE(press(true));
    EXPECT_EQ(spine, kEnd);
  };
  twoPresses("not read",
             {{"front.xhtml", "Front"}, {"all.xhtml#c1", "1"}, {"all.xhtml#c3", "3"}, {"end.xhtml", "End"}});
  twoPresses("read", {{"front.xhtml", "Front"},
                      {"all.xhtml#c1", "1"},
                      {"all.xhtml#t", "The table"},
                      {"end.xhtml", "End"},
                      {"front.xhtml", "Front"}});
  twoPresses("the file's first", {{"front.xhtml", "Front"}, {"all.xhtml#c3", "3"}, {"end.xhtml", "End"}});
  twoPresses("the file's first, read", {{"all.xhtml#t", "The table"}, {"end.xhtml", "End"}});
}

// The memory runs out in the middle of the text, here after one page more each time: an id whose text is in the file
// is on the page that shows it, one whose text was read and is on no page is behind the last.
TEST_F(ChapterJumpTest, AnIdOfACutFileIsWhereItsTextIsOrBehindTheEnd) {
  constexpr int kIds = 240;
  std::string all;
  for (int i = 0; i < kIds; i += 2) {
    const auto [first, second] = std::pair{"m" + std::to_string(i), "m" + std::to_string(i + 1)};
    all += "<p id=\"" + first + "\">" + first + "x It rained on the town, and on the hills behind it, <i id=\"" +
           second + "\">" + second + "x</i> all day long, and nobody went out.</p>\n";
  }
  open({{"front.xhtml", "Front"}, {"all.xhtml#m0", "All"}, {"end.xhtml", "End"}}, all);
  int behind = 0;
  for (int pages = 1; pages <= 6; ++pages) {
    SCOPED_TRACE(testing::Message() << "no memory after " << pages << " pages");
    section = std::make_unique<Section>(epub, kAll, renderer);
    {
      const host_clock::Ticking tick(1);
      auto step = Section::BuildStep::Setup;
      const auto slice = [&] { step = section->stepSectionBuild(params(), 1, {}, /*skipEviction=*/true); };
      const auto ended = [&] { return step == Section::BuildStep::Done || step == Section::BuildStep::Failed; };
      while (!ended() && section->activeBuildPageCount() < pages) slice();
      const uint32_t freeHeap = ESP.getFreeHeap();
      ESP.setFreeHeap(1024);
      while (!ended()) slice();
      ESP.setFreeHeap(freeHeap);
      ASSERT_EQ(step, Section::BuildStep::Done);
    }
    behind += expectIdsWhereTheirTextIs(kIds).second;
    section->clearCache();
  }
  EXPECT_GT(behind, 0) << "fixture: no id was read whose text is left out";
}

// The page in hand has nothing on it yet: each chapter opens a page, and there is none for the next one. What is on the
// last line before the cut is in the file, also in its middle and at its end.
TEST_F(ChapterJumpTest, AnIdOnTheLastLineBeforeTheCutIsOnItsPage) {
  constexpr int kParts = 6;
  constexpr int kIdsOfAPart = 4;
  std::string all;
  std::vector<std::pair<std::string, std::string>> contents = {{"front.xhtml", "Front"}};
  for (int part = 0; part < kParts; ++part) {
    const auto id = [part](const int i) { return "m" + std::to_string(part * kIdsOfAPart + i); };
    contents.push_back({"all.xhtml#" + id(0), "Part"});
    all += "<h2 id=\"" + id(0) + "\">" + id(0) + "x</h2><p>It rained on the town, and on the hills behind it, and on " +
           "the sea.</p><p id=\"" + id(1) + "\">" + id(1) + "x It <i id=\"" + id(2) + "\">" + id(2) +
           "x</i> rained <i id=\"" + id(3) + "\">" + id(3) + "x</i></p>\n";
  }
  contents.push_back({"end.xhtml", "End"});
  open(contents, all);
  for (int pages = 1; pages < kParts; ++pages) {
    SCOPED_TRACE(testing::Message() << pages << " pages");
    ASSERT_NO_FATAL_FAILURE(layOutPages(pages));
    const auto [onPages, behind] = expectIdsWhereTheirTextIs(kParts * kIdsOfAPart);
    EXPECT_EQ(onPages, pages * kIdsOfAPart);
    EXPECT_GT(behind, 0);
  }
}

// A table's rows are no lines of the text: they go on the page together.
TEST_F(ChapterJumpTest, AnIdInATableBeforeTheCutIsOnItsPage) {
  constexpr int kRows = 120;
  std::string all = "<p>It rained on the town.</p><table>";
  for (int i = 0; i < kRows; ++i) {
    const std::string first = "m" + std::to_string(2 * i);
    const std::string second = "m" + std::to_string(2 * i + 1);
    all += "<tr id=\"" + first + "\"><td>" + first + "x rain</td><td>rain <i id=\"" + second + "\">" + second +
           "x</i> rain</td></tr>\n";
  }
  const std::string heading = "m" + std::to_string(2 * kRows);
  all += "</table><h2 id=\"" + heading + "\">" + heading + "x</h2><p>All day long.</p>";
  open({{"front.xhtml", "Front"}, {"all.xhtml#" + heading, "Behind the table"}, {"end.xhtml", "End"}}, all);
  section = std::make_unique<Section>(epub, kAll, renderer);
  ASSERT_TRUE(section->createSectionFile(params(), {}, /*skipEviction=*/true));
  const int whole = section->pageCount;
  ASSERT_GT(whole, 4);
  ASSERT_EQ(section->getPageForAnchor(heading), std::optional<uint16_t>(whole - 1));
  for (int pages = 1; pages < whole; ++pages) {
    SCOPED_TRACE(testing::Message() << pages << " pages");
    ASSERT_NO_FATAL_FAILURE(layOutPages(pages));
    const auto [onPages, behind] = expectIdsWhereTheirTextIs(2 * kRows + 1);
    EXPECT_GT(onPages, 0);
    EXPECT_GT(behind, 0);
    if (pages == whole - 1) {
      EXPECT_EQ(onPages, 2 * kRows);  // cut behind the table
    }
  }
}

// A printed page number whose text the cut file does not have is not the last page's. The paragraph that no page could
// be had for was read whole.
TEST_F(ChapterJumpTest, APrintedPageBehindTheCutIsOnNoPage) {
  constexpr int kNumbers = 120;
  std::string all;
  for (int i = 0; i < kNumbers; ++i) {
    all +=
        "<p>It rained on the town, and on the hills behind it, <span epub:type=\"pagebreak\" "
        "xmlns:epub=\"http://www.idpf.org/2007/ops\" id=\"p" +
        std::to_string(i) + "\" title=\"" + std::to_string(100 + i) + "\"></span>m" + std::to_string(i) +
        "x all day long, and nobody went out.</p>\n";
  }
  open({{"front.xhtml", "Front"}, {"all.xhtml", "All"}, {"end.xhtml", "End"}}, all);
  for (int pages = 1; pages <= 5; ++pages) {
    SCOPED_TRACE(testing::Message() << pages << " pages");
    ASSERT_NO_FATAL_FAILURE(layOutPages(pages));
    const auto shown = wordsOfPages();
    ASSERT_EQ(shown.size(), static_cast<size_t>(pages));
    for (int page = 0; page < pages; ++page) {
      std::vector<int> numbers;
      for (int i = 0; i < kNumbers; ++i) {
        if (shown[page].find("m" + std::to_string(i) + "x") != std::string::npos) numbers.push_back(100 + i);
      }
      ASSERT_GT(numbers.size(), 1u);
      EXPECT_EQ(section->getPrintedPageLabelForPage(page),
                std::optional<std::string>("(" + std::to_string(numbers.front()) + "/" +
                                           std::to_string(numbers.back()) + ")"))
          << "page " << page;
    }
  }
}

TEST_F(ChapterJumpTest, APlaceBehindTheCutIsWhereTheTextStops) {
  openCut(
      {{"front.xhtml", "Front"}, {"all.xhtml#c1", "Chapter 1"}, {"all.xhtml#c3", "Chapter 3"}, {"end.xhtml", "End"}});
  const int last = section->pageCount - 1;
  for (const auto& behind : {EpubNavigationTarget::makeTocIndex(2), EpubNavigationTarget::makeAnchor("c3")}) {
    section->currentPage = 0;
    behind.resolveInto(*section, spine);
    EXPECT_EQ(section->currentPage, last);
  }
  // Where the page in the layout before is known, it says more.
  EpubNavigationTarget::makeAnchor("c3", /*fallback=*/1).resolveInto(*section, spine);
  EXPECT_EQ(section->currentPage, 1);
}
