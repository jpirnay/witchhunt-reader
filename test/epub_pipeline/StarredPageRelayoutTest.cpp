// A starred page after a relayout: it stays on its text, not on its page number.
//
// A star used to keep only spine and page, so after a font, size, margin or spacing change it named whatever text the
// new layout put on that page number. Now it also keeps the KOReader XPath of the page's first text (StarAnchoring,
// the sync's own mappers), and a section of another layout moves it onto the page that holds that text. What has to
// hold, for every page of every chapter of the corpus starred under one layout, after the book is closed (the XPath is
// all that is left) and opened under another:
//   1. the star is on the page whose window of visible text holds the text its page started with;
//   2. it now counts in the new layout, so the work is done once;
//   3. a star with no anchor (older firmware) keeps its page, as before.
#include <Arduino.h>
#include <gtest/gtest.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "BuildArena.h"
#include "Epub.h"
#include "Epub/Section.h"
#include "FailedSaves.h"
#include "GfxRenderer.h"
#include "KOReaderSync/ChapterXPathIndexer.h"
#include "SaxParser/SaxParser.h"
#include "src/BookmarkStore.h"
#include "src/StarAnchoring.h"
#include "src/activities/reader/LookAheadGate.h"
#include "test/bookmarks/StoreContents.h"

namespace fs = std::filesystem;

namespace {

// The layout the pages are starred in.
Section::BuildParams layoutA() {
  Section::BuildParams p;
  p.fontId = 0;
  p.lineCompression = TextScale();
  p.viewportWidth = 480;
  p.viewportHeight = 800;
  return p;
}

// Another font at a larger size, as this harness can have it: its stub metrics are the same for every font, so the
// lines are made shorter and further apart instead, which is what a larger size does to them.
Section::BuildParams layoutB() {
  Section::BuildParams p = layoutA();
  p.fontId = 1;
  p.lineCompression = TextScale::percent(135);
  p.viewportWidth = 352;
  p.viewportHeight = 590;
  return p;
}

// Smaller again, for the second relayout of one session.
Section::BuildParams layoutC() {
  Section::BuildParams p = layoutA();
  p.fontId = 2;
  p.lineCompression = TextScale::percent(90);
  p.viewportWidth = 560;
  p.viewportHeight = 780;
  return p;
}

std::vector<std::string> corpusBooks() {
  std::vector<std::string> books;
  for (const auto& entry : fs::directory_iterator(CORPUS_DIR)) {
    if (entry.path().extension() == ".epub") books.push_back(entry.path().string());
  }
  std::sort(books.begin(), books.end());
  return books;
}

// A star made in layout A, the text its page started with, and whether that text has a name: a chapter with no text
// at or after the page's start (a cover, a picture) has none, and its star keeps its page.
struct Starred {
  uint16_t spine;
  uint16_t page;
  uint32_t offset;
  bool named;
};

// The upkeep of the stars as the reader's idle time does it, in `section`, the chapter shown, until nothing is owed.
// How many chapters were parsed for it.
int settle(BookmarkStore& store, const std::shared_ptr<Epub>& epub, const Section* section, const int spine,
           BuildArena* scratch = nullptr) {
  int parsed = 0;
  for (int calls = 0; calls < 100000; ++calls) {
    const StarAnchoring::Work work = StarAnchoring::step(store, epub, section, spine, scratch);
    if (scratch != nullptr) {
      EXPECT_EQ(scratch->used(), 0u);
    }
    if (work == StarAnchoring::Work::None) return parsed;
    if (work == StarAnchoring::Work::Parsed) ++parsed;
    if (work == StarAnchoring::Work::Refused) {
      ADD_FAILURE() << "spine " << spine << ": the card took none, or the chapter could not be read";
      return parsed;
    }
  }
  ADD_FAILURE() << "spine " << spine << ": no end";
  return parsed;
}

bool isParseOwed(const BookmarkStore& store, const Section* section, const int spine) {
  return StarAnchoring::owed(store, section, spine).has_value();
}

struct StarredPageRelayout : testing::TestWithParam<std::string> {
  fs::path work;
  std::shared_ptr<Epub> epub;
  GfxRenderer renderer;

  void SetUp() override {
    std::string tag = testing::UnitTest::GetInstance()->current_test_info()->name();
    for (char& c : tag) {
      if (c == '/') c = '_';
    }
    work = fs::temp_directory_path() / ("starred_page_relayout_" + std::to_string(::getpid())) / tag;
    fs::remove_all(work);
    fs::create_directories(work);
    epub = std::make_shared<Epub>(GetParam(), (work / "cache").string());
    ASSERT_TRUE(epub->load(true)) << GetParam();
    epub->setupCacheDir();
  }
  void TearDown() override {
    epub.reset();
    fs::remove_all(work.parent_path());
  }

  std::unique_ptr<Section> build(const int spine, const Section::BuildParams& p) {
    auto section = std::make_unique<Section>(epub, spine, renderer);
    EXPECT_TRUE(section->createSectionFile(p, {}, /*skipEviction=*/true)) << "spine " << spine;
    EXPECT_TRUE(section->loadSectionFile(p)) << "spine " << spine;
    return section;
  }

  // Stars every page of every chapter in layout A that has an offset, names their text as the reader's idle time
  // does, and closes the book.
  std::vector<Starred> starEveryPage() {
    BookmarkStore store;
    store.load(epub->getCachePath());
    std::vector<Starred> starred;
    for (int spine = 0; spine < epub->getSpineItemsCount(); ++spine) {
      const auto section = build(spine, layoutA());
      for (int page = 0; page < section->pageCount; ++page) {
        const StarAnchor anchor = StarAnchoring::forPage(*section, page);
        if (anchor.offset == StarAnchor::kNoOffset) continue;
        EXPECT_TRUE(store.toggle(static_cast<uint16_t>(spine), static_cast<uint16_t>(page), anchor));
        starred.push_back({static_cast<uint16_t>(spine), static_cast<uint16_t>(page), anchor.offset, false});
      }
    }
    EXPECT_EQ(settle(store, epub, nullptr, -1), static_cast<int>(starred.size())) << "every new star's text to name";
    const auto anchors = anchorsOf(store);
    for (size_t i = 0; i < starred.size(); ++i) {
      starred[i].named = !anchors.at(i).xpath.empty();
      if (!starred[i].named) {
        EXPECT_TRUE(ChapterXPathIndexer::findXPathForVisibleOffset(epub, starred[i].spine, starred[i].offset).empty())
            << "spine " << starred[i].spine << " page " << starred[i].page << ": the push names it, the star did not";
      }
    }
    EXPECT_FALSE(store.isDirty());
    return starred;
  }

  void reopenUnderAnotherLayout(const std::vector<Starred>& starred, bool offsetsKept,
                                std::optional<uint32_t> staleBy = std::nullopt);

  // The book's stars as a version 3 file has them: no offset, the XPath alone.
  void forgetOffsets() const {
    BookmarkStore store;
    store.load(epub->getCachePath());
    EXPECT_EQ(store.change([](size_t, const Bookmark&, StarAnchor& anchor) {
      anchor.offset = StarAnchor::kNoOffset;
      anchor.offsetFormat = 0;
      return BookmarkStore::Edit::Changed;
    }),
              BookmarkStore::Written::Yes);
  }

  // The book's stars as another firmware's section format would leave them: offsets counted under a format this one
  // does not have, and wrong under this one (`wrongBy` off), so a test can tell a stale offset trusted from one
  // resolved again.
  void staleOffsets(const uint32_t wrongBy) const {
    BookmarkStore store;
    store.load(epub->getCachePath());
    EXPECT_EQ(store.change([wrongBy](size_t, const Bookmark&, StarAnchor& anchor) {
      anchor.offset += wrongBy;
      anchor.offsetFormat = static_cast<uint8_t>(Section::formatVersion() + 1);
      return BookmarkStore::Edit::Changed;
    }),
              BookmarkStore::Written::Yes);
  }
};

// Whether `page` of `section` holds the text at `offset`: its start is at or before it, and the next page that starts
// further on starts after it.
// A bookmarks.bin as firmware before the anchors wrote it (version 2): spine, page and an empty name each.
void writeVersion2(const std::string& cacheDir, const std::vector<std::pair<uint16_t, uint16_t>>& bookmarks) {
  std::string out(1, '\x02');
  const auto put16 = [&out](const uint16_t v) {
    out.push_back(static_cast<char>(v & 0xFF));
    out.push_back(static_cast<char>(v >> 8));
  };
  put16(static_cast<uint16_t>(bookmarks.size()));
  for (const auto& [spine, page] : bookmarks) {
    put16(spine);
    put16(page);
    put16(0);
  }
  std::ofstream(cacheDir + "/bookmarks.bin", std::ios::binary)
      .write(out.data(), static_cast<std::streamsize>(out.size()));
}

bool pageHolds(const Section& section, const uint16_t page, const uint32_t offset) {
  const auto start = section.getVisibleTextOffsetForPage(page);
  if (!start || *start > offset) return false;
  return offset < section.getVisibleTextOffsetAfterPage(page).value_or(UINT32_MAX);
}

}  // namespace

// The book opened again under layout B with what the file keeps: every star on the page holding its text. With the
// offsets kept (`offsetsKept`), not one chapter is parsed for it; without them (a version 3 file, or an offset of
// another section format) each named star's XPath is resolved once. A star with no name goes by that offset
// (`staleBy` off from this one's), and without any offset keeps its page.
void StarredPageRelayout::reopenUnderAnotherLayout(const std::vector<Starred>& starred, const bool offsetsKept,
                                                   const std::optional<uint32_t> staleBy) {
  BookmarkStore store;
  store.load(epub->getCachePath());
  ASSERT_EQ(store.count(), starred.size());
  for (int spine = 0; spine < epub->getSpineItemsCount(); ++spine) {
    const auto section = build(spine, layoutB());
    const bool named = std::any_of(starred.begin(), starred.end(),
                                   [spine](const Starred& star) { return star.spine == spine && star.named; });
    EXPECT_EQ(isParseOwed(store, section.get(), spine), named && !offsetsKept) << "spine " << spine;
    const int parsed = settle(store, epub, section.get(), spine);
    if (offsetsKept) {
      EXPECT_EQ(parsed, 0) << "spine " << spine;
    }
    const auto stars = starsOf(store);
    ASSERT_EQ(stars.size(), starred.size());
    for (size_t i = 0; i < starred.size(); ++i) {
      if (starred[i].spine != spine) continue;
      const uint16_t page = stars[i].bookmark.pageNumber;
      const StarAnchor& anchor = stars[i].anchor;
      if (!starred[i].named && !offsetsKept && !staleBy) {
        EXPECT_EQ(page, starred[i].page) << "spine " << spine << ": nothing to find it by, so its page stands";
        continue;
      }
      const uint32_t text = starred[i].offset + (starred[i].named ? 0 : staleBy.value_or(0));
      EXPECT_TRUE(pageHolds(*section, page, text))
          << "spine " << spine << ": the star of page " << starred[i].page << " (text at " << text << ") is on page "
          << page << "/" << section->pageCount << " via " << anchor.xpath;
      EXPECT_EQ(anchor.layout, section->layoutFingerprint());
      EXPECT_EQ(anchor.pageCount, section->pageCount);
      EXPECT_EQ(anchor.offset, text);
      EXPECT_EQ(anchor.offsetFormat, Section::formatVersion());
    }
  }
  // It stands under B on the next open: nothing left to do.
  BookmarkStore again;
  again.load(epub->getCachePath());
  for (int spine = 0; spine < epub->getSpineItemsCount(); ++spine) {
    Section section(epub, spine, renderer);
    ASSERT_TRUE(section.loadSectionFile(layoutB()));
    EXPECT_EQ(StarAnchoring::step(again, epub, &section, spine), StarAnchoring::Work::None) << "spine " << spine;
  }
}

TEST_P(StarredPageRelayout, EveryStarredPageFindsItsTextInAnotherLayoutWithoutAParse) {
  const std::vector<Starred> starred = starEveryPage();
  if (starred.empty()) GTEST_SKIP() << "no page with text";
  reopenUnderAnotherLayout(starred, /*offsetsKept=*/true);
}

// An offset counted under another section format gives way: the XPath finds the text and the offset is counted again,
// under this format. A star with no XPath has only that offset, and follows it rather than keep its page.
TEST_P(StarredPageRelayout, AnOffsetOfAnotherSectionFormatGivesWayToTheXPath) {
  const std::vector<Starred> starred = starEveryPage();
  if (starred.empty()) GTEST_SKIP() << "no page with text";
  staleOffsets(/*wrongBy=*/7);
  {
    BookmarkStore store;
    store.load(epub->getCachePath());
    for (const StarAnchor& anchor : anchorsOf(store)) EXPECT_FALSE(StarAnchoring::knownOffset(anchor).has_value());
  }
  reopenUnderAnotherLayout(starred, /*offsetsKept=*/false, /*staleBy=*/7);
}

TEST_P(StarredPageRelayout, WithoutItsOffsetAStarFindsItsTextByItsXPath) {
  const std::vector<Starred> starred = starEveryPage();
  if (starred.empty()) GTEST_SKIP() << "no page with text";
  forgetOffsets();
  reopenUnderAnotherLayout(starred, /*offsetsKept=*/false);
}

// The drift the anchor is for: on the corpus's longer chapters a page number names other text in layout B.
TEST(StarredPageRelayoutDrift, APageNumberAloneNamesOtherTextAfterARelayout) {
  const auto work = fs::temp_directory_path() / ("starred_page_drift_" + std::to_string(::getpid()));
  fs::remove_all(work);
  fs::create_directories(work);
  auto epub = std::make_shared<Epub>(std::string(CORPUS_DIR) + "/test_wrapped_paragraphs.epub", work.string());
  ASSERT_TRUE(epub->load(true));
  epub->setupCacheDir();
  GfxRenderer renderer;
  int drifted = 0;
  for (int spine = 0; spine < epub->getSpineItemsCount(); ++spine) {
    Section a(epub, spine, renderer);
    ASSERT_TRUE(a.createSectionFile(layoutA(), {}, true));
    ASSERT_TRUE(a.loadSectionFile(layoutA()));
    Section b(epub, spine, renderer);
    ASSERT_TRUE(b.createSectionFile(layoutB(), {}, true));
    ASSERT_TRUE(b.loadSectionFile(layoutB()));
    for (int page = 0; page < a.pageCount && page < b.pageCount; ++page) {
      const auto start = a.getVisibleTextOffsetForPage(static_cast<uint16_t>(page));
      if (start && !pageHolds(b, static_cast<uint16_t>(page), *start)) drifted++;
    }
  }
  EXPECT_GT(drifted, 0) << "the two layouts must put different text on a page number for the tests above to mean "
                           "anything";
  std::error_code ec;  // Windows keeps a file open for a moment; a leftover temp dir is harmless
  fs::remove_all(work, ec);
}

// A bookmark from firmware before the anchors (bookmarks.bin version 2) is anchored the first time its chapter is
// shown complete: its page taken as counted in that layout, its text named as a new bookmark's is. From then on it
// follows its text like any other, and a second open parses nothing.
TEST_P(StarredPageRelayout, AnOlderBookmarkIsAnchoredOnFirstOpenAndThenFollowsItsText) {
  struct Older {
    uint16_t spine;
    uint16_t page;
    uint32_t offset;
    bool nameable;
  };
  std::vector<Older> older;
  for (int spine = 0; spine < epub->getSpineItemsCount(); ++spine) {
    const auto section = build(spine, layoutA());
    for (int page = 0; page < section->pageCount; ++page) {
      const auto offset = section->getVisibleTextOffsetForPage(static_cast<uint16_t>(page));
      if (!offset) continue;
      const bool nameable = !ChapterXPathIndexer::findXPathForVisibleOffset(epub, spine, *offset).empty();
      older.push_back({static_cast<uint16_t>(spine), static_cast<uint16_t>(page), *offset, nameable});
    }
  }
  if (older.empty()) GTEST_SKIP() << "no page with text";
  std::vector<std::pair<uint16_t, uint16_t>> pages;
  for (const Older& bookmark : older) pages.emplace_back(bookmark.spine, bookmark.page);
  writeVersion2(epub->getCachePath(), pages);

  // The first open, in layout A: one naming parse a bookmark, nothing else.
  {
    BookmarkStore store;
    store.load(epub->getCachePath());
    ASSERT_EQ(store.count(), older.size());
    for (int spine = 0; spine < epub->getSpineItemsCount(); ++spine) {
      const auto section = build(spine, layoutA());
      const auto inSpine = static_cast<int>(std::count_if(
          older.begin(), older.end(), [spine](const Older& bookmark) { return bookmark.spine == spine; }));
      EXPECT_EQ(settle(store, epub, section.get(), spine), inSpine)
          << "spine " << spine << ": one naming parse a bookmark";
      const auto stars = starsOf(store);
      for (size_t i = 0; i < older.size(); ++i) {
        if (older[i].spine != spine) continue;
        const StarAnchor& anchor = stars.at(i).anchor;
        EXPECT_EQ(stars[i].bookmark.pageNumber, older[i].page);
        EXPECT_EQ(anchor.layout, section->layoutFingerprint());
        EXPECT_EQ(StarAnchoring::knownOffset(anchor), older[i].offset);
        EXPECT_EQ(anchor.xpath.empty(), !older[i].nameable) << "spine " << spine << " page " << older[i].page;
      }
    }
  }
  // A second open in layout A: nothing to do.
  {
    BookmarkStore store;
    store.load(epub->getCachePath());
    for (int spine = 0; spine < epub->getSpineItemsCount(); ++spine) {
      Section section(epub, spine, renderer);
      ASSERT_TRUE(section.loadSectionFile(layoutA()));
      EXPECT_EQ(StarAnchoring::step(store, epub, &section, spine), StarAnchoring::Work::None) << "spine " << spine;
    }
  }
  // Layout B: every bookmark on its text, with no parse.
  BookmarkStore store;
  store.load(epub->getCachePath());
  for (int spine = 0; spine < epub->getSpineItemsCount(); ++spine) {
    const auto section = build(spine, layoutB());
    EXPECT_EQ(settle(store, epub, section.get(), spine), 0) << "spine " << spine;
    const auto bookmarks = allOf(store);
    for (size_t i = 0; i < older.size(); ++i) {
      if (older[i].spine != spine) continue;
      EXPECT_TRUE(pageHolds(*section, bookmarks.at(i).pageNumber, older[i].offset))
          << "spine " << spine << ": the bookmark of page " << older[i].page << " is on page "
          << bookmarks[i].pageNumber;
    }
  }
}

// What the first relayout resolved, the session keeps: a second one moves the stars without a parse.
TEST_P(StarredPageRelayout, ASecondRelayoutInOneSessionParsesNothing) {
  const std::vector<Starred> starred = starEveryPage();
  if (starred.empty()) GTEST_SKIP() << "no page with text";
  BookmarkStore store;
  store.load(epub->getCachePath());
  for (int spine = 0; spine < epub->getSpineItemsCount(); ++spine) {
    const auto b = build(spine, layoutB());
    settle(store, epub, b.get(), spine);
    const auto c = build(spine, layoutC());
    EXPECT_EQ(settle(store, epub, c.get(), spine), 0) << "spine " << spine;
    const auto bookmarks = allOf(store);
    for (size_t i = 0; i < starred.size(); ++i) {
      if (starred[i].spine != spine || !starred[i].named) continue;
      EXPECT_TRUE(pageHolds(*c, bookmarks.at(i).pageNumber, starred[i].offset))
          << "spine " << spine << " page " << starred[i].page;
    }
  }
}

// A jump to a star of a chapter not laid out yet goes by its text: the offset the file keeps, without a parse; without
// one, the XPath resolved once, and known from then on.
TEST_P(StarredPageRelayout, AJumpFindsTheText) {
  const std::vector<Starred> starred = starEveryPage();
  if (starred.empty()) GTEST_SKIP() << "no page with text";
  for (const bool offsetsKept : {true, false}) {
    if (!offsetsKept) forgetOffsets();
    BookmarkStore store;
    store.load(epub->getCachePath());
    const auto stars = starsOf(store);
    ASSERT_EQ(stars.size(), starred.size());
    for (size_t i = 0; i < starred.size(); ++i) {
      if (offsetsKept) {
        EXPECT_EQ(stars[i].anchor.offset, starred[i].offset);
      }
      const auto offset = StarAnchoring::textOffset(store, stars[i], epub);
      if (!starred[i].named && !offsetsKept) {
        EXPECT_FALSE(offset.has_value());
        continue;
      }
      ASSERT_TRUE(offset.has_value()) << "spine " << starred[i].spine << " page " << starred[i].page;
      EXPECT_EQ(*offset, starred[i].offset);
    }
    const auto anchors = anchorsOf(store);
    for (size_t i = 0; i < starred.size(); ++i) {
      if (!starred[i].named && !offsetsKept) continue;
      EXPECT_EQ(anchors.at(i).offset, starred[i].offset) << "known from then on";
    }
    // What the jump lands on, in layout B, is the page holding that text.
    for (int spine = 0; spine < epub->getSpineItemsCount(); ++spine) {
      const auto section = build(spine, layoutB());
      for (size_t i = 0; i < starred.size(); ++i) {
        if (starred[i].spine != spine || (!starred[i].named && !offsetsKept)) continue;
        const auto page = section->getPageForVisibleTextOffset(starred[i].offset);
        ASSERT_TRUE(page.has_value());
        EXPECT_TRUE(pageHolds(*section, *page, starred[i].offset)) << "spine " << spine << " page " << starred[i].page;
      }
    }
  }
}

// The reader lends the secondary framebuffer for these parses: the same stars, the same pages, and the region given
// back after each.
TEST_P(StarredPageRelayout, TheMappingsWorkInALentRegion) {
  std::vector<uint8_t> region(48000);  // an X4's 800 x 480 framebuffer
  BuildArena arena(region.data(), region.size());
  BookmarkStore store;
  store.load(epub->getCachePath());
  std::vector<Starred> starred;
  for (int spine = 0; spine < epub->getSpineItemsCount(); ++spine) {
    const auto section = build(spine, layoutA());
    for (int page = 0; page < section->pageCount; ++page) {
      const StarAnchor anchor = StarAnchoring::forPage(*section, page);
      if (anchor.offset == StarAnchor::kNoOffset) continue;
      ASSERT_TRUE(store.toggle(static_cast<uint16_t>(spine), static_cast<uint16_t>(page), anchor));
      starred.push_back({static_cast<uint16_t>(spine), static_cast<uint16_t>(page), anchor.offset, false});
    }
  }
  if (starred.empty()) GTEST_SKIP() << "no page with text";
  settle(store, epub, nullptr, -1, &arena);
  BookmarkStore reopened;
  reopened.load(epub->getCachePath());
  for (int spine = 0; spine < epub->getSpineItemsCount(); ++spine) {
    const auto section = build(spine, layoutB());
    settle(reopened, epub, section.get(), spine, &arena);
    const auto stars = starsOf(reopened);
    ASSERT_EQ(stars.size(), starred.size());
    for (size_t i = 0; i < starred.size(); ++i) {
      if (starred[i].spine != spine || stars[i].anchor.xpath.empty()) continue;
      EXPECT_TRUE(pageHolds(*section, stars[i].bookmark.pageNumber, starred[i].offset))
          << "spine " << spine << " page " << starred[i].page;
    }
  }
  EXPECT_GT(arena.highWater(), SaxParser::stateBytes(SaxParser::Profile::Lean));
}

// A page starred while its chapter was still being built, by a firmware that did not ask the build where the page
// starts: the star has its layout and page only. Once the build is done, the table gives its offset, its text is named,
// and it counts.
TEST(StarredPageDuringABuild, GetsItsTextOnceTheBuildIsDone) {
  const auto work = fs::temp_directory_path() / ("starred_page_building_" + std::to_string(::getpid()));
  fs::remove_all(work);
  fs::create_directories(work);
  auto epub = std::make_shared<Epub>(std::string(CORPUS_DIR) + "/test_wrapped_paragraphs.epub", work.string());
  ASSERT_TRUE(epub->load(true));
  epub->setupCacheDir();
  GfxRenderer renderer;
  constexpr int kSpine = 1;
  Section section(epub, kSpine, renderer);
  ASSERT_TRUE(section.createSectionFile(layoutA(), {}, true));
  ASSERT_TRUE(section.loadSectionFile(layoutA()));
  ASSERT_GT(section.pageCount, 1);
  const auto page = static_cast<uint16_t>(section.pageCount - 1);

  StarAnchor building;
  building.layout = section.layoutFingerprint();
  BookmarkStore store;
  store.load(epub->getCachePath());
  ASSERT_TRUE(store.toggle(kSpine, page, building));
  ASSERT_FALSE(isParseOwed(store, &section, kSpine)) << "the offset comes from the table";
  EXPECT_EQ(settle(store, epub, &section, kSpine), 1) << "its text is named";
  const auto stars = starsOf(store);
  ASSERT_EQ(stars.size(), 1u);
  EXPECT_EQ(stars[0].bookmark.pageNumber, page);
  EXPECT_EQ(stars[0].anchor.offset, section.getVisibleTextOffsetForPage(page));
  EXPECT_FALSE(stars[0].anchor.xpath.empty());
  EXPECT_EQ(stars[0].anchor.pageCount, section.pageCount);
  std::error_code ec;
  fs::remove_all(work, ec);
}

// The build a star was made in need not come to its end: the book is closed, or the font size changed, while the
// chapter is still being laid out. Its page number belongs to a layout nobody finishes, so the star has its text from
// the build itself.
TEST(StarredPageDuringABuild, StaysOnItsTextWhenThatBuildIsGivenUp) {
  const auto work = fs::temp_directory_path() / ("starred_page_given_up_" + std::to_string(::getpid()));
  fs::remove_all(work);
  fs::create_directories(work);
  const auto open = [&](const char* const cache) {
    auto epub =
        std::make_shared<Epub>(std::string(CORPUS_DIR) + "/test_wrapped_paragraphs.epub", (work / cache).string());
    EXPECT_TRUE(epub->load(true));
    epub->setupCacheDir();
    return epub;
  };
  GfxRenderer renderer;
  constexpr int kSpine = 1;
  std::vector<uint32_t> offsets;  // of the pages of the finished chapter, in a cache of its own
  {
    Section whole(open("whole"), kSpine, renderer);
    ASSERT_TRUE(whole.createSectionFile(layoutA(), {}, true));
    ASSERT_TRUE(whole.loadSectionFile(layoutA()));
    for (uint16_t page = 0; page < whole.pageCount; ++page) {
      offsets.push_back(whole.getVisibleTextOffsetForPage(page).value_or(StarAnchor::kNoOffset));
    }
  }
  ASSERT_GT(offsets.size(), 2u);

  auto epub = open("book");
  uint16_t starred = 0;
  {
    BookmarkStore store;
    store.load(epub->getCachePath());
    Section section(epub, kSpine, renderer);
    const host_clock::Ticking tick(1);
    // The pages there are so far. Two will do: the second does not start the chapter, so its offset is not 0.
    while (starred < 2) {
      ASSERT_EQ(section.stepSectionBuild(layoutA(), /*budgetMs=*/1), Section::BuildStep::More);
      for (; starred < section.activeBuildPageCount() && starred < offsets.size(); ++starred) {
        const StarAnchor anchor = StarAnchoring::forPage(section, starred);
        EXPECT_EQ(anchor.offset, offsets[starred]) << "page " << starred;
        EXPECT_EQ(anchor.pageCount, 0) << "not known before the end";
        ASSERT_TRUE(store.toggle(kSpine, starred, anchor));
      }
    }
    section.abortSectionBuild();
    settle(store, epub, nullptr, -1);
  }

  BookmarkStore store;
  store.load(epub->getCachePath());
  ASSERT_EQ(store.count(), starred);
  Section section(epub, kSpine, renderer);
  ASSERT_TRUE(section.createSectionFile(layoutB(), {}, true));
  ASSERT_TRUE(section.loadSectionFile(layoutB()));
  ASSERT_GT(section.pageCount, offsets.size()) << "smaller pages";
  settle(store, epub, &section, kSpine);
  const auto stars = starsOf(store);
  for (size_t i = 0; i < stars.size(); ++i) {
    const uint16_t page = stars[i].bookmark.pageNumber;
    EXPECT_LE(section.getVisibleTextOffsetForPage(page).value_or(UINT32_MAX), offsets[i]) << "star " << i;
    if (page + 1 < section.pageCount) {
      EXPECT_GT(section.getVisibleTextOffsetForPage(page + 1).value_or(0), offsets[i]) << "star " << i;
    }
    EXPECT_EQ(stars[i].anchor.layout, section.layoutFingerprint()) << "star " << i;
  }
  std::error_code ec;
  fs::remove_all(work, ec);
}

namespace {
// The store of a book with that one star, opened anew.
void loadWithOne(BookmarkStore& store, const fs::path& cache, const uint16_t spine, const uint16_t page,
                 const StarAnchor& anchor) {
  fs::create_directories(cache);
  store.load(cache.string());
  EXPECT_TRUE(store.toggle(spine, page, anchor));
  EXPECT_TRUE(store.save());
  store.load(cache.string());
  EXPECT_EQ(store.count(), 1u);
}
}  // namespace

// A star whose text was not named before the book closed, opened by a firmware with another section format and in
// another layout: it has no XPath, and its offset of the old format is what finds its text. It stayed on its page
// number for good. Named then, so the next format finds it by its XPath.
TEST(StarredPageWithoutAName, GoesByItsOffsetOfAnotherSectionFormat) {
  const auto work = fs::temp_directory_path() / ("starred_page_unnamed_" + std::to_string(::getpid()));
  fs::remove_all(work);
  fs::create_directories(work);
  auto epub = std::make_shared<Epub>(std::string(CORPUS_DIR) + "/test_wrapped_paragraphs.epub", work.string());
  ASSERT_TRUE(epub->load(true));
  epub->setupCacheDir();
  GfxRenderer renderer;
  constexpr int kSpine = 1;
  Section a(epub, kSpine, renderer);
  ASSERT_TRUE(a.createSectionFile(layoutA(), {}, true));
  ASSERT_TRUE(a.loadSectionFile(layoutA()));
  Section b(epub, kSpine, renderer);
  ASSERT_TRUE(b.createSectionFile(layoutB(), {}, true));
  ASSERT_TRUE(b.loadSectionFile(layoutB()));
  const auto page = static_cast<uint16_t>(a.pageCount - 1);
  StarAnchor anchor = StarAnchoring::forPage(a, page);
  ASSERT_NE(anchor.offset, StarAnchor::kNoOffset);
  const uint32_t offset = anchor.offset;
  ASSERT_FALSE(pageHolds(b, page, offset)) << "the page number alone must not do";
  anchor.offsetFormat = static_cast<uint8_t>(Section::formatVersion() - 1);

  BookmarkStore jumped;  // from the list of bookmarks, before the chapter is laid out
  loadWithOne(jumped, work / "jumped", kSpine, page, anchor);
  EXPECT_FALSE(isParseOwed(jumped, nullptr, -1));
  EXPECT_EQ(StarAnchoring::textOffset(jumped, starsOf(jumped).at(0), epub), offset);
  const auto name = StarAnchoring::owed(jumped, nullptr, -1);
  ASSERT_TRUE(name) << "its offset taken for this format's, it needs a name for the next";
  EXPECT_TRUE(name->isName);

  BookmarkStore store;
  loadWithOne(store, work / "shown", kSpine, page, anchor);
  EXPECT_FALSE(isParseOwed(store, &b, kSpine)) << "found without a parse";
  EXPECT_EQ(StarAnchoring::step(store, epub, &b, kSpine), StarAnchoring::Work::Cheap);
  EXPECT_TRUE(pageHolds(b, starsOf(store).at(0).bookmark.pageNumber, offset));
  EXPECT_EQ(StarAnchoring::knownOffset(starsOf(store).at(0).anchor), offset);
  EXPECT_EQ(StarAnchoring::step(store, epub, &b, kSpine), StarAnchoring::Work::Parsed);
  EXPECT_FALSE(starsOf(store).at(0).anchor.xpath.empty());
  EXPECT_EQ(StarAnchoring::step(store, epub, &b, kSpine), StarAnchoring::Work::None);
  std::error_code ec;  // Windows keeps a file open for a moment; a leftover temp dir is harmless
  fs::remove_all(work, ec);
}

// One whose XPath names no text of this book (a book file replaced by another edition) goes by that offset as well.
TEST(StarredPageWithoutAName, NorWithOneThatDoesNotResolve) {
  const auto work = fs::temp_directory_path() / ("starred_page_unresolved_" + std::to_string(::getpid()));
  fs::remove_all(work);
  fs::create_directories(work);
  auto epub = std::make_shared<Epub>(std::string(CORPUS_DIR) + "/test_wrapped_paragraphs.epub", work.string());
  ASSERT_TRUE(epub->load(true));
  epub->setupCacheDir();
  GfxRenderer renderer;
  constexpr int kSpine = 1;
  Section b(epub, kSpine, renderer);
  ASSERT_TRUE(b.createSectionFile(layoutB(), {}, true));
  ASSERT_TRUE(b.loadSectionFile(layoutB()));
  ASSERT_GT(b.pageCount, 2);
  const auto offset = b.getVisibleTextOffsetForPage(static_cast<uint16_t>(b.pageCount - 1));
  ASSERT_TRUE(offset.has_value());

  StarAnchor anchor;
  anchor.layout = 2;  // no layout here
  anchor.pageCount = 1;
  anchor.offset = *offset;
  anchor.offsetFormat = static_cast<uint8_t>(Section::formatVersion() - 1);
  anchor.xpath = "/body/DocFragment[2]/body/section[99]/p[99]/text().0";
  BookmarkStore store;
  loadWithOne(store, work / "stars", kSpine, 0, anchor);
  settle(store, epub, &b, kSpine);
  const uint16_t page = starsOf(store).at(0).bookmark.pageNumber;
  EXPECT_TRUE(pageHolds(b, page, *offset)) << "page " << page;

  // With no offset at all it keeps its page. To find that out takes a parse, and the file says so from then on.
  anchor.offset = StarAnchor::kNoOffset;
  anchor.offsetFormat = 0;
  BookmarkStore lost;
  loadWithOne(lost, work / "lost", kSpine, 1, anchor);
  EXPECT_EQ(settle(lost, epub, &b, kSpine), 1);
  BookmarkStore again;
  again.load((work / "lost").string());
  EXPECT_EQ(settle(again, epub, &b, kSpine), 0);
  const auto star = starsOf(again).at(0);
  EXPECT_EQ(star.bookmark.pageNumber, 1);
  EXPECT_EQ(star.anchor.xpath, anchor.xpath) << "another firmware may find it";
  EXPECT_TRUE(star.anchor.isLost(Section::formatVersion()));
  EXPECT_EQ(StarAnchoring::textOffset(again, star, epub), std::nullopt);
  std::error_code ec;  // Windows keeps a file open for a moment; a leftover temp dir is harmless
  fs::remove_all(work, ec);
}

// The chapter that cannot be read for a moment (a card error, no memory) says nothing about the XPath: the star goes by
// the old offset for now, which is not written down as this format's, and the XPath is asked again.
TEST(StarredPageWithoutAName, NorForGoodWithOneThatCouldNotBeLookedFor) {
  const auto work = fs::temp_directory_path() / ("starred_page_unsearched_" + std::to_string(::getpid()));
  fs::remove_all(work);
  fs::create_directories(work);
  const fs::path book = work / "book.epub";
  const fs::path away = work / "away.epub";
  fs::copy_file(std::string(CORPUS_DIR) + "/test_wrapped_paragraphs.epub", book);
  auto epub = std::make_shared<Epub>(book.generic_string(), work.string());
  ASSERT_TRUE(epub->load(true));
  epub->setupCacheDir();
  GfxRenderer renderer;
  constexpr int kSpine = 1;
  Section a(epub, kSpine, renderer);
  ASSERT_TRUE(a.createSectionFile(layoutA(), {}, true));
  Section b(epub, kSpine, renderer);
  ASSERT_TRUE(b.createSectionFile(layoutB(), {}, true));
  ASSERT_TRUE(b.loadSectionFile(layoutB()));
  ASSERT_GT(b.pageCount, 2);
  const auto page = static_cast<uint16_t>(a.pageCount - 1);
  StarAnchor anchor = StarAnchoring::forPage(a, page);
  const uint32_t offset = anchor.offset;
  anchor.xpath = ChapterXPathIndexer::findXPathForVisibleOffset(epub, kSpine, offset);
  ASSERT_FALSE(anchor.xpath.empty());
  anchor.offset = 0;  // counted otherwise by that format
  anchor.offsetFormat = static_cast<uint8_t>(Section::formatVersion() - 1);

  BookmarkStore store;
  loadWithOne(store, work / "shown", kSpine, page, anchor);
  BookmarkStore jumped;
  loadWithOne(jumped, work / "jumped", kSpine, page, anchor);
  // With no old offset either there is nothing to go by: it waits as it is, and is not asked for over and over.
  StarAnchor bare = anchor;
  bare.offset = StarAnchor::kNoOffset;
  bare.offsetFormat = 0;
  BookmarkStore waiting;
  loadWithOne(waiting, work / "waiting", kSpine, page, bare);
  fs::rename(book, away);
  settle(store, epub, &b, kSpine);
  EXPECT_EQ(starsOf(store).at(0).bookmark.pageNumber, 0) << "the old offset's page";
  EXPECT_EQ(StarAnchoring::knownOffset(starsOf(store).at(0).anchor), std::nullopt);
  EXPECT_EQ(StarAnchoring::textOffset(jumped, starsOf(jumped).at(0), epub), 0u);
  EXPECT_EQ(StarAnchoring::knownOffset(starsOf(jumped).at(0).anchor), std::nullopt);
  EXPECT_EQ(StarAnchoring::step(waiting, epub, &b, kSpine), StarAnchoring::Work::Refused);
  EXPECT_EQ(StarAnchoring::textOffset(waiting, starsOf(waiting).at(0), epub), std::nullopt);
  EXPECT_EQ(starsOf(waiting).at(0).bookmark.pageNumber, page);
  EXPECT_FALSE(starsOf(waiting).at(0).anchor.isLost(Section::formatVersion()));

  fs::rename(away, book);
  settle(store, epub, &a, kSpine);
  EXPECT_EQ(starsOf(store).at(0).bookmark.pageNumber, page);
  EXPECT_EQ(StarAnchoring::knownOffset(starsOf(store).at(0).anchor), offset);
  EXPECT_EQ(StarAnchoring::textOffset(jumped, starsOf(jumped).at(0), epub), offset);
  settle(waiting, epub, &b, kSpine);
  EXPECT_TRUE(pageHolds(b, starsOf(waiting).at(0).bookmark.pageNumber, offset));
  std::error_code ec;  // Windows keeps a file open for a moment; a leftover temp dir is harmless
  fs::remove_all(work, ec);
}

namespace {
// One book of the corpus opened as the reader opens it, with its cache under a folder of this process's own.
struct OpenedBook {
  fs::path work;
  std::shared_ptr<Epub> epub;
  explicit OpenedBook(const std::string& name) {
    work = fs::temp_directory_path() / ("older_bookmark_" + std::to_string(::getpid()) + "_" + name);
    fs::remove_all(work);
    fs::create_directories(work);
    epub = std::make_shared<Epub>(std::string(CORPUS_DIR) + "/" + name, work.string());
    EXPECT_TRUE(epub->load(true));
    epub->setupCacheDir();
  }
  ~OpenedBook() {
    epub.reset();
    fs::remove_all(work);
  }
};
}  // namespace

// A cover has no text to name: the bookmark on it is tried once, on the first open, and goes by its offset from then
// on. No later open parses it again.
TEST(OlderBookmark, InAChapterWithNoTextIsTriedOnce) {
  const OpenedBook book("test_tables.epub");
  GfxRenderer renderer;
  constexpr int kCover = 0;
  Section section(book.epub, kCover, renderer);
  ASSERT_TRUE(section.createSectionFile(layoutA(), {}, true));
  ASSERT_TRUE(section.loadSectionFile(layoutA()));
  const auto offset = section.getVisibleTextOffsetForPage(0);
  ASSERT_TRUE(offset.has_value());
  ASSERT_TRUE(ChapterXPathIndexer::findXPathForVisibleOffset(book.epub, kCover, *offset).empty()) << "not a cover";
  writeVersion2(book.epub->getCachePath(), {{kCover, 0}});

  BookmarkStore store;
  store.load(book.epub->getCachePath());
  EXPECT_EQ(StarAnchoring::step(store, book.epub, &section, kCover), StarAnchoring::Work::Cheap);   // anchored
  EXPECT_EQ(StarAnchoring::step(store, book.epub, &section, kCover), StarAnchoring::Work::Parsed);  // naming tried
  EXPECT_EQ(StarAnchoring::step(store, book.epub, &section, kCover), StarAnchoring::Work::None);
  EXPECT_TRUE(starsOf(store).at(0).anchor.xpath.empty());
  EXPECT_NE(starsOf(store).at(0).anchor.layout, 0u);

  BookmarkStore again;
  again.load(book.epub->getCachePath());
  EXPECT_FALSE(isParseOwed(again, &section, kCover));
  EXPECT_EQ(StarAnchoring::step(again, book.epub, &section, kCover), StarAnchoring::Work::None);
}

// A page past the chapter's end in the layout it is first shown in is not this layout's page: the bookmark is left as
// it was, and the first layout that has the page anchors it there.
TEST(OlderBookmark, PastTheChaptersEndWaitsForALayoutThatHasThePage) {
  const OpenedBook book("test_wrapped_paragraphs.epub");
  GfxRenderer renderer;
  constexpr int kSpine = 1;
  Section a(book.epub, kSpine, renderer);
  ASSERT_TRUE(a.createSectionFile(layoutA(), {}, true));
  ASSERT_TRUE(a.loadSectionFile(layoutA()));
  Section b(book.epub, kSpine, renderer);
  ASSERT_TRUE(b.createSectionFile(layoutB(), {}, true));
  ASSERT_TRUE(b.loadSectionFile(layoutB()));
  ASSERT_GT(b.pageCount, a.pageCount) << "layout B must lay the chapter out in more pages";
  const auto page = static_cast<uint16_t>(b.pageCount - 1);
  writeVersion2(book.epub->getCachePath(), {{kSpine, page}});

  BookmarkStore store;
  store.load(book.epub->getCachePath());
  EXPECT_EQ(StarAnchoring::step(store, book.epub, &a, kSpine), StarAnchoring::Work::None);
  EXPECT_EQ(starsOf(store).at(0).bookmark.pageNumber, page);
  EXPECT_EQ(starsOf(store).at(0).anchor.layout, 0u);

  settle(store, book.epub, &b, kSpine);
  const auto star = starsOf(store).at(0);
  EXPECT_EQ(star.bookmark.pageNumber, page);
  EXPECT_EQ(star.anchor.layout, b.layoutFingerprint());
  EXPECT_EQ(StarAnchoring::knownOffset(star.anchor), b.getVisibleTextOffsetForPage(page));
  EXPECT_FALSE(star.anchor.xpath.empty());
}

// One change of layout moves every star of the chapter, however many, a while of looking up at a time, and each time
// writes the file once. A chapter with none to move writes nothing.
TEST(StarredPages, OfAChapterMoveAWhileAtATime) {
  const OpenedBook book("test_wrapped_paragraphs.epub");
  GfxRenderer renderer;
  constexpr int kSpine = 1;
  Section a(book.epub, kSpine, renderer);
  ASSERT_TRUE(a.createSectionFile(layoutA(), {}, true));
  ASSERT_TRUE(a.loadSectionFile(layoutA()));
  Section b(book.epub, kSpine, renderer);
  ASSERT_TRUE(b.createSectionFile(layoutB(), {}, true));
  ASSERT_TRUE(b.loadSectionFile(layoutB()));
  const auto page = static_cast<uint16_t>(a.pageCount - 1);
  const StarAnchor anchor = StarAnchoring::forPage(a, page);
  ASSERT_FALSE(pageHolds(b, page, anchor.offset)) << "the page number alone must not do";

  constexpr size_t kStars = 600;
  const std::string path = bookmark_file::starsPath(book.epub->getCachePath());
  ASSERT_TRUE(bookmark_file::replaceFile("TST", path, [&](bookmark_file::CardOut& to) {
    bookmark_file::StarWriter file(to, path, kStars + 1);
    file.add(Bookmark{0, 0, {}}, StarAnchor{});
    for (size_t i = 0; i < kStars; ++i) file.add(Bookmark{kSpine, page, "star " + std::to_string(i)}, anchor);
    return file.finish();
  }));
  BookmarkStore store;
  store.load(book.epub->getCachePath());
  ASSERT_EQ(store.count(), kStars + 1);

  int writes = 0;
  store.beforeWriting([&writes] { ++writes; });
  int calls = 0;
  {
    const host_clock::Ticking tick(5);
    while (StarAnchoring::settleKnown(store, b, kSpine)) ++calls;
  }
  EXPECT_GT(calls, 1) << "all at once: the reader would wait";
  EXPECT_LT(calls, 60);
  EXPECT_EQ(writes, calls);
  const auto stars = starsOf(store);
  ASSERT_EQ(stars.size(), kStars + 1);
  EXPECT_EQ(stars[0].bookmark, (Bookmark{0, 0, {}}));
  EXPECT_EQ(stars[0].anchor.layout, 0u) << "of another chapter";
  for (size_t i = 1; i < stars.size(); ++i) {
    EXPECT_EQ(stars[i].bookmark.name, "star " + std::to_string(i - 1));
    EXPECT_EQ(stars[i].anchor.layout, b.layoutFingerprint()) << i;
    EXPECT_TRUE(pageHolds(b, stars[i].bookmark.pageNumber, anchor.offset)) << i;
  }
}

namespace {
// The chapter's file cut in the middle, behind the pages: its page numbers stand, where each page starts is gone.
void cutPageTable(const OpenedBook& book, const Section& section) {
  for (const auto& entry : fs::recursive_directory_iterator(book.work)) {
    if (entry.is_regular_file() && entry.path().generic_string().find("/spines/") != std::string::npos) {
      fs::resize_file(entry.path(), entry.file_size() / 2);
    }
  }
  ASSERT_FALSE(section.getVisibleTextOffsetForPage(1));
}

// A folder where the new bookmarks file is to be written: the card refuses it.
struct RefusedFile {
  fs::path path;
  explicit RefusedFile(const OpenedBook& book) : path(bookmark_file::starsPath(book.epub->getCachePath()) + ".part") {
    fs::create_directory(path);
  }
  ~RefusedFile() { fs::remove(path); }
};

// Stars on these pages of `section`, counted in a layout nobody has.
void starElsewhere(BookmarkStore& store, const OpenedBook& book, const Section& section, const int spine,
                   const std::vector<uint16_t>& pages, const bool isOffsetKnown) {
  store.load(book.epub->getCachePath());
  for (const uint16_t page : pages) {
    StarAnchor anchor = StarAnchoring::forPage(section, page);
    ASSERT_NE(anchor.offset, StarAnchor::kNoOffset);
    anchor.xpath = ChapterXPathIndexer::findXPathForVisibleOffset(book.epub, spine, anchor.offset);
    ASSERT_FALSE(anchor.xpath.empty());
    anchor.layout = 2;
    anchor.pageCount = 1;
    if (!isOffsetKnown) {
      anchor.offset = StarAnchor::kNoOffset;
      anchor.offsetFormat = 0;
    }
    ASSERT_TRUE(store.toggle(static_cast<uint16_t>(spine), page, anchor));
  }
  ASSERT_TRUE(store.save());
  store.load(book.epub->getCachePath());
  ASSERT_EQ(store.count(), pages.size());
}
}  // namespace

// Its text is found and no page for it: that is no reason to stop, as a card that takes nothing is, and the chapter's
// other stars have their turn.
TEST(StarredPages, OneThatFindsNoPageLeavesTheOthersTheirTurn) {
  const OpenedBook book("test_wrapped_paragraphs.epub");
  GfxRenderer renderer;
  constexpr int kSpine = 1;
  Section section(book.epub, kSpine, renderer);
  ASSERT_TRUE(section.createSectionFile(layoutB(), {}, true));
  ASSERT_TRUE(section.loadSectionFile(layoutB()));
  ASSERT_GT(section.pageCount, 2);
  const auto last = static_cast<uint16_t>(section.pageCount - 1);
  const auto wanted = std::vector{section.getVisibleTextOffsetForPage(1), section.getVisibleTextOffsetForPage(last)};
  BookmarkStore store;
  ASSERT_NO_FATAL_FAILURE(starElsewhere(store, book, section, kSpine, {1, last}, false));
  ASSERT_NO_FATAL_FAILURE(cutPageTable(book, section));

  EXPECT_EQ(StarAnchoring::step(store, book.epub, &section, kSpine), StarAnchoring::Work::Parsed);
  EXPECT_EQ(StarAnchoring::step(store, book.epub, &section, kSpine), StarAnchoring::Work::Parsed);
  EXPECT_EQ(StarAnchoring::step(store, book.epub, &section, kSpine), StarAnchoring::Work::None);
  const auto stars = starsOf(store);
  for (size_t i = 0; i < stars.size(); ++i) {
    EXPECT_EQ(StarAnchoring::knownOffset(stars[i].anchor), wanted[i]) << "and a parse is not needed again";
    EXPECT_EQ(stars[i].anchor.layout, 2u);
  }
}

// In a chapter that was cut short no star behind the cut finds a page. All of them were looked up in one go, at every
// show of the chapter, with the reader waiting: one page's lookup is a few milliseconds on a reader.
TEST(StarredPages, ManyThatFindNoPageAreLookedAtAFewAtATime) {
  const OpenedBook book("test_wrapped_paragraphs.epub");
  GfxRenderer renderer;
  constexpr int kSpine = 1;
  Section section(book.epub, kSpine, renderer);
  ASSERT_TRUE(section.createSectionFile(layoutB(), {}, true));
  ASSERT_TRUE(section.loadSectionFile(layoutB()));
  BookmarkStore store;
  ASSERT_NO_FATAL_FAILURE(starElsewhere(store, book, section, kSpine, {1}, true));
  const auto star = starsOf(store).at(0);
  constexpr size_t kStars = 600;
  const std::string path = bookmark_file::starsPath(book.epub->getCachePath());
  ASSERT_TRUE(bookmark_file::replaceFile("TST", path, [&](bookmark_file::CardOut& to) {
    bookmark_file::StarWriter file(to, path, kStars);
    for (size_t i = 0; i < kStars; ++i) {
      file.add(Bookmark{star.bookmark.spineIndex, star.bookmark.pageNumber, "star " + std::to_string(i)}, star.anchor);
    }
    return file.finish();
  }));
  store.load(book.epub->getCachePath());
  ASSERT_EQ(store.count(), kStars);
  ASSERT_NO_FATAL_FAILURE(cutPageTable(book, section));

  const host_clock::Ticking tick(5);
  size_t from = 0;
  int calls = 0;
  for (size_t before = 0; StarAnchoring::settleSome(store, section, kSpine, from) == StarAnchoring::Settled::LookOn;
       before = from) {
    ASSERT_GT(from, before) << "each goes on where the last one stopped";
    ++calls;
  }
  EXPECT_GT(calls, 1);
  EXPECT_LT(calls, 60);
  EXPECT_EQ(from, kStars) << "every one had its turn";
}

// A long chapter is laid out for minutes, and a star set meanwhile is on the card before the end of that.
TEST(StarredPages, OneSetWhileTheChapterIsLaidOutIsOnTheCardBeforeItsEnd) {
  const OpenedBook book("test_wrapped_paragraphs.epub");
  GfxRenderer renderer;
  constexpr int kSpine = 1;
  Section section(book.epub, kSpine, renderer);
  BookmarkStore store;
  store.load(book.epub->getCachePath());
  LookAheadGate::StarSave saves;
  const auto at = [&] { return LookAheadGate::Reader{.hasPage = true, .isLayingOut = section.hasActiveBuild()}; };
  const host_clock::Ticking tick(1);
  auto step = Section::BuildStep::More;
  while (section.activeBuildPageCount() < 1) {
    step = section.stepSectionBuild(layoutB(), /*budgetMs=*/1);
    ASSERT_EQ(step, Section::BuildStep::More);
  }
  const StarAnchor anchor = StarAnchoring::forPage(section, 0);
  ASSERT_TRUE(store.toggle(kSpine, 0, anchor));
  ASSERT_TRUE(section.hasActiveBuild());
  ASSERT_TRUE(saves.isDue(store, at()));
  EXPECT_TRUE(saves.run(store, at()));
  ASSERT_TRUE(section.hasActiveBuild()) << "the layout goes on";
  {
    BookmarkStore afterReset;
    afterReset.load(book.epub->getCachePath());
    EXPECT_TRUE(afterReset.has(kSpine, 0));
  }
  while (step == Section::BuildStep::More) step = section.stepSectionBuild(layoutB(), /*budgetMs=*/1);
  ASSERT_EQ(step, Section::BuildStep::Done);
  ASSERT_TRUE(section.loadSectionFile(layoutB()));
  settle(store, book.epub, &section, kSpine);
  const auto stars = starsOf(store);
  ASSERT_EQ(stars.size(), 1u);
  EXPECT_EQ(stars[0].bookmark.pageNumber, 0);
  EXPECT_EQ(stars[0].anchor.offset, anchor.offset);
  EXPECT_FALSE(stars[0].anchor.xpath.empty()) << "named after the layout";
}

// It is due at every look, and each time a whole new file was written, only to be thrown away.
TEST(StarredPages, OneThatFindsNoPageCostsNoFile) {
  const OpenedBook book("test_wrapped_paragraphs.epub");
  GfxRenderer renderer;
  constexpr int kSpine = 1;
  Section section(book.epub, kSpine, renderer);
  ASSERT_TRUE(section.createSectionFile(layoutB(), {}, true));
  ASSERT_TRUE(section.loadSectionFile(layoutB()));
  BookmarkStore store;
  ASSERT_NO_FATAL_FAILURE(starElsewhere(store, book, section, kSpine, {1, 2}, true));
  ASSERT_NO_FATAL_FAILURE(cutPageTable(book, section));
  FailedSaves::take();
  const RefusedFile refused(book);
  EXPECT_FALSE(StarAnchoring::settleKnown(store, section, kSpine));
  EXPECT_FALSE(FailedSaves::take()) << "a file was begun";
}

// No screen says that a star could not follow its text.
TEST(StarredPages, AMoveTheCardRefusesIsNoted) {
  const OpenedBook book("test_wrapped_paragraphs.epub");
  GfxRenderer renderer;
  constexpr int kSpine = 1;
  Section section(book.epub, kSpine, renderer);
  ASSERT_TRUE(section.createSectionFile(layoutB(), {}, true));
  ASSERT_TRUE(section.loadSectionFile(layoutB()));
  for (const bool isOffsetKnown : {true, false}) {
    BookmarkStore store;
    ASSERT_NO_FATAL_FAILURE(starElsewhere(store, book, section, kSpine, {1}, isOffsetKnown));
    FailedSaves::take();
    {
      const RefusedFile refused(book);
      EXPECT_NE(StarAnchoring::step(store, book.epub, &section, kSpine), StarAnchoring::Work::Cheap);
    }
    EXPECT_TRUE(FailedSaves::take());
    EXPECT_FALSE(store.takeSaveFailure()) << "told by one of them";
    EXPECT_EQ(settle(store, book.epub, &section, kSpine), isOffsetKnown ? 0 : 1);
    EXPECT_FALSE(FailedSaves::take());
    EXPECT_FALSE(store.toggle(kSpine, 1));
    EXPECT_TRUE(store.save());
  }
}

INSTANTIATE_TEST_SUITE_P(Corpus, StarredPageRelayout, testing::ValuesIn(corpusBooks()),
                         [](const testing::TestParamInfo<std::string>& info) {
                           std::string name = fs::path(info.param).stem().string();
                           for (char& c : name) {
                             if (!std::isalnum(static_cast<unsigned char>(c))) c = '_';
                           }
                           return name;
                         });
