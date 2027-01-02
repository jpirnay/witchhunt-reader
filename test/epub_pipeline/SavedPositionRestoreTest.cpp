// A saved position -- progress.bin on a reopen, a link Back entry on Back -- is a page, the paragraph
// under it and the chapter's page count at the time (EpubNavigationTarget::makeSavedPage). This pins
// how one resolves against a real built chapter.
//
// Issue #604: Back from a footnote landed about four pages before the page the reader had left. The
// Back stack resolved its entry through the paragraph, and a paragraph maps to the FIRST page its
// index covers: where a paragraph running over page breaks starts, or the first of a run of pages
// sharing one index, which is what a chapter with only some body-child <p>s gives. Moby-Dick on the
// host: 73 of 870 pages came back early, by up to 19 pages. The saved page is exact while the chapter
// keeps its layout, which coming back from a note always does.
#include <Arduino.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "CrossPointPosition.h"
#include "Epub.h"
#include "Epub/Page.h"
#include "Epub/Section.h"
#include "Epub/blocks/ImageBlock.h"
#include "Epub/parsers/ChapterHtmlSlimParser.h"
#include "GfxRenderer.h"
#include "SyntheticBook.h"
#include "src/BookmarkStore.h"
#include "src/CrossPointState.h"
#include "src/StarAnchoring.h"
#include "src/activities/reader/EpubNavigationTarget.h"
#include "src/activities/reader/EpubProgressRecord.h"
#include "test/bookmarks/StoreContents.h"
#include "test/shims/HostTempDir.h"

namespace fs = std::filesystem;

namespace {

constexpr int kSpine = 1;         // the unwrapped chapter: its pages carry paragraph anchors
constexpr int kWrappedSpine = 0;  // <body><div><p>, as Calibre writes it: no page has a paragraph anchor
const std::string kFixture = std::string(CORPUS_DIR) + "/test_wrapped_paragraphs.epub";

Section::BuildParams params(const uint16_t viewportHeight = 800) {
  Section::BuildParams p;
  p.fontId = 0;
  p.lineCompression = TextScale();
  p.extraParagraphSpacing = false;
  p.paragraphAlignment = 0;
  p.viewportWidth = 480;
  p.viewportHeight = viewportHeight;
  p.hyphenationEnabled = false;
  p.fontSizeNormalization = false;
  p.embeddedStyle = false;
  p.bionicReadingEnabled = false;
  p.inlineFootnotePreviews = false;
  p.imageRendering = 0;
  return p;
}

struct Built {
  std::shared_ptr<Epub> epub;
  std::unique_ptr<Section> section;
};

Built build(const std::string& tag, const int spine = kSpine, const uint16_t viewportHeight = 800) {
  const auto dir = hostTempDir() / "saved_position_restore_test" / tag;
  fs::remove_all(dir);
  fs::create_directories(dir);
  Built out;
  out.epub = std::make_shared<Epub>(kFixture, dir.string());
  EXPECT_TRUE(out.epub->load(true));
  out.epub->setupCacheDir();
  GfxRenderer renderer;
  out.section = std::make_unique<Section>(out.epub, spine, renderer);
  EXPECT_TRUE(out.section->createSectionFile(params(viewportHeight), {}, /*skipEviction=*/true));
  EXPECT_TRUE(out.section->loadSectionFile(params(viewportHeight)));
  return out;
}

// A page whose paragraph anchor resolves to an EARLIER page: the case the bug needs. The fixture
// has one (a paragraph running over a page break); asserting it keeps the tests below meaningful.
struct EarlyAnchor {
  int page = -1;
  uint16_t paragraph = 0;
  int paragraphPage = -1;
};

EarlyAnchor findEarlyAnchor(const Section& section) {
  for (uint16_t page = 1; page < static_cast<uint16_t>(section.pageCount); ++page) {
    const auto paragraph = section.getParagraphIndexForPage(page);
    if (!paragraph) continue;
    const auto back = section.getPageForParagraphIndex(*paragraph);
    if (back && *back < page) return {page, *paragraph, *back};
  }
  return {};
}

int resolve(const EpubNavigationTarget& target, Section& section, const int spine = kSpine) {
  section.currentPage = 0;
  target.resolveInto(section, spine);
  return section.currentPage;
}

// `offset` falls on `page`: the page starts at or before it, and the next start is past it.
void expectOffsetOnPage(const Section& section, const int page, const uint32_t offset) {
  const auto start = section.getVisibleTextOffsetForPage(static_cast<uint16_t>(page));
  ASSERT_TRUE(start.has_value());
  EXPECT_LE(*start, offset);
  if (const auto after = section.getVisibleTextOffsetAfterPage(static_cast<uint16_t>(page))) {
    EXPECT_GT(*after, offset);
  }
}

}  // namespace

// The regression: the chapter is laid out as it was when the position was saved, so Back lands on
// the saved page itself, not where its paragraph starts.
TEST(SavedPositionRestore, AnUnchangedChapterLandsOnTheSavedPage) {
  auto built = build("unchanged");
  const auto early = findEarlyAnchor(*built.section);
  ASSERT_GE(early.page, 0) << "fixture must have a page whose paragraph starts on an earlier page";

  const auto target =
      EpubNavigationTarget::makeSavedPage(kSpine, early.page, built.section->pageCount, early.paragraph);
  EXPECT_EQ(resolve(target, *built.section), early.page)
      << "p[" << early.paragraph << "] starts on page " << early.paragraphPage << "; Back must not go there";
}

// Home shows the percent saved with a synced place until the chapter is drawn again. 0 was saved there, and a book half
// read stood at 0 %.
TEST(SavedPositionRestore, ASyncedPlaceIsSavedWithItsPercent) {
  const auto built = build("synced_percent");
  const Epub& epub = *built.epub;
  const int chapterStart = epub.calculateProgress(kSpine, ProgressPpb()).percentHalfUp();
  const int halfWay = epub.calculateProgress(kSpine, ProgressPpb::of(1, 2)).percentHalfUp();
  ASSERT_GT(chapterStart, 0);
  ASSERT_GT(halfWay, chapterStart);
  const auto saved = [&epub](const EpubNavigationTarget& target, const int spine = kSpine) {
    const auto place = target.placeToSave(spine, nullptr);
    return place ? static_cast<int>(target.percentToSave(epub, spine, *place)) : -1;
  };

  CrossPointPosition remote{kSpine, 1, 0};
  remote.hasVisibleTextOffset = true;
  remote.visibleTextOffset = 500;
  EXPECT_EQ(saved(EpubNavigationTarget::makeSynced(remote)), chapterStart) << "a record that names no share";
  remote.spineShare = ProgressPpb::of(1, 2);
  EXPECT_EQ(saved(EpubNavigationTarget::makeSynced(remote)), halfWay) << "a text";
  remote.hasVisibleTextOffset = false;
  remote.hasParagraphIndex = true;
  remote.paragraphIndex = 3;
  EXPECT_EQ(saved(EpubNavigationTarget::makeSynced(remote)), halfWay) << "a paragraph";
  remote.hasParagraphIndex = false;
  EXPECT_EQ(saved(EpubNavigationTarget::makeSynced(remote)), halfWay) << "the share alone";

  // The place before a sync that took nothing over: a page of the layout then, or a share of the chapter.
  EpubProgressRecord before;
  before.spineIndex = kSpine;
  before.page = 3;
  before.pageCount = 6;
  EXPECT_EQ(saved(EpubNavigationTarget::makeFromRecord(before)), halfWay) << "a page";
  before.page = EpubProgressRecord::kShareParts / 2;
  before.pageCount = EpubProgressRecord::kShareParts;
  EXPECT_EQ(saved(EpubNavigationTarget::makeFromRecord(before)), halfWay) << "a share";

  const int last = epub.getSpineItemsCount() - 1;
  remote.spineIndex = last;
  remote.spineShare = ProgressPpb::of(1, 1);
  EXPECT_EQ(saved(EpubNavigationTarget::makeSynced(remote), last), 99) << "100 is a finished book";
}

// A chapter laid out anew since the save (another font, a firmware that moved the layout) has a
// different page count, and the saved page number no longer means anything: the paragraph does.
TEST(SavedPositionRestore, ARelaidOutChapterLandsOnTheSavedParagraph) {
  auto built = build("relaid_out");
  const auto early = findEarlyAnchor(*built.section);
  ASSERT_GE(early.page, 0);

  const auto target =
      EpubNavigationTarget::makeSavedPage(kSpine, early.page, built.section->pageCount + 3, early.paragraph);
  EXPECT_EQ(resolve(target, *built.section), early.paragraphPage);
}

// With no paragraph (a page none of whose paragraphs is counted, or a position saved mid-build) a
// relaid-out chapter rescales the page by the page counts instead.
TEST(SavedPositionRestore, ARelaidOutChapterWithoutAParagraphRescalesThePage) {
  auto built = build("rescaled");
  const int pages = built.section->pageCount;
  ASSERT_GT(pages, 2);

  const int savedPage = pages - 1;
  const int savedPageCount = pages * 2;
  const auto target = EpubNavigationTarget::makeSavedPage(kSpine, savedPage, savedPageCount, 0);
  // resolveInto's own arithmetic, so float rounding cannot make the two disagree by a page.
  const int rescaled =
      static_cast<int>(static_cast<float>(savedPage) / static_cast<float>(savedPageCount) * static_cast<float>(pages));
  ASSERT_NE(rescaled, savedPage);
  EXPECT_EQ(resolve(target, *built.section), rescaled);
}

// A synced record that names no text: its page was counted in another chapter, or not at all, and a chapter of 2196
// pages opened 93 % in for a record at 70 % (Murphy, 2026-12-26). The share is the chapter's own.
TEST(SavedPositionRestore, ASyncedShareLandsThereWhateverThePageCount) {
  auto built = build("synced_share", kSpine, /*viewportHeight=*/200);
  auto wrapped = build("synced_share_wrapped", kWrappedSpine, /*viewportHeight=*/200);
  const int pages = built.section->pageCount;
  ASSERT_GT(pages, 5);
  for (const int guess : {0, pages - 1, pages * 2}) {
    CrossPointPosition remote{kSpine, guess, guess * 2};
    remote.spineShare = ProgressPpb::of(1, 2);
    EXPECT_EQ(resolve(EpubNavigationTarget::makeSynced(remote), *built.section), pages / 2) << guess;

    // A paragraph or list item where the chapter counts none: the share again, not the guess, nor the last page.
    remote.hasParagraphIndex = true;
    remote.paragraphIndex = 3;
    EXPECT_EQ(resolve(EpubNavigationTarget::makeSynced(remote), *wrapped.section, kWrappedSpine),
              wrapped.section->pageCount / 2)
        << guess;
    CrossPointPosition item = remote;
    item.hasListItemIndex = true;
    item.listItemIndex = 3;
    EXPECT_EQ(resolve(EpubNavigationTarget::makeSynced(item), *wrapped.section, kWrappedSpine),
              wrapped.section->pageCount / 2)
        << guess;

    // Nor the paragraph of that number, in a chapter that has paragraphs and no list item.
    ASSERT_FALSE(built.section->getPageForListItemIndex(3).has_value());
    ASSERT_NE(*built.section->getPageForParagraphIndex(3), pages / 2);
    EXPECT_EQ(resolve(EpubNavigationTarget::makeSynced(item), *built.section), pages / 2) << guess;

    // A text goes before the share.
    remote.hasVisibleTextOffset = true;
    remote.visibleTextOffset = *built.section->getVisibleTextOffsetForPage(1);
    EXPECT_EQ(resolve(EpubNavigationTarget::makeSynced(remote), *built.section), 1) << guess;
  }
  // The chapter's start need not wait for its last page.
  CrossPointPosition start{kSpine, 0, 0};
  start.spineShare = ProgressPpb();
  EXPECT_EQ(EpubNavigationTarget::makeSynced(start).kind, EpubNavigationTarget::Kind::Page);
}

// Another font or size: the page number means nothing, the text does.
TEST(SavedPositionRestore, AnOffsetLandsOnTheSameTextUnderANewLayout) {
  auto before = build("offset_before");
  auto after = build("offset_after", kSpine, /*viewportHeight=*/500);
  ASSERT_NE(before.section->pageCount, after.section->pageCount);

  const int page = before.section->pageCount / 2;
  const auto offset = before.section->getVisibleTextOffsetForPage(static_cast<uint16_t>(page));
  ASSERT_TRUE(offset.has_value());
  const auto target = EpubNavigationTarget::makeSavedPage(kSpine, page, before.section->pageCount, 0, *offset);
  expectOffsetOnPage(*after.section, resolve(target, *after.section), *offset);
}

// A book left while its chapter is being laid out anew (a change in the reader, then Home before the build is done):
// the record takes the text the build was started for, and the page with the count of the layout given up.
TEST(SavedPositionRestore, AChapterLeftBeforeItsNewLayoutIsDoneComesBackToItsText) {
  auto before = build("left_before");
  auto after = build("left_after", kSpine, /*viewportHeight=*/500);
  const int pages = before.section->pageCount;
  const int page = pages / 2;
  const auto offset = before.section->getVisibleTextOffsetForPage(static_cast<uint16_t>(page));
  ASSERT_TRUE(offset.has_value());

  auto target = EpubNavigationTarget::makeVisibleOffset(*offset, page);
  target.cachedSpineIdx = kSpine;
  target.cachedPageCount = pages;
  const auto awaited = target.awaitedText(kSpine);
  ASSERT_TRUE(awaited.has_value());

  EpubProgressRecord record;
  record.spineIndex = kSpine;
  record.page = awaited->page;
  record.pageCount = awaited->pageCount;
  record.visibleOffset = awaited->offset;
  uint8_t bytes[EpubProgressRecord::kMaxSize] = {};
  const auto read = EpubProgressRecord::decode(bytes, record.encode(bytes, BookFormat::Epub), BookFormat::Epub);
  ASSERT_TRUE(read.has_value());
  EXPECT_EQ(read->page, page);
  EXPECT_EQ(read->pageCount, pages);
  ASSERT_TRUE(read->visibleOffset.has_value());

  const auto reopened =
      EpubNavigationTarget::makeSavedPage(kSpine, read->page, read->pageCount, 0, *read->visibleOffset);
  const int landed = resolve(reopened, *after.section);
  EXPECT_NE(landed, page) << "the page's number in the old layout says nothing in the new one";
  expectOffsetOnPage(*after.section, landed, *offset);
}

// A book left right after a second change of its layout, with pages turned in between that were laid out alone
// (EpubReaderActivity::goBackToWholeSection): the page and the paragraph in the record are from before those turns, the
// text is that of the page on screen. The text says where the book opens, in a new layout and in the old one.
TEST(SavedPositionRestore, TheTextWinsOverThePageAndTheParagraphOfAnotherPlace) {
  auto before = build("other_place_before");
  auto after = build("other_place_after", kSpine, /*viewportHeight=*/500);
  const int pages = before.section->pageCount;
  ASSERT_GT(pages, 2);
  for (int page = 0; page < pages; ++page) {
    const auto paragraph = before.section->getParagraphIndexForPage(static_cast<uint16_t>(page));
    for (int turnedTo = 0; turnedTo < pages; ++turnedTo) {
      SCOPED_TRACE("page " + std::to_string(page) + ", turned to " + std::to_string(turnedTo));
      const auto offset = before.section->getVisibleTextOffsetForPage(static_cast<uint16_t>(turnedTo));
      ASSERT_TRUE(offset.has_value());
      const auto target = EpubNavigationTarget::makeSavedPage(kSpine, page, pages, paragraph.value_or(0), *offset);
      expectOffsetOnPage(*after.section, resolve(target, *after.section), *offset);
      expectOffsetOnPage(*before.section, resolve(target, *before.section), *offset);
    }
  }
}

TEST(SavedPositionRestore, OnlyATargetThatWaitsForItsTextNamesIt) {
  EXPECT_FALSE(EpubNavigationTarget::makePage(4).awaitedText(kSpine).has_value());
  EXPECT_FALSE(EpubNavigationTarget::makeParagraph(4, 2).awaitedText(kSpine).has_value());
  // Read from the record as it stands.
  EXPECT_FALSE(EpubNavigationTarget::makeSavedPage(kSpine, 4, 9, 0, 1200).awaitedText(kSpine).has_value());
  // A page count of another spine item is none.
  auto target = EpubNavigationTarget::makeVisibleOffset(1200, 4);
  target.cachedSpineIdx = kSpine + 1;
  target.cachedPageCount = 9;
  EXPECT_EQ(target.awaitedText(kSpine)->pageCount, 0);
  EXPECT_EQ(target.awaitedText(kSpine + 1)->pageCount, 9);
}

// What a Calibre book needs: no page has a paragraph, and the page number was all there was.
TEST(SavedPositionRestore, AnOffsetLandsOnTheSameTextInAChapterWithoutParagraphs) {
  auto before = build("wrapped_before", kWrappedSpine);
  auto after = build("wrapped_after", kWrappedSpine, /*viewportHeight=*/500);
  ASSERT_GT(before.section->pageCount, 1);

  const int page = before.section->pageCount - 1;
  ASSERT_FALSE(before.section->getParagraphIndexForPage(static_cast<uint16_t>(page)).has_value())
      << "the fixture's wrapped chapter must have no paragraph anchors";
  const auto offset = before.section->getVisibleTextOffsetForPage(static_cast<uint16_t>(page));
  ASSERT_TRUE(offset.has_value());
  const auto target = EpubNavigationTarget::makeSavedPage(kWrappedSpine, page, before.section->pageCount, 0, *offset);
  expectOffsetOnPage(*after.section, resolve(target, *after.section, kWrappedSpine), *offset);
}

// The offset must cost the unchanged case nothing: every page comes back to itself, a page sharing
// its start with the next (an image before the text) included.
TEST(SavedPositionRestore, AnUnchangedChapterKeepsEveryPageWithAnOffset) {
  auto built = build("offset_unchanged");
  for (uint16_t page = 0; page < static_cast<uint16_t>(built.section->pageCount); ++page) {
    const auto offset = built.section->getVisibleTextOffsetForPage(page);
    ASSERT_TRUE(offset.has_value());
    const auto target = EpubNavigationTarget::makeSavedPage(kSpine, page, built.section->pageCount, 0, *offset);
    EXPECT_EQ(resolve(target, *built.section), page);
  }
}

// A chapter that was cut off for want of memory and is whole now has its first pages where they were, and more after
// them: a page that still starts on the saved text is the saved page, whatever the count says.
TEST(SavedPositionRestore, AChapterThatGotLongerKeepsItsPages) {
  auto built = build("got_longer", kSpine, /*viewportHeight=*/160);
  const int pages = built.section->pageCount;
  ASSERT_GT(pages, 4);
  const int cutAt = pages / 2;
  for (int page = 0; page < cutAt; ++page) {
    const auto offset = built.section->getVisibleTextOffsetForPage(static_cast<uint16_t>(page));
    ASSERT_TRUE(offset.has_value());
    const auto target = EpubNavigationTarget::makeSavedPage(kSpine, page, cutAt, 0, *offset);
    EXPECT_EQ(resolve(target, *built.section), page);
  }
}

// A new layout can have the old page count by chance. The paragraph path never looks, the offset
// does: the page no longer starts on the saved text.
TEST(SavedPositionRestore, AnOffsetSeesANewLayoutWithTheSamePageCount) {
  auto built = build("offset_same_count");
  const int pages = built.section->pageCount;
  ASSERT_GT(pages, 3);
  const auto offset = built.section->getVisibleTextOffsetForPage(static_cast<uint16_t>(pages - 1));
  ASSERT_TRUE(offset.has_value());
  const auto target = EpubNavigationTarget::makeSavedPage(kSpine, /*page=*/1, pages, 0, *offset);
  EXPECT_EQ(resolve(target, *built.section), pages - 1);
}

// A build shows the page as soon as it knows it, and what it says then has to be what the finished
// cache says, or the reader would land on one page and be moved to another.
TEST(SavedPositionRestore, ALiveBuildAnswersAsTheFinishedChapterWill) {
  // Short pages, so that a page in the middle has plenty after it: an offset is only known once a later page has
  // started.
  constexpr uint16_t kShortPage = 160;
  auto reference = build("offset_reference", kSpine, kShortPage);
  ASSERT_GT(reference.section->pageCount, 8);
  const auto offset =
      reference.section->getVisibleTextOffsetForPage(static_cast<uint16_t>(reference.section->pageCount / 2));
  ASSERT_TRUE(offset.has_value());

  const auto dir = hostTempDir() / "saved_position_restore_test" / "offset_live";
  fs::remove_all(dir);
  fs::create_directories(dir);
  auto epub = std::make_shared<Epub>(kFixture, dir.string());
  ASSERT_TRUE(epub->load(true));
  epub->setupCacheDir();
  GfxRenderer renderer;
  Section section(epub, kSpine, renderer);
  std::optional<uint16_t> answered;
  {
    const host_clock::Ticking tick(1);  // or the budget never runs out, and there is no mid-build to ask in
    for (int i = 0; i < 200000; ++i) {
      const Section::BuildStep step = section.stepSectionBuild(params(kShortPage), /*budgetMs=*/1);
      if (!answered && section.hasActiveBuild()) answered = section.activeBuildPageForVisibleOffset(*offset);
      if (step == Section::BuildStep::Done || step == Section::BuildStep::Failed) break;
    }
  }
  ASSERT_TRUE(answered.has_value()) << "a page in the middle of the chapter must be known before the build ends";
  ASSERT_TRUE(section.loadSectionFile(params(kShortPage)));
  EXPECT_EQ(answered, section.getPageForVisibleTextOffset(*offset));
}

// A sync pushed, cancelled or failed leaves the place the reader saved before it, with its text. A cancelled or failed
// one used to write its own page over that, a bare number, and once the chapter was laid out anew the book opened pages
// off (X3, 2026-12-26).
TEST(SavedPositionRestore, OnlyAnAppliedRemotePlaceGoesOverTheSavedOne) {
  using Intent = KOReaderSyncIntentState;
  using Outcome = KOReaderSyncOutcomeState;
  for (const Intent intent :
       {Intent::COMPARE, Intent::PULL_REMOTE, Intent::PUSH_LOCAL, Intent::AUTO_PUSH, Intent::AUTO_PULL}) {
    for (const Outcome outcome : {Outcome::NONE, Outcome::PENDING, Outcome::CANCELLED, Outcome::FAILED,
                                  Outcome::UPLOAD_COMPLETE, Outcome::APPLIED_REMOTE}) {
      SCOPED_TRACE(std::to_string(static_cast<int>(intent)) + "/" + std::to_string(static_cast<int>(outcome)));
      KOReaderSyncSessionState session;
      session.intent = intent;
      session.outcome = outcome;
      const bool applied = outcome == Outcome::APPLIED_REMOTE;
      EXPECT_EQ(session.leavesSavedPlace(/*savedPlace=*/true), !applied);
      // Without one the session's page is all there is, but for a pull at the open: that was handed none.
      EXPECT_EQ(session.leavesSavedPlace(/*savedPlace=*/false), !applied && intent == Intent::AUTO_PULL);
    }
  }
}

// A chapter given up for another layout of it while the reader is in the middle: the orientation cycled or the reader
// turned, and turned back before the chapter is laid out sideways. The upright layout is on the card, so the second
// turn loads it at once. The count of the pages laid out so far was taken for the chapter's, and the page scaled by it:
// page 11 of 60 came back as page 55.
namespace {

constexpr uint16_t kUprightWidth = 480;
constexpr uint16_t kSidewaysWidth = 260;  // more pages, so no page number means the same in both

Section::BuildParams turnedParams(const uint16_t viewportWidth) {
  Section::BuildParams p = params(/*viewportHeight=*/160);
  p.viewportWidth = viewportWidth;
  return p;
}

fs::path emptyDir(const std::string& tag) {
  const auto dir = hostTempDir() / "saved_position_restore_test" / tag;
  fs::remove_all(dir);
  fs::create_directories(dir);
  return dir;
}

std::shared_ptr<Epub> fixtureBook(const std::string& tag) {
  auto epub = std::make_shared<Epub>(kFixture, emptyDir(tag).string());
  EXPECT_TRUE(epub->load(true));
  epub->setupCacheDir();
  return epub;
}

// The reader's section and target, moved as EpubReaderActivity moves them.
class TurnedReader {
 public:
  explicit TurnedReader(const std::string& tag) : TurnedReader(fixtureBook(tag), kSpine) {}
  // `cellTexts`: how many table cells the upright build has the memory for. It ends at the next one.
  TurnedReader(std::shared_ptr<Epub> epub, const int spine, const size_t cellTexts = SIZE_MAX)
      : spine_(spine), epub_(std::move(epub)) {
    section = std::make_unique<Section>(epub_, spine_, renderer_);
    tableCellTextsLeft() = cellTexts;
    EXPECT_TRUE(section->createSectionFile(turnedParams(kUprightWidth), {}, /*skipEviction=*/true));
    tableCellTextsLeft() = SIZE_MAX;
    loadUpright();
  }

  // The layout on the card, and the page the target names in it.
  int loadUpright() { return load(kUprightWidth); }
  int load(const uint16_t viewportWidth) {
    section = std::make_unique<Section>(epub_, spine_, renderer_);
    EXPECT_TRUE(section->loadSectionFile(turnedParams(viewportWidth)));
    target.resolveInto(*section, spine_);
    noteLanded();
    target = EpubNavigationTarget::makePage(section->currentPage);
    target.cachedPageCount = section->pageCount;
    target.cachedSpineIdx = spine_;
    return section->currentPage;
  }

  void goTo(const int page) {
    section->currentPage = page;
    landed_.reset();
    target = EpubNavigationTarget::makePage(page);
    if (!section->hasActiveBuild()) {
      target.cachedPageCount = section->pageCount;
      target.cachedSpineIdx = spine_;
    }
  }

  // EpubReaderActivity::resetSectionKeepingPosition().
  void giveUpLayout() {
    target = target.acrossRelayout(*section, spine_, landed_, readingOffset());
    section.reset();
  }
  // EpubReaderActivity::afterCurrentSectionSlice(), for a build given up for one with more memory. `start` where the
  // page it drew last starts, for one that failed.
  void giveUpBuild(const std::optional<uint32_t> start = std::nullopt) {
    const auto offset = readingOffset();
    target = target.acrossRebuild(*section, spine_, landed_, offset ? offset : start);
    section.reset();
  }

  // The section a build that came to nothing leaves (EpubReaderActivity::buildSection()).
  void failToLayOut() { section = std::make_unique<Section>(epub_, spine_, renderer_); }

  // Lays the chapter out until `reached` says so, the build still under way.
  template <class Reached>
  void buildSidewaysUntil(Reached&& reached) {
    buildUntil(kSidewaysWidth, reached);
  }
  template <class Reached>
  void buildUntil(const uint16_t viewportWidth, Reached&& reached) {
    if (!section) {
      section = std::make_unique<Section>(epub_, spine_, renderer_);
      section->currentPage = target.kind == EpubNavigationTarget::Kind::Page ? target.page : target.fallbackPage;
    }
    const host_clock::Ticking tick(1);
    for (int i = 0; i < 200000; ++i) {
      ASSERT_EQ(section->stepSectionBuild(turnedParams(viewportWidth), /*budgetMs=*/1), Section::BuildStep::More)
          << "the build ended before what the test waits for";
      if (section->hasActiveBuild() && reached(*section)) return;
    }
    FAIL() << "the build never got there";
  }

  // The build comes to what the target waits for, and its page is shown (afterCurrentSectionSlice): the page of a text,
  // or of a number as soon as there is one.
  void buildSidewaysToTarget() { buildToTarget(kSidewaysWidth); }
  void buildToTarget(const uint16_t viewportWidth) {
    if (target.kind == EpubNavigationTarget::Kind::Page) {
      buildUntil(viewportWidth, [&](const Section& s) { return s.activeBuildPageCount() > target.page; });
      return;
    }
    ASSERT_EQ(target.kind, EpubNavigationTarget::Kind::VisibleOffset);
    std::optional<int> page;
    buildUntil(viewportWidth, [&](const Section&) { return (page = target.pageIn(*section)).has_value(); });
    if (::testing::Test::HasFatalFailure()) return;
    section->currentPage = *page;
    noteLanded();
    target = EpubNavigationTarget::makePage(section->currentPage);
  }

  // A page turned while the chapter is laid out (EpubReaderActivity::stepPageStateLocked()).
  void turnDuringBuild(const bool forward) {
    ASSERT_TRUE(section->hasActiveBuild());
    if (!target.turnsDuringBuild(section->activeBuildPageCount())) return;  // swallowed: no page to turn from
    goTo(section->currentPage + (forward ? 1 : -1));
  }

  // The build ends and the reader is put on a page (EpubReaderActivity::afterCurrentSectionSlice()). True when that is
  // the first of the next chapter.
  bool landsInNextChapter() {
    finishSideways();
    if (target.kind == EpubNavigationTarget::Kind::Page && !target.ofAnotherLayout()) {
      return section->currentPage >= section->pageCount;
    }
    target.resolveInto(*section, spine_);
    return false;
  }

  // The book left now, and opened again under the layout before it: the page it opens on. -1 where nothing is saved.
  int reopenedUpright() {
    const auto place = target.placeToSave(spine_, section.get());
    if (!place) return -1;
    EpubProgressRecord record;
    record.spineIndex = spine_;
    record.page = place->page;
    record.pageCount = place->pageCount;
    record.paragraph = place->paragraph;
    if (place->text) {
      record.visibleOffset = place->text->offset;
      record.picture = place->text->picture;
    }
    uint8_t bytes[EpubProgressRecord::kMaxSize] = {};
    const auto read = EpubProgressRecord::decode(bytes, record.encode(bytes, BookFormat::Epub), BookFormat::Epub);
    EXPECT_TRUE(read.has_value());
    section.reset();
    target = EpubNavigationTarget::makeFromRecord(*read);
    return loadUpright();
  }

  // The rest of the chapter.
  void finishSideways() { finish(kSidewaysWidth); }
  void finish(const uint16_t viewportWidth) {
    const int page = section ? section->currentPage : 0;
    if (!section) section = std::make_unique<Section>(epub_, spine_, renderer_);
    const host_clock::Ticking tick(1);
    while (section->stepSectionBuild(turnedParams(viewportWidth), /*budgetMs=*/1) == Section::BuildStep::More) {
    }
    ASSERT_TRUE(section->loadSectionFile(turnedParams(viewportWidth)));
    section->currentPage = page;
  }

  // The pictures on `page`, and whether it has words.
  struct Look {
    std::set<std::string> pictures;
    bool words = false;
  };
  Look look(const int page) {
    Look out;
    std::unique_ptr<Page> read;
    if (section->hasActiveBuild()) {
      read = section->loadPageFromActiveBuild(static_cast<uint16_t>(page));
    } else {
      const int current = std::exchange(section->currentPage, page);
      read = section->loadPageFromSectionFile();
      section->currentPage = current;
    }
    EXPECT_NE(read, nullptr) << "page " << page;
    if (!read) return out;
    for (const auto& element : read->elements) {
      if (element->getTag() == TAG_PageImage) {
        out.pictures.insert(static_cast<const PageImage&>(*element).getImageBlock().getImagePath());
      } else {
        out.words = true;
      }
    }
    return out;
  }

  std::optional<uint32_t> readingOffset() const {
    if (landed_) return landed_->offset;
    const auto page = static_cast<uint16_t>(section->currentPage);
    return section->hasActiveBuild() ? section->activeBuildVisibleOffsetForPage(page)
                                     : section->getVisibleTextOffsetForPage(page);
  }

  std::unique_ptr<Section> section;
  EpubNavigationTarget target;

 private:
  // EpubReaderActivity::noteLandedText().
  void noteLanded() {
    landed_.reset();
    if (target.kind == EpubNavigationTarget::Kind::VisibleOffset) {
      landed_ = {target.visibleOffset, target.picture, target.pictureShown};
    } else if (target.awaitsItsText()) {
      landed_ = {target.restoreOffset, target.picture};
    }
  }

  const int spine_;
  std::shared_ptr<Epub> epub_;
  GfxRenderer renderer_;
  std::optional<EpubNavigationTarget::TextPlace> landed_;
};

}  // namespace

TEST(RelayoutKeepsPlace, TurnedBackWhileTheChapterIsLaidOutSideways) {
  TurnedReader reader("turned_back");
  const int pages = reader.section->pageCount;
  ASSERT_GT(pages, 8);
  const int page = pages / 3;
  reader.goTo(page);

  reader.giveUpLayout();
  reader.buildSidewaysToTarget();
  ASSERT_FALSE(HasFatalFailure());
  reader.giveUpLayout();
  EXPECT_EQ(reader.loadUpright(), page);
}

// Turning on during the build leaves only the number of the page on screen, which is of the layout given up: its text
// is asked of the build.
TEST(RelayoutKeepsPlace, TurnedBackAfterPagesReadDuringTheBuild) {
  TurnedReader reader("read_on");
  reader.goTo(reader.section->pageCount / 3);
  reader.giveUpLayout();
  reader.buildSidewaysToTarget();
  ASSERT_FALSE(HasFatalFailure());

  const int readTo = reader.section->currentPage + 3;
  reader.goTo(readTo);
  reader.buildSidewaysUntil(
      [&](const Section& s) { return s.activeBuildVisibleOffsetForPage(static_cast<uint16_t>(readTo)).has_value(); });
  ASSERT_FALSE(HasFatalFailure());
  const auto offset = reader.readingOffset();
  ASSERT_TRUE(offset.has_value());
  reader.giveUpLayout();
  const int landed = reader.loadUpright();
  EXPECT_NE(landed, readTo);
  expectOffsetOnPage(*reader.section, landed, *offset);
}

TEST(RelayoutKeepsPlace, TurnedBackBeforeTheBuildHasComeToThePage) {
  TurnedReader reader("not_reached");
  const int page = reader.section->pageCount * 2 / 3;
  reader.goTo(page);
  reader.giveUpLayout();
  reader.buildSidewaysUntil([](const Section& s) { return s.activeBuildPageCount() >= 2; });
  ASSERT_FALSE(HasFatalFailure());
  reader.giveUpLayout();
  EXPECT_EQ(reader.loadUpright(), page);
}

// What a sync or progress.bin says of the chapter's length meanwhile: page 9 of 10 laid out so far is not its end.
TEST(RelayoutKeepsPlace, APlaceInAnUnfinishedChapterCarriesItsEstimatedLength) {
  TurnedReader reader("estimated");
  reader.section.reset();
  reader.target = EpubNavigationTarget::makePage(0);
  reader.buildSidewaysUntil([](const Section& s) { return s.activeBuildVisibleOffsetForPage(6).has_value(); });
  ASSERT_FALSE(HasFatalFailure());
  reader.goTo(6);
  const int soFar = reader.section->activeBuildPageCount();
  const int estimated = reader.section->estimatedTotalPages();
  ASSERT_GT(estimated, soFar);
  reader.giveUpLayout();
  EXPECT_EQ(reader.target.fallbackPage, 6);
  EXPECT_EQ(reader.target.cachedPageCount, estimated);
}

// The last page so far is not the chapter's last while text is to come: taken for it in the book's last chapter, the
// status bar said 100 % there. A chapter of under a hundred pages, long enough to be read a hundredth at a time.
TEST(RelayoutKeepsPlace, AnUnfinishedChapterIsLongerThanItsPagesSoFar) {
  std::string body;
  for (int paragraph = 0; paragraph < 240; ++paragraph) {
    body += "<p>";
    for (int word = 0; word < 100; ++word) body += "word ";
    body += "</p>\n";
  }
  const auto epub = syntheticBook(emptyDir("longer"), 0, body);
  GfxRenderer renderer;
  Section section(epub, 0, renderer);
  int atItsEnd = 0;
  int roundedDown = 0;
  auto step = Section::BuildStep::More;
  {
    const host_clock::Ticking tick(1);
    for (int i = 0; i < 200000 && step == Section::BuildStep::More; ++i) {
      step = section.stepSectionBuild(params(), /*budgetMs=*/1);
      const int percent = section.activeBuildPercent();
      const int soFar = section.hasActiveBuild() ? section.activeBuildPageCount() : 0;
      if (soFar == 0 || percent <= 0 || percent >= 100) continue;
      if (section.estimatedTotalPages() <= soFar) ++atItsEnd;
      if (soFar * 100 / percent <= soFar) ++roundedDown;
    }
  }
  ASSERT_EQ(step, Section::BuildStep::Done);
  EXPECT_GT(roundedDown, 0) << "fixture: rounded down, no estimate of its " << section.pageCount << " pages is short";
  EXPECT_EQ(atItsEnd, 0);
}

// A sync asked for while the chapter is laid out anew, from the menu the change was made in, sends the text of the page
// the reader was on. Its number means nothing to the new layout's tables, which were asked for it.
TEST(RelayoutKeepsPlace, ASyncIsToldTheTextOfThePage) {
  TurnedReader reader("sync_text");
  const int pages = reader.section->pageCount;
  const int page = pages * 2 / 3;
  reader.goTo(page);
  const auto offset = reader.readingOffset();
  ASSERT_TRUE(offset.has_value());
  reader.giveUpLayout();
  EXPECT_EQ(reader.target.textKept(kSpine), offset);

  // The same for a book opened under another layout than it was left in.
  const auto saved = EpubNavigationTarget::makeSavedPage(kSpine, page, pages, /*paragraph=*/0, *offset);
  EXPECT_EQ(saved.textKept(kSpine), offset);
  EXPECT_EQ(saved.textKept(kSpine + 1), std::nullopt);
  EXPECT_EQ(EpubNavigationTarget::makePage(page).textKept(kSpine), std::nullopt);

  const auto kept = reader.target.placeKept(kSpine);
  ASSERT_TRUE(kept.has_value());
  EXPECT_EQ(kept->page, page);
  EXPECT_EQ(kept->pageCount, pages);
  EXPECT_EQ(kept->text, offset);
}

// A jump to a search hit has its text and no page: with the length estimated for the chapter, "page 1 of 40" went out,
// the chapter's start, for a hit at its end.
TEST(RelayoutKeepsPlace, AJumpToATextIsSyncedWithNoPageCount) {
  auto jump = EpubNavigationTarget::makeVisibleOffset(5000, 0);
  jump.cachedSpineIdx = kSpine;
  const auto kept = jump.placeKept(kSpine);
  ASSERT_TRUE(kept.has_value());
  EXPECT_EQ(kept->page, 1) << "page 0 is the chapter's start";
  EXPECT_EQ(kept->pageCount, 0);
  EXPECT_EQ(kept->text, 5000u);

  const auto toStart = EpubNavigationTarget::makeVisibleOffset(0, 0).placeKept(kSpine);
  ASSERT_TRUE(toStart.has_value());
  EXPECT_EQ(toStart->page, 0);
  EXPECT_FALSE(EpubNavigationTarget::makePage(3).placeKept(kSpine).has_value()) << "neither a count nor a text";
}

// A chapter of one page at the size it was laid out in, read on at a larger one: "page 1 of 1" with a text further on
// went out as the chapter's start. By its text it has its own share, whatever the count.
TEST(RelayoutKeepsPlace, ATextOnTheFirstPageIsSyncedByItsOwnShare) {
  using SyncPlace = EpubNavigationTarget::SyncPlace;
  for (const int count : {0, 1, 2, 40}) {
    const SyncPlace place = SyncPlace::of(0, count, 600);
    EXPECT_EQ(place.page, 1) << count;
    EXPECT_EQ(place.pageCount, 0) << count;
    EXPECT_EQ(place.text, 600u) << count;
  }
  // The chapter's start is its start, and any other page is told as it is.
  const SyncPlace start = SyncPlace::of(0, 40, 0);
  EXPECT_EQ(start.page, 0);
  EXPECT_EQ(start.pageCount, 40);
  const SyncPlace unknown = SyncPlace::of(0, 40, std::nullopt);
  EXPECT_EQ(unknown.page, 0);
  EXPECT_EQ(unknown.pageCount, 40);
  const SyncPlace later = SyncPlace::of(7, 40, 600);
  EXPECT_EQ(later.page, 7);
  EXPECT_EQ(later.pageCount, 40);

  // The same for a page kept while the chapter is laid out anew.
  auto landed = EpubNavigationTarget::makeVisibleOffset(600, 0);
  landed.cachedSpineIdx = kSpine;
  landed.cachedPageCount = 1;
  const auto kept = landed.placeKept(kSpine);
  ASSERT_TRUE(kept.has_value());
  EXPECT_EQ(kept->page, 1);
  EXPECT_EQ(kept->pageCount, 0);
}

// Turned on faster than the chapter is laid out: no text is known for that page. Its number stands, unscaled.
TEST(RelayoutKeepsPlace, APageNotLaidOutYetKeepsItsNumber) {
  TurnedReader reader("not_laid_out");
  const int page = reader.section->pageCount / 3;
  reader.section.reset();
  reader.target = EpubNavigationTarget::makePage(0);
  reader.buildSidewaysUntil([](const Section& s) { return s.activeBuildPageCount() >= 2; });
  ASSERT_FALSE(HasFatalFailure());
  ASSERT_LT(reader.section->activeBuildPageCount(), page);
  reader.goTo(page);
  ASSERT_FALSE(reader.readingOffset().has_value());
  reader.giveUpLayout();
  EXPECT_EQ(reader.loadUpright(), page);
}

// Back from a link names a page, a page count and a paragraph, but no text. The build has come past that page number,
// which is of the other layout, and has not been read on from: the saved place stands.
TEST(RelayoutKeepsPlace, ASavedPlaceStandsUntilThePageIsTurned) {
  TurnedReader reader("saved_place");
  const int pages = reader.section->pageCount;
  const int page = pages / 3;
  const auto paragraph = reader.section->getParagraphIndexForPage(static_cast<uint16_t>(page));
  ASSERT_TRUE(paragraph.has_value());
  reader.section.reset();
  reader.target = EpubNavigationTarget::makeSavedPage(kSpine, page, pages, *paragraph);
  reader.buildSidewaysUntil([&](const Section& s) { return s.activeBuildPageCount() > page + 1; });
  ASSERT_FALSE(HasFatalFailure());
  reader.giveUpLayout();
  EXPECT_EQ(reader.loadUpright(), page);
}

// Next pressed under "Indexing", in a chapter laid out anew since the book was left: the turn counted from the page's
// old number and dropped the text it was saved with.
TEST(RelayoutKeepsPlace, ATurnBeforeThePageIsThereKeepsTheSavedText) {
  TurnedReader reader("turn_under_popup");
  const int pages = reader.section->pageCount;
  const int page = pages / 2;
  const auto offset = reader.section->getVisibleTextOffsetForPage(static_cast<uint16_t>(page));
  ASSERT_TRUE(offset.has_value());
  // The reader has the text awaited from the build's first slice on (atItsText); pressed before that, or with the build
  // past a page of that number, the place stands as well.
  for (const bool awaited : {false, true}) {
    for (const bool numberBuilt : {false, true}) {
      SCOPED_TRACE(testing::Message() << "awaited " << awaited << ", number built " << numberBuilt);
      reader.section.reset();
      reader.target = EpubNavigationTarget::makeSavedPage(kSpine, page, pages, /*paragraph=*/0, *offset);
      if (awaited) reader.target = reader.target.atItsText();
      reader.buildSidewaysUntil([&](const Section& s) { return !numberBuilt || s.activeBuildPageCount() > page; });
      ASSERT_FALSE(HasFatalFailure());
      for (int i = 0; i < 3; ++i) reader.turnDuringBuild(/*forward=*/true);
      EXPECT_FALSE(reader.landsInNextChapter());
      EXPECT_NE(reader.section->currentPage, page + 3) << "the old layout's number says nothing here";
      expectOffsetOnPage(*reader.section, reader.section->currentPage, *offset);
    }
  }
}

// The same for a place saved without its text: with a paragraph the turns were lost at the end of the build, without
// one they counted, from a page nobody had seen. From the chapter's start they count: that is one page in any layout.
TEST(RelayoutKeepsPlace, ATurnBeforeThePageIsThereKeepsAPlaceWithoutText) {
  TurnedReader reader("turn_without_text");
  const int pages = reader.section->pageCount;
  const int page = pages / 2;
  const auto paragraph = reader.section->getParagraphIndexForPage(static_cast<uint16_t>(page));
  ASSERT_TRUE(paragraph.has_value());
  for (const uint16_t saved : {*paragraph, uint16_t{0}}) {
    SCOPED_TRACE(saved);
    const auto leftWith = [&](const int presses) {
      reader.section.reset();
      reader.target = EpubNavigationTarget::makeSavedPage(kSpine, page, pages, saved);
      reader.buildSidewaysUntil([](const Section&) { return true; });
      EXPECT_LE(reader.section->activeBuildPageCount(), page);
      for (int i = 0; i < presses; ++i) reader.turnDuringBuild(/*forward=*/true);
      EXPECT_FALSE(reader.landsInNextChapter());
      return reader.section->currentPage;
    };
    const int unturned = leftWith(0);
    if (saved != 0) {
      EXPECT_EQ(unturned, *reader.section->getPageForParagraphIndex(saved));
    }
    EXPECT_EQ(leftWith(3), unturned);
  }

  EXPECT_TRUE(EpubNavigationTarget::makeSavedPage(kSpine, 0, pages, 0).turnsDuringBuild(0));
}

// A book left before the chapter it had jumped to was laid out has the place as a share, in ten-thousandths: taken for
// a page number, the build showed that page as soon as it had one.
TEST(RelayoutKeepsPlace, AShareOfTheChapterIsNoPageNumber) {
  TurnedReader reader("share");
  for (const int share : {0, 3, 6000}) {
    SCOPED_TRACE(share);
    EpubProgressRecord record;
    record.spineIndex = kSpine;
    record.page = share;
    record.pageCount = EpubProgressRecord::kShareParts;
    reader.section.reset();
    reader.target = EpubNavigationTarget::makeFromRecord(record);
    // The first page the build has is the chapter's start.
    EXPECT_EQ(reader.target.kind == EpubNavigationTarget::Kind::Page, share == 0);
    if (share != 0) {
      const auto kept = reader.target.placeKept(kSpine);  // what a sync sends
      ASSERT_TRUE(kept.has_value());
      EXPECT_EQ(kept->page, share);
      EXPECT_EQ(kept->pageCount, EpubProgressRecord::kShareParts);
    }
    reader.buildSidewaysUntil([](const Section& s) { return s.activeBuildPageCount() > 4; });
    ASSERT_FALSE(HasFatalFailure());
    if (share != 0) reader.turnDuringBuild(/*forward=*/true);
    EXPECT_FALSE(reader.landsInNextChapter());
    EXPECT_EQ(reader.section->currentPage, reader.section->pageCount * share / EpubProgressRecord::kShareParts);
  }
}

// The same for a synced paragraph or list item, whose record names the share too. The page beside it was counted in
// another chapter: the book opened there, or on the chapter's last page.
TEST(RelayoutKeepsPlace, ASyncedPlaceNotLaidOutYetKeepsItsShare) {
  TurnedReader reader("synced_not_laid_out");
  auto wrapped = build("synced_not_laid_out_wrapped", kWrappedSpine, /*viewportHeight=*/200);
  const int pages = reader.section->pageCount;
  ASSERT_FALSE(reader.section->getPageForListItemIndex(3).has_value());
  const auto ofParagraph = reader.section->getPageForParagraphIndex(3);
  ASSERT_TRUE(ofParagraph.has_value());
  ASSERT_NE(*ofParagraph, pages / 2);
  for (const bool item : {false, true}) {
    SCOPED_TRACE(item ? "list item" : "paragraph");
    CrossPointPosition remote{kSpine, pages * 2, 0};
    remote.spineShare = ProgressPpb::of(1, 2);
    remote.hasParagraphIndex = !item;
    remote.paragraphIndex = 3;
    remote.hasListItemIndex = item;
    remote.listItemIndex = 3;
    const auto target = EpubNavigationTarget::makeSynced(remote);

    const auto sent = target.placeKept(kSpine);  // a sync before the chapter is laid out
    ASSERT_TRUE(sent.has_value());
    EXPECT_EQ(sent->page, EpubProgressRecord::kShareParts / 2);
    EXPECT_EQ(sent->pageCount, EpubProgressRecord::kShareParts);

    const auto place = target.placeToSave(kSpine, nullptr);
    ASSERT_TRUE(place.has_value());
    EpubProgressRecord record;
    record.spineIndex = kSpine;
    record.page = place->page;
    record.pageCount = place->pageCount;
    record.paragraph = place->paragraph;
    EXPECT_EQ(resolve(EpubNavigationTarget::makeFromRecord(record), *reader.section), item ? pages / 2 : *ofParagraph);
    // Where the chapter counts no paragraphs, the share.
    record.spineIndex = kWrappedSpine;
    EXPECT_EQ(resolve(EpubNavigationTarget::makeFromRecord(record), *wrapped.section, kWrappedSpine),
              wrapped.section->pageCount / 2);
  }
}

// A star or a link's Back entry with no text, past the end of the chapter as it is laid out now: it opened the next
// chapter, and in the last one the finished-book screen. So did Next, pressed while its page did not come.
TEST(RelayoutKeepsPlace, ASavedPagePastTheEndStaysInItsChapter) {
  TurnedReader reader("past_the_end");
  const int pages = reader.section->pageCount;
  for (const int presses : {0, 2}) {
    SCOPED_TRACE(presses);
    reader.section.reset();
    reader.target = EpubNavigationTarget::makeSavedPage(kSpine, 5000, /*pageCount=*/0, /*paragraph=*/0);
    reader.buildSidewaysUntil([](const Section& s) { return s.activeBuildPageCount() >= 2; });
    ASSERT_FALSE(HasFatalFailure());
    for (int i = 0; i < presses; ++i) reader.turnDuringBuild(/*forward=*/true);
    EXPECT_FALSE(reader.landsInNextChapter());
    EXPECT_EQ(reader.section->currentPage, reader.section->pageCount - 1);
  }

  // With the page count it was counted in, it is scaled.
  reader.section.reset();
  reader.target = EpubNavigationTarget::makeSavedPage(kSpine, 2500, 5000, /*paragraph=*/0);
  reader.buildSidewaysUntil([](const Section&) { return true; });
  ASSERT_FALSE(HasFatalFailure());
  EXPECT_FALSE(reader.landsInNextChapter());
  EXPECT_EQ(reader.section->currentPage, reader.section->pageCount / 2);
  ASSERT_GT(pages, 0);
}

// Read on during the build past what turns out to be the end: that is the next chapter, as before.
TEST(RelayoutKeepsPlace, PagesTurnedPastTheEndDuringTheBuildAreTheNextChapter) {
  TurnedReader reader("read_past_the_end");
  for (const bool fromSavedPage : {false, true}) {
    SCOPED_TRACE(fromSavedPage);
    reader.section.reset();
    // A saved page that the build has laid out and the reader has seen is a page like any other from the next turn on.
    reader.target = fromSavedPage ? EpubNavigationTarget::makeSavedPage(kSpine, 1, /*pageCount=*/0, /*paragraph=*/0)
                                  : EpubNavigationTarget::makePage(0);
    reader.buildSidewaysUntil([](const Section& s) { return s.activeBuildPageCount() >= 2; });
    ASSERT_FALSE(HasFatalFailure());
    for (int i = 0; i < 5000; ++i) reader.turnDuringBuild(/*forward=*/true);
    EXPECT_TRUE(reader.landsInNextChapter());
  }
}

// A jump, and the book left before its chapter is laid out: nothing was saved, and it opened at the place before the
// jump.
TEST(RelayoutKeepsPlace, AJumpIsSavedBeforeItsChapterIsLaidOut) {
  TurnedReader reader("jump_saved");
  const int pages = reader.section->pageCount;
  ASSERT_GT(pages, 8);
  const auto leftAfterJumpTo = [&](EpubNavigationTarget target) {
    reader.section.reset();
    reader.target = std::move(target);
    reader.buildSidewaysUntil([](const Section& s) { return s.activeBuildPageCount() >= 1; });
    return reader.reopenedUpright();
  };
  EXPECT_EQ(leftAfterJumpTo(EpubNavigationTarget::makePercent(ProgressPpb::of(1, 2))), pages / 2);
  EXPECT_EQ(leftAfterJumpTo(EpubNavigationTarget::makeLastPage()), pages - 1);
  EXPECT_EQ(leftAfterJumpTo(EpubNavigationTarget::makePage(0)), 0);

  const auto paragraph = reader.section->getParagraphIndexForPage(static_cast<uint16_t>(pages / 2));
  ASSERT_TRUE(paragraph.has_value());
  const int itsPage = *reader.section->getPageForParagraphIndex(*paragraph);
  EXPECT_EQ(leftAfterJumpTo(EpubNavigationTarget::makeParagraph(*paragraph, 1)), itsPage);

  // A list item is found at the end of the build only, wherever that is by now: its estimated page.
  for (const int built : {1, 8}) {
    SCOPED_TRACE(built);
    reader.section.reset();
    reader.target = EpubNavigationTarget::makeListItem(2, pages / 3);
    reader.target.cachedPageCount = pages;
    reader.target.cachedSpineIdx = kSpine;
    reader.buildSidewaysUntil([&](const Section& s) { return s.activeBuildPageCount() >= built; });
    ASSERT_FALSE(HasFatalFailure());
    EXPECT_EQ(reader.reopenedUpright(), pages / 3);
  }

  // Nor has the build begun.
  reader.section.reset();
  reader.target = EpubNavigationTarget::makePercent(ProgressPpb::of(3, 4));
  EXPECT_EQ(reader.reopenedUpright(), pages * 3 / 4);
  reader.section.reset();
  reader.target = EpubNavigationTarget::makeTocIndex(1);
  EXPECT_EQ(reader.reopenedUpright(), 0);

  // The place the book was opened at is on the card, with more than is known here.
  auto opened = EpubNavigationTarget::makeSavedPage(kSpine, 3, pages, /*paragraph=*/0, 500);
  opened.asOpened = true;
  EXPECT_FALSE(opened.placeToSave(kSpine, nullptr).has_value());
  EXPECT_FALSE(opened.atItsText().placeToSave(kSpine, nullptr).has_value());
}

// What a jump waits for comes after every page laid out so far, and a page turned to in the build has its text: both
// are saved as text, which stands in any layout.
TEST(RelayoutKeepsPlace, ABookLeftDuringTheBuildComesBackToTheTextItHadReached) {
  TurnedReader reader("left_in_build");
  constexpr int kReached = 6;
  for (const auto& jump : {EpubNavigationTarget::makeAnchor("further-on"), EpubNavigationTarget::makeTocIndex(1),
                           EpubNavigationTarget::makePage(0)}) {
    SCOPED_TRACE(static_cast<int>(jump.kind));
    const bool waits = jump.kind != EpubNavigationTarget::Kind::Page;
    reader.section.reset();
    reader.target = jump;
    reader.buildSidewaysUntil([](const Section& s) {
      return s.activeBuildPageCount() > kReached && s.activeBuildVisibleOffsetForPage(kReached).has_value();
    });
    ASSERT_FALSE(HasFatalFailure());
    if (!waits) {
      for (int i = 0; i < kReached; ++i) reader.turnDuringBuild(/*forward=*/true);
    }
    const int known = waits ? reader.section->activeBuildPageCount() - 1 : kReached;
    const auto offset = reader.section->activeBuildVisibleOffsetForPage(static_cast<uint16_t>(known));
    ASSERT_TRUE(offset.has_value());
    const int landed = reader.reopenedUpright();
    ASSERT_GE(landed, 0);
    expectOffsetOnPage(*reader.section, landed, *offset);
  }
}

// A build that comes to nothing leaves a section without a page, on page 0. A restart for the memory it wanted saved
// that page: X3 and X4, by reading, 2026-12-27. What the reader was going to is saved, as before a build has begun.
TEST(RelayoutKeepsPlace, AChapterThatCouldNotBeLaidOutKeepsThePlace) {
  TurnedReader reader("not_laid_out");
  const int pages = reader.section->pageCount;
  const auto reopenedAfterFailure = [&] {
    reader.failToLayOut();
    EXPECT_FALSE(EpubNavigationTarget::isLaidOut(reader.section.get()));
    return reader.reopenedUpright();
  };

  // Laid out anew, as after a change of the font.
  const int page = pages * 2 / 3;
  reader.goTo(page);
  EXPECT_TRUE(EpubNavigationTarget::isLaidOut(reader.section.get()));
  reader.giveUpLayout();
  EXPECT_EQ(reopenedAfterFailure(), page);

  // Gone to by a jump or a turn.
  reader.target = EpubNavigationTarget::makePercent(ProgressPpb::of(3, 4));
  EXPECT_EQ(reopenedAfterFailure(), pages * 3 / 4);
  reader.target = EpubNavigationTarget::makeLastPage();
  EXPECT_EQ(reopenedAfterFailure(), pages - 1);
  // The chapter's start, which is a place: the turn into it was saved nowhere. The target of an empty chapter, too.
  reader.target = EpubNavigationTarget::makePage(0);
  EXPECT_EQ(reopenedAfterFailure(), 0);

  // The place the book was opened at stays as the card has it.
  auto opened = EpubNavigationTarget::makeSavedPage(kSpine, page, pages, /*paragraph=*/0, 500);
  opened.asOpened = true;
  reader.target = opened;
  EXPECT_EQ(reopenedAfterFailure(), -1);

  // A smaller font is what one tries then, and it can fail, too.
  const auto reopenedAfterTwoFailures = [&] {
    reader.failToLayOut();
    reader.giveUpLayout();
    return reopenedAfterFailure();
  };
  reader.target = opened;
  EXPECT_EQ(reopenedAfterTwoFailures(), -1);
  reader.target = EpubNavigationTarget::makeLastPage();
  EXPECT_EQ(reopenedAfterTwoFailures(), pages - 1);
  reader.goTo(page);
  reader.giveUpLayout();
  EXPECT_EQ(reopenedAfterTwoFailures(), page);
  // Or it works.
  reader.goTo(page);
  reader.giveUpLayout();
  reader.failToLayOut();
  reader.giveUpLayout();
  EXPECT_EQ(reader.loadUpright(), page);

  reader.section.reset();
  EXPECT_FALSE(EpubNavigationTarget::isLaidOut(reader.section.get()));
  reader.target = EpubNavigationTarget::makePage(0);
  reader.buildSidewaysUntil([](const Section& s) { return s.activeBuildPageCount() > 2; });
  ASSERT_FALSE(HasFatalFailure());
  EXPECT_FALSE(EpubNavigationTarget::isLaidOut(reader.section.get())) << "its pages so far are not the chapter's";
}

// Saved with its paragraph and no text (the Back entry of a link), and left while the build was past a page of that
// number: the text of that page of the new layout was saved for it.
TEST(RelayoutKeepsPlace, ASavedPageIsSavedAgainAsItWas) {
  TurnedReader reader("saved_again");
  const int pages = reader.section->pageCount;
  const int page = pages / 2;
  const auto paragraph = reader.section->getParagraphIndexForPage(static_cast<uint16_t>(page));
  ASSERT_TRUE(paragraph.has_value());
  reader.section.reset();
  reader.target = EpubNavigationTarget::makeSavedPage(kSpine, page, pages, *paragraph);
  reader.buildSidewaysUntil([&](const Section& s) { return s.activeBuildPageCount() > page + 1; });
  ASSERT_FALSE(HasFatalFailure());
  const auto place = reader.target.placeToSave(kSpine, reader.section.get());
  ASSERT_TRUE(place.has_value());
  EXPECT_EQ(place->page, page);
  EXPECT_EQ(place->pageCount, pages);
  EXPECT_EQ(place->paragraph, paragraph);
  EXPECT_FALSE(place->text.has_value());
  EXPECT_EQ(reader.reopenedUpright(), page);
}

// Each turn on its own: the text decides, not the page's number.
TEST(RelayoutKeepsPlace, AFinishedChapterHandsOnItsText) {
  TurnedReader reader("finished");
  const int pages = reader.section->pageCount;
  reader.goTo(pages / 3);
  const auto offset = reader.readingOffset();
  ASSERT_TRUE(offset.has_value());

  const auto byText = reader.target.acrossRelayout(*reader.section, kSpine, std::nullopt, offset);
  EXPECT_EQ(byText.kind, EpubNavigationTarget::Kind::VisibleOffset);
  EXPECT_EQ(byText.visibleOffset, *offset);
  EXPECT_LT(byText.picture.number, 0);
  EXPECT_EQ(byText.fallbackPage, pages / 3);
  EXPECT_EQ(byText.cachedPageCount, pages);
  EXPECT_EQ(byText.cachedSpineIdx, kSpine);

  // Without it, the paragraph, and without one the page, scaled by a count that is the chapter's.
  const auto byParagraph = reader.target.acrossRelayout(*reader.section, kSpine, std::nullopt, std::nullopt);
  EXPECT_EQ(byParagraph.kind, EpubNavigationTarget::Kind::Paragraph);
  EXPECT_EQ(byParagraph.cachedPageCount, pages);
  auto wrapped = build("finished_wrapped", kWrappedSpine);
  wrapped.section->currentPage = wrapped.section->pageCount - 1;
  const auto byPage =
      EpubNavigationTarget().acrossRelayout(*wrapped.section, kWrappedSpine, std::nullopt, std::nullopt);
  EXPECT_EQ(byPage.kind, EpubNavigationTarget::Kind::Page);
  EXPECT_EQ(byPage.page, wrapped.section->currentPage);
  EXPECT_EQ(byPage.cachedPageCount, static_cast<int>(wrapped.section->pageCount));
}

// A build given up for one with more memory, which breaks the lines elsewhere: a table that was laid out as paragraphs,
// styles that were left out. The page the reader was on is its text. Under way, at its end, and failed.
TEST(RelayoutKeepsPlace, APageReadInABuildGivenUpIsItsText) {
  enum class Ends { UnderWay, Done, Failed };
  for (const Ends ends : {Ends::UnderWay, Ends::Done, Ends::Failed}) {
    SCOPED_TRACE(static_cast<int>(ends));
    TurnedReader reader("given_up");
    reader.section.reset();
    reader.target = EpubNavigationTarget::makePage(0);
    constexpr int kReadTo = 7;
    reader.buildSidewaysUntil([](const Section& s) { return s.activeBuildVisibleOffsetForPage(kReadTo).has_value(); });
    ASSERT_FALSE(HasFatalFailure());
    reader.goTo(kReadTo);
    const auto offset = reader.readingOffset();
    ASSERT_TRUE(offset.has_value());
    if (ends == Ends::Done) reader.finishSideways();
    if (ends == Ends::Failed) {
      reader.section->abortSectionBuild();
      ASSERT_FALSE(reader.readingOffset().has_value()) << "it was asked after its file was gone";
    }
    reader.giveUpBuild(ends == Ends::Failed ? offset : std::nullopt);
    const int landed = reader.loadUpright();
    EXPECT_NE(landed, kReadTo) << "the fixture must have other pages in the two layouts";
    expectOffsetOnPage(*reader.section, landed, *offset);
  }
}

// What the first build was started for and has not come to is what the second is started for. At the end of the first
// the page it stands on says nothing of that.
TEST(RelayoutKeepsPlace, ATargetNotReachedInABuildGivenUpStays) {
  TurnedReader reader("given_up_target");
  const int pages = reader.section->pageCount;
  reader.finishSideways();
  reader.section->currentPage = 0;
  const auto across = [&](const EpubNavigationTarget& target) {
    return target.acrossRebuild(*reader.section, kSpine, std::nullopt, 0);
  };
  EXPECT_EQ(across(EpubNavigationTarget::makeLastPage()).kind, EpubNavigationTarget::Kind::LastPage);
  EXPECT_EQ(across(EpubNavigationTarget::makeParagraph(12)).lutIndex, 12);
  const auto text = across(EpubNavigationTarget::makeVisibleOffset(900));
  EXPECT_EQ(text.kind, EpubNavigationTarget::Kind::VisibleOffset);
  EXPECT_EQ(text.visibleOffset, 900u);
  // A saved page: of the layout it was saved in, whatever this build has under its number.
  reader.section->currentPage = pages / 3;
  const auto saved = EpubNavigationTarget::makeSavedPage(kSpine, pages / 3, pages, 0)
                         .acrossRebuild(*reader.section, kSpine, std::nullopt, 1234);
  EXPECT_EQ(saved.kind, EpubNavigationTarget::Kind::Page);
  EXPECT_EQ(saved.page, pages / 3);
  EXPECT_EQ(saved.cachedPageCount, pages);
  // The chapter's start, and a text that was landed on there.
  reader.section->currentPage = 0;
  const auto start = across(EpubNavigationTarget::makePage(0));
  EXPECT_EQ(start.kind, EpubNavigationTarget::Kind::Page);
  EXPECT_EQ(start.page, 0);
  const auto landed = EpubNavigationTarget::makePage(0).acrossRebuild(
      *reader.section, kSpine, EpubNavigationTarget::TextPlace{40, {}}, std::nullopt);
  EXPECT_EQ(landed.kind, EpubNavigationTarget::Kind::VisibleOffset);
  EXPECT_EQ(landed.visibleOffset, 40u);
}

// What the build says of a page is what the finished chapter says of it, and it says nothing of a page to come.
TEST(RelayoutKeepsPlace, ABuildKnowsWhereItsPagesStart) {
  TurnedReader reader("page_starts");
  reader.section.reset();
  std::vector<std::optional<uint32_t>> starts;
  reader.buildSidewaysUntil([&](const Section& s) {
    EXPECT_FALSE(s.activeBuildVisibleOffsetForPage(s.activeBuildPageCount()).has_value());
    while (starts.size() < s.activeBuildPageCount()) {
      const auto start = s.activeBuildVisibleOffsetForPage(static_cast<uint16_t>(starts.size()));
      if (!start) break;
      starts.push_back(start);
    }
    return starts.size() >= 8;
  });
  ASSERT_FALSE(HasFatalFailure());
  {
    const host_clock::Ticking tick(1);
    while (reader.section->stepSectionBuild(turnedParams(kSidewaysWidth), /*budgetMs=*/1) == Section::BuildStep::More) {
    }
  }
  EXPECT_FALSE(reader.section->activeBuildVisibleOffsetForPage(0).has_value()) << "no build is under way";
  ASSERT_TRUE(reader.section->loadSectionFile(turnedParams(kSidewaysWidth)));
  for (size_t page = 0; page < starts.size(); ++page) {
    EXPECT_EQ(starts[page], reader.section->getVisibleTextOffsetForPage(static_cast<uint16_t>(page)))
        << "page " << page;
  }
}

// Landed on by its text, then the chapter is laid out again as it is (previews, too little memory) and the layout
// changes during that build: the number the build goes by is of a layout given up, the text is not.
TEST(RelayoutKeepsPlace, ATextLandedOnGoesBeforeTheNumberOfItsPage) {
  TurnedReader reader("landed_first");
  const int page = reader.section->pageCount / 3;
  reader.goTo(page);
  reader.giveUpLayout();
  reader.finishSideways();
  ASSERT_FALSE(HasFatalFailure());
  const int sideways = reader.load(kSidewaysWidth);
  ASSERT_NE(sideways, page);

  reader.section.reset();
  reader.buildSidewaysUntil([](const Section& s) { return s.activeBuildPageCount() >= 2; });
  ASSERT_FALSE(HasFatalFailure());
  ASSERT_EQ(reader.target.kind, EpubNavigationTarget::Kind::Page);
  ASSERT_GT(reader.target.cachedPageCount, 0);
  reader.giveUpLayout();
  EXPECT_EQ(reader.target.kind, EpubNavigationTarget::Kind::VisibleOffset);
  EXPECT_EQ(reader.loadUpright(), page);
}

// Pages with nothing but a picture. All in a row start at one offset, that of the text after them, and the lookup of
// that offset answers the page with that text: turned on its side, the reader was past the pictures.
namespace {

std::string sentences(const int count) {
  std::string out;
  for (int i = 0; i < count; ++i)
    out += "<p>Sentence " + std::to_string(i) + " has words enough for a line or two.</p>\n";
  return out;
}

// A chapter of text and pictures: 'T' a few pages of text, 'P' a picture that fills a page in both layouts, 'W' one
// so wide that two share an upright page, 'Q' one that fills an upright page and leaves room for text on a sideways
// one, 'E' a table with an empty cell, which has no place in the text and is where a build can be cut off,
// 'X' a comment that never ends, which ends any build.
std::shared_ptr<Epub> picturedBook(const std::string& tag, const std::string& parts) {
  std::string body;
  std::vector<SyntheticFile> files;
  for (const char part : parts) {
    if (part == 'T') {
      body += sentences(12);
      continue;
    }
    if (part == 'E') {
      body += "<table><tr><td></td></tr></table>\n";
      continue;
    }
    if (part == 'X') {
      body += "<p>broken<!-- \n";
      continue;
    }
    const std::string name = "p" + std::to_string(files.size()) + ".png";
    const uint32_t nth = static_cast<uint32_t>(files.size());
    const std::string bytes = part == 'P'   ? syntheticPngHeader(200 + nth, 400)
                              : part == 'Q' ? syntheticPngHeader(400 + nth, 150)
                                            : syntheticPngHeader(960 + nth, 150);
    files.push_back({name, "image/png", bytes});
    body += "<div><img src=\"" + name + "\" alt=\"\"/></div>\n";
  }
  return syntheticBook(emptyDir(tag), 0, body, files);
}

bool share(const std::set<std::string>& a, const std::set<std::string>& b) {
  for (const auto& picture : a) {
    if (b.count(picture) != 0) return true;
  }
  return false;
}

std::vector<int> picturePages(TurnedReader& reader) {
  std::vector<int> pages;
  for (int page = 0; page < reader.section->pageCount; ++page) {
    const auto look = reader.look(page);
    if (!look.pictures.empty() && !look.words) pages.push_back(page);
  }
  return pages;
}

}  // namespace

TEST(RelayoutKeepsPlace, APictureStaysOnScreen) {
  for (const std::string parts : {"TPT", "TPPPPT", "TPTPTPT", "TPPPPPP", "PPPPPPPPPP", "PPPT"}) {
    SCOPED_TRACE(parts);
    TurnedReader reader(picturedBook("pictures_" + parts, parts), 0);
    const auto pages = picturePages(reader);
    ASSERT_EQ(pages.size(), static_cast<size_t>(std::count(parts.begin(), parts.end(), 'P')));
    for (const int page : pages) {
      SCOPED_TRACE("page " + std::to_string(page));
      reader.goTo(page);
      const auto shown = reader.look(page).pictures;

      // During the build, but for the last page of a chapter: only its end says that no text follows.
      const bool buildAnswers = page + 1 < reader.section->pageCount;
      reader.giveUpLayout();
      if (buildAnswers) {
        reader.buildSidewaysToTarget();
        ASSERT_FALSE(HasFatalFailure());
        EXPECT_TRUE(share(reader.look(reader.section->currentPage).pictures, shown)) << "during the build";
        reader.giveUpLayout();
        EXPECT_EQ(reader.loadUpright(), page) << "turned back during the build";
        reader.giveUpLayout();
      }

      // In the finished chapter.
      reader.finishSideways();
      ASSERT_FALSE(HasFatalFailure());
      const int sideways = reader.load(kSidewaysWidth);
      EXPECT_TRUE(share(reader.look(sideways).pictures, shown)) << "laid out";
      reader.giveUpLayout();
      EXPECT_EQ(reader.loadUpright(), page) << "turned back";
    }
  }
}

// Two pictures a page upright, one sideways: by its number a page of pictures would come to one far before it. So it is
// in a chapter cut off after them.
TEST(RelayoutKeepsPlace, APictureIsFoundWhereItsPagesAreMore) {
  for (const std::string parts : {"TWWWWWWWWT", "TWWWWWWWWTTET"}) {
    SCOPED_TRACE(parts);
    TurnedReader reader(picturedBook("wide_pictures_" + parts, parts), 0, /*cellTexts=*/0);
    ASSERT_EQ(reader.section->isCutForHeap(), parts.find('E') != std::string::npos);
    const auto pages = picturePages(reader);
    ASSERT_GE(pages.size(), 3u);
    int upright = 0;
    for (const int page : pages) {
      SCOPED_TRACE("page " + std::to_string(page));
      reader.goTo(page);
      const auto shown = reader.look(page).pictures;
      upright = std::max(upright, static_cast<int>(shown.size()));
      reader.giveUpLayout();
      reader.buildSidewaysToTarget();
      ASSERT_FALSE(HasFatalFailure());
      EXPECT_TRUE(share(reader.look(reader.section->currentPage).pictures, shown)) << "during the build";
      reader.giveUpLayout();
      EXPECT_EQ(reader.loadUpright(), page) << "turned back during the build";
      reader.giveUpLayout();
      reader.finishSideways();
      ASSERT_FALSE(HasFatalFailure());
      const int sideways = reader.load(kSidewaysWidth);
      EXPECT_TRUE(share(reader.look(sideways).pictures, shown));
      reader.giveUpLayout();
      EXPECT_EQ(reader.loadUpright(), page);
    }
    EXPECT_GE(upright, 2) << "the pictures do not share a page: the test says nothing";
  }
}

// And from the narrow page, which has more of them, to the wide one.
TEST(RelayoutKeepsPlace, APictureIsFoundOnTheWayBack) {
  TurnedReader reader(picturedBook("wide_pictures_back", "TWWWWWWWWT"), 0);
  reader.giveUpLayout();
  reader.finishSideways();
  ASSERT_FALSE(HasFatalFailure());
  reader.load(kSidewaysWidth);
  const auto pages = picturePages(reader);
  ASSERT_GE(pages.size(), 2u);
  for (const int page : pages) {
    SCOPED_TRACE("page " + std::to_string(page));
    reader.goTo(page);
    const auto shown = reader.look(page).pictures;
    reader.giveUpLayout();
    reader.buildToTarget(kUprightWidth);
    ASSERT_FALSE(HasFatalFailure());
    EXPECT_TRUE(share(reader.look(reader.section->currentPage).pictures, shown)) << "during the build";
    reader.giveUpLayout();
    EXPECT_EQ(reader.load(kSidewaysWidth), page) << "turned back during the build";
    reader.giveUpLayout();
    reader.finish(kUprightWidth);
    ASSERT_FALSE(HasFatalFailure());
    const int upright = reader.loadUpright();
    EXPECT_TRUE(share(reader.look(upright).pictures, shown)) << "laid out";
    reader.giveUpLayout();
    EXPECT_EQ(reader.load(kSidewaysWidth), page) << "turned back";
  }
}

// The last picture has a page of its own upright and shares the text's sideways: one page fewer, and the pictures
// before it are the pages they were.
TEST(RelayoutKeepsPlace, PicturesBeforeOneThatJoinsTheTextStayOnScreen) {
  TurnedReader reader(picturedBook("joins_the_text", "TPPPQT"), 0);
  const auto pages = picturePages(reader);
  ASSERT_EQ(pages.size(), 4u);
  for (const int page : pages) {
    SCOPED_TRACE("page " + std::to_string(page));
    reader.goTo(page);
    const auto shown = reader.look(page).pictures;
    reader.giveUpLayout();
    reader.finishSideways();
    ASSERT_FALSE(HasFatalFailure());
    const int sideways = reader.load(kSidewaysWidth);
    EXPECT_TRUE(share(reader.look(sideways).pictures, shown));
    EXPECT_EQ(reader.look(sideways).words, page == pages.back()) << "the last picture has the text beside it";
    reader.giveUpLayout();
    EXPECT_EQ(reader.loadUpright(), page);
  }
}

// A long chapter of pictures is not waited for: the page is up once it is laid out.
TEST(RelayoutKeepsPlace, AChapterOfPicturesNeedNotBeLaidOutToItsEnd) {
  TurnedReader reader(picturedBook("only_pictures", std::string(30, 'P')), 0);
  ASSERT_EQ(reader.section->pageCount, 30);
  reader.goTo(5);
  reader.giveUpLayout();
  reader.buildSidewaysToTarget();
  ASSERT_FALSE(HasFatalFailure());
  EXPECT_EQ(reader.section->currentPage, 5);
  EXPECT_LT(reader.section->activeBuildPageCount(), 30);
}

// Opened again on the page of a picture, which progress.bin names with the offset it shares.
TEST(RelayoutKeepsPlace, APictureReopenedStaysOnScreen) {
  TurnedReader reader(picturedBook("reopened_picture", "TPPPPT"), 0);
  const auto pages = picturePages(reader);
  ASSERT_EQ(pages.size(), 4u);
  const int page = pages[1];
  const auto offset = reader.section->getVisibleTextOffsetForPage(static_cast<uint16_t>(page));
  ASSERT_TRUE(offset.has_value());
  reader.target = EpubNavigationTarget::makeSavedPage(0, page, reader.section->pageCount, 0, *offset);
  ASSERT_EQ(reader.loadUpright(), page);
  const auto shown = reader.look(page).pictures;
  reader.giveUpLayout();
  reader.buildSidewaysToTarget();
  ASSERT_FALSE(HasFatalFailure());
  EXPECT_TRUE(share(reader.look(reader.section->currentPage).pictures, shown));
}

// The same place opened under a layout made since: the font of the book's profile changed from another book (X4,
// 2.60.0-rc.1, discussion #1304). The page has another number there, and the offset alone names the page of the text
// after the pictures.
TEST(RelayoutKeepsPlace, APictureReopenedUnderAnotherLayoutStaysOnScreen) {
  for (const std::string parts : {"TPT", "TPPPPT"}) {
    SCOPED_TRACE(parts);
    TurnedReader reader(picturedBook("reopened_elsewhere_" + parts, parts), 0);
    const auto pages = picturePages(reader);
    ASSERT_EQ(pages.size(), parts.size() - 2);
    for (const int page : pages) {
      SCOPED_TRACE("page " + std::to_string(page));
      const auto shown = reader.look(page).pictures;
      const auto offset = reader.section->getVisibleTextOffsetForPage(static_cast<uint16_t>(page));
      ASSERT_TRUE(offset.has_value());
      EpubProgressRecord record;  // as EpubReaderActivity::onExit() writes it
      record.page = page;
      record.pageCount = reader.section->pageCount;
      record.visibleOffset = offset;
      record.picture = EpubNavigationTarget::picturePageOf(*reader.section, *offset, page);
      uint8_t bytes[EpubProgressRecord::kMaxSize] = {};
      const auto read = EpubProgressRecord::decode(bytes, record.encode(bytes, BookFormat::Epub), BookFormat::Epub);
      ASSERT_TRUE(read.has_value());
      reader.section.reset();
      reader.finishSideways();
      ASSERT_FALSE(HasFatalFailure());
      reader.target = EpubNavigationTarget::makeFromRecord(*read);
      const int sideways = reader.load(kSidewaysWidth);
      EXPECT_NE(sideways, page) << "the number says it too: the test says nothing";
      EXPECT_TRUE(share(reader.look(sideways).pictures, shown)) << "sideways page " << sideways;
      reader.section.reset();
      reader.target = EpubNavigationTarget::makePage(0);
      reader.loadUpright();
    }
  }
}

// A record from before the number was written (2.58, 2.60.0-rc.1), and the first open after the update: the chapter is
// laid out anew, as it was, and the page is asked of the build. It came up on the text after the pictures.
TEST(RelayoutKeepsPlace, APictureSavedWithoutItsNumberIsFoundWhileTheChapterIsLaidOut) {
  for (const std::string parts : {"TPT", "TPPPPT", "PPPPPPPPPP"}) {
    SCOPED_TRACE(parts);
    TurnedReader reader(picturedBook("no_number_" + parts, parts), 0);
    auto pages = picturePages(reader);
    ASSERT_EQ(pages.size(), static_cast<size_t>(std::count(parts.begin(), parts.end(), 'P')));
    // The page of the text starts at the same offset. The chapter's last page is up with the end of the build.
    if (pages.back() + 1 < reader.section->pageCount) {
      pages.push_back(pages.back() + 1);
    } else {
      pages.pop_back();
    }
    std::vector<EpubProgressRecord> records;
    for (const int page : pages) {
      EpubProgressRecord record;
      record.page = page;
      record.pageCount = reader.section->pageCount;
      record.visibleOffset = reader.section->getVisibleTextOffsetForPage(static_cast<uint16_t>(page));
      ASSERT_EQ(record.visibleOffset,
                reader.section->getVisibleTextOffsetForPage(static_cast<uint16_t>(pages.front())));
      records.push_back(record);
    }
    for (const EpubProgressRecord& record : records) {
      SCOPED_TRACE("page " + std::to_string(record.page));
      uint8_t bytes[EpubProgressRecord::kMaxSize] = {};
      const auto read = EpubProgressRecord::decode(bytes, record.encode(bytes, BookFormat::Epub), BookFormat::Epub);
      ASSERT_TRUE(read.has_value());
      reader.section.reset();
      reader.target = EpubNavigationTarget::makeFromRecord(*read).atItsText();
      reader.buildToTarget(kUprightWidth);
      ASSERT_FALSE(HasFatalFailure());
      EXPECT_EQ(reader.section->currentPage, record.page);
    }
  }
}

// The page of the text after the pictures says so: under another layout its number is that of one of them, which starts
// at the same offset.
TEST(RelayoutKeepsPlace, TheTextAfterPicturesReopenedUnderAnotherLayoutStaysOnScreen) {
  TurnedReader reader(picturedBook("text_after_pictures", "TPPPPT"), 0);
  const int page = picturePages(reader).back() + 1;
  EpubProgressRecord record;
  record.page = page;
  record.pageCount = reader.section->pageCount;
  record.visibleOffset = reader.section->getVisibleTextOffsetForPage(static_cast<uint16_t>(page));
  ASSERT_TRUE(record.visibleOffset.has_value());
  record.picture = EpubNavigationTarget::picturePageOf(*reader.section, *record.visibleOffset, page);
  uint8_t bytes[EpubProgressRecord::kMaxSize] = {};
  const auto read = EpubProgressRecord::decode(bytes, record.encode(bytes, BookFormat::Epub), BookFormat::Epub);
  ASSERT_TRUE(read.has_value());
  reader.section.reset();
  reader.finishSideways();
  ASSERT_FALSE(HasFatalFailure());
  ASSERT_EQ(reader.section->getVisibleTextOffsetForPage(static_cast<uint16_t>(page)), record.visibleOffset)
      << "the number is no picture's there: the test says nothing";
  reader.target = EpubNavigationTarget::makeFromRecord(*read);
  const auto shown = reader.look(reader.load(kSidewaysWidth));
  EXPECT_TRUE(shown.words);
  EXPECT_TRUE(shown.pictures.empty());
}

// A bookmark on such a page, the book closed in between: in the other layout it is on the same picture, and back in the
// first one on its own page. A jump to it, before its chapter is shown, lands there too.
TEST(RelayoutKeepsPlace, ABookmarkOnAPictureStaysOnIt) {
  for (const std::string parts : {"TPT", "TPPPPT", "TPTPTPT", "PPPT"}) {
    SCOPED_TRACE(parts);
    const auto epub = picturedBook("starred_" + parts, parts);
    TurnedReader reader(epub, 0);
    const auto pages = picturePages(reader);
    ASSERT_FALSE(pages.empty());
    std::vector<std::set<std::string>> shown;
    {
      BookmarkStore store;
      store.load(epub->getCachePath());
      for (const int page : pages) {
        shown.push_back(reader.look(page).pictures);
        ASSERT_TRUE(store.toggle(0, static_cast<uint16_t>(page), StarAnchoring::forPage(*reader.section, page)));
      }
      store.save();
    }
    reader.section.reset();
    reader.finishSideways();
    ASSERT_FALSE(HasFatalFailure());
    BookmarkStore store;
    store.load(epub->getCachePath());
    const auto starred = starsOf(store);
    ASSERT_EQ(starred.size(), pages.size());
    for (size_t i = 0; i < pages.size(); ++i) {
      SCOPED_TRACE("jump to the star on page " + std::to_string(pages[i]));
      const StarAnchor& anchor = starred[i].anchor;
      reader.target = EpubNavigationTarget::makeSavedPage(0, pages[i], 0, 0, *StarAnchoring::knownOffset(anchor),
                                                          StarAnchoring::pictureOf(anchor));
      const int landed = reader.load(kSidewaysWidth);
      EXPECT_TRUE(share(reader.look(landed).pictures, shown[i])) << "sideways page " << landed;
    }
    EXPECT_TRUE(StarAnchoring::settleKnown(store, *reader.section, 0));
    const auto sideways = allOf(store);
    for (size_t i = 0; i < pages.size(); ++i) {
      const int page = sideways.at(i).pageNumber;
      EXPECT_TRUE(share(reader.look(page).pictures, shown[i])) << "page " << pages[i] << " -> " << page;
    }
    reader.section.reset();
    reader.target = EpubNavigationTarget::makePage(0);
    reader.loadUpright();
    BookmarkStore again;
    again.load(epub->getCachePath());
    EXPECT_TRUE(StarAnchoring::settleKnown(again, *reader.section, 0));
    const auto upright = allOf(again);
    for (size_t i = 0; i < pages.size(); ++i) EXPECT_EQ(upright.at(i).pageNumber, pages[i]);
  }
}

// A bookmark on the page of the text after them starts at the same offset, and says it is on the text: under another
// layout its number is that of a picture.
TEST(RelayoutKeepsPlace, ABookmarkOnTheTextAfterPicturesStaysOnIt) {
  const auto epub = picturedBook("starred_text", "TPPPPT");
  TurnedReader reader(epub, 0);
  const int page = picturePages(reader).back() + 1;
  {
    BookmarkStore store;
    store.load(epub->getCachePath());
    ASSERT_TRUE(store.toggle(0, static_cast<uint16_t>(page), StarAnchoring::forPage(*reader.section, page)));
    store.save();
  }
  reader.section.reset();
  reader.finishSideways();
  ASSERT_FALSE(HasFatalFailure());
  BookmarkStore store;
  store.load(epub->getCachePath());
  ASSERT_EQ(store.count(), 1u);
  const uint32_t offset = *StarAnchoring::knownOffset(starsOf(store).at(0).anchor);
  ASSERT_EQ(reader.section->getVisibleTextOffsetForPage(static_cast<uint16_t>(page)), offset)
      << "the number is no picture's there: the test says nothing";
  EXPECT_TRUE(StarAnchoring::settleKnown(store, *reader.section, 0));
  const auto shown = reader.look(starsOf(store).at(0).bookmark.pageNumber);
  EXPECT_TRUE(shown.words);
  EXPECT_TRUE(shown.pictures.empty());
}

// A bookmark made while its chapter is laid out: how many pictures come before the text is not known until the build is
// past them. Once it is done the bookmark says what one made then would, and in a layout with another number of these
// pages it is on the same pictures.
TEST(RelayoutKeepsPlace, ABookmarkMadeAmongPicturesDuringTheBuildLearnsHowManyThereAre) {
  constexpr size_t kPictures = 40;  // more than a step of the build reads (1 KB), so that one ends among them
  const auto epub = picturedBook("starred_in_build", "T" + std::string(kPictures, 'W') + "TTTTTTTT");
  TurnedReader reader(epub, 0);
  reader.section.reset();
  reader.target = EpubNavigationTarget::makePage(0);
  BookmarkStore store;
  store.load(epub->getCachePath());
  std::vector<std::set<std::string>> shown;  // on each page with nothing but pictures
  std::set<std::string> seen;
  bool countUnknown = false;
  reader.buildSidewaysUntil([&](const Section& section) {
    for (int page = static_cast<int>(shown.size()); page < section.activeBuildPageCount() && seen.size() < kPictures;
         ++page) {
      const auto look = reader.look(page);
      const StarAnchor anchor = StarAnchoring::forPage(section, page);
      EXPECT_TRUE(store.toggle(0, static_cast<uint16_t>(page), anchor));
      seen.insert(look.pictures.begin(), look.pictures.end());
      shown.push_back(look.words ? std::set<std::string>{} : look.pictures);
      countUnknown |= !shown.back().empty() && anchor.picture > 0 && anchor.pictures == 0;
    }
    return seen.size() == kPictures;
  });
  ASSERT_FALSE(HasFatalFailure());
  ASSERT_TRUE(countUnknown) << "the build was past the pictures at once: the test says nothing";

  reader.finishSideways();
  ASSERT_FALSE(HasFatalFailure());
  EXPECT_TRUE(StarAnchoring::settleKnown(store, *reader.section, 0));
  const auto settled = starsOf(store);
  ASSERT_EQ(settled.size(), shown.size());
  int sidewaysPages = 0;
  for (size_t i = 0; i < shown.size(); ++i) {
    SCOPED_TRACE("page " + std::to_string(i));
    const StarAnchor now = StarAnchoring::forPage(*reader.section, static_cast<int>(i));
    sidewaysPages = std::max<int>(sidewaysPages, now.pictures);
    EXPECT_EQ(settled[i].bookmark.pageNumber, i);
    EXPECT_EQ(settled[i].anchor.offset, now.offset);
    EXPECT_EQ(settled[i].anchor.picture, now.picture);
    EXPECT_EQ(settled[i].anchor.pictures, now.pictures);
  }

  reader.target = EpubNavigationTarget::makePage(0);
  reader.loadUpright();
  const auto uprightPages = static_cast<int>(picturePages(reader).size());
  ASSERT_GT(std::abs(sidewaysPages - uprightPages), 1) << "as many in both layouts: the test says nothing";
  EXPECT_TRUE(StarAnchoring::settleKnown(store, *reader.section, 0));
  const auto upright = allOf(store);
  for (size_t i = 0; i < shown.size(); ++i) {
    if (shown[i].empty()) continue;
    const int page = upright.at(i).pageNumber;
    EXPECT_TRUE(share(reader.look(page).pictures, shown[i]))
        << "sideways page " << i << " -> upright " << page << " (" << sidewaysPages << " -> " << uprightPages << ")";
  }
}

// Nor is it known in a chapter cut off among them for want of memory. Laid out whole later, in the same layout, the
// chapter says it, and the bookmark takes it from there.
TEST(RelayoutKeepsPlace, ABookmarkInAChapterCutOffAmongPicturesLearnsHowManyThereAre) {
  const auto epub = picturedBook("starred_cut", "TWWWWWWWWEWWWWWWWWT");
  TurnedReader reader(epub, 0, /*cellTexts=*/0);
  ASSERT_TRUE(reader.section->isCutForHeap());
  const auto pages = picturePages(reader);
  ASSERT_GE(pages.size(), 3u);
  BookmarkStore store;
  store.load(epub->getCachePath());
  std::vector<std::set<std::string>> shown;
  for (const int page : pages) {
    shown.push_back(reader.look(page).pictures);
    const StarAnchor anchor = StarAnchoring::forPage(*reader.section, page);
    ASSERT_EQ(anchor.pictures, 0) << "known at once: the test says nothing";
    ASSERT_TRUE(store.toggle(0, static_cast<uint16_t>(page), anchor));
  }

  const int cutPages = reader.section->pageCount;
  reader.section.reset();
  {
    GfxRenderer renderer;
    Section whole(epub, 0, renderer);
    ASSERT_TRUE(whole.createSectionFile(turnedParams(kUprightWidth), {}, /*skipEviction=*/true));
  }
  reader.target = EpubNavigationTarget::makePage(0);
  reader.loadUpright();
  ASSERT_GT(reader.section->pageCount, cutPages);
  EXPECT_TRUE(StarAnchoring::settleKnown(store, *reader.section, 0));
  const auto whole = starsOf(store);
  ASSERT_EQ(whole.size(), pages.size());
  for (size_t i = 0; i < pages.size(); ++i) {
    SCOPED_TRACE("page " + std::to_string(pages[i]));
    const StarAnchor now = StarAnchoring::forPage(*reader.section, pages[i]);
    ASSERT_GT(now.pictures, 0);
    EXPECT_EQ(whole[i].bookmark.pageNumber, pages[i]);
    EXPECT_EQ(whole[i].anchor.picture, now.picture);
    EXPECT_EQ(whole[i].anchor.pictures, now.pictures);
  }

  reader.section.reset();
  reader.finishSideways();
  ASSERT_FALSE(HasFatalFailure());
  EXPECT_TRUE(StarAnchoring::settleKnown(store, *reader.section, 0));
  const auto sideways = allOf(store);
  for (size_t i = 0; i < pages.size(); ++i) {
    const int page = sideways.at(i).pageNumber;
    EXPECT_TRUE(share(reader.look(page).pictures, shown[i])) << "upright page " << pages[i] << " -> sideways " << page;
  }
}

// A chapter cut off for want of memory among its pictures, and whole in the other layout: the pages it has say neither
// how many pictures there are nor that the last of them is the page of the text.
TEST(RelayoutKeepsPlace, APictureOfAChapterCutOffAmongThemStaysOnScreen) {
  for (const std::string parts : {"TPPPPEPPPPT", "TPPPPET", "TPPET", "TPPPEWWWWWWT"}) {
    SCOPED_TRACE(parts);
    TurnedReader reader(picturedBook("cut_pictures_" + parts, parts), 0, /*cellTexts=*/0);
    ASSERT_TRUE(reader.section->isCutForHeap());
    const auto pages = picturePages(reader);
    ASSERT_EQ(pages.size(), parts.find('E') - 2) << "the page the build was at is gone";
    for (const int page : pages) {
      SCOPED_TRACE("page " + std::to_string(page));
      reader.goTo(page);
      const auto shown = reader.look(page).pictures;
      reader.giveUpLayout();
      reader.finishSideways();
      ASSERT_FALSE(HasFatalFailure());
      const int sideways = reader.load(kSidewaysWidth);
      ASSERT_FALSE(reader.section->isTruncatedCache());
      EXPECT_TRUE(share(reader.look(sideways).pictures, shown)) << "sideways page " << sideways;
      reader.giveUpLayout();
      EXPECT_EQ(reader.loadUpright(), page) << "turned back";
    }
  }
}

// How many pictures there are is known where the chapter's own markup ends it, at the same place in every layout, and
// not where the heap did.
TEST(RelayoutKeepsPlace, OnlyAChapterTheHeapCutLeavesTheNumberOfItsPicturesOpen) {
  for (const std::string parts : {"TPPPPX", "TPPPPE"}) {
    SCOPED_TRACE(parts);
    TurnedReader reader(picturedBook("number_of_pictures_" + parts, parts), 0, /*cellTexts=*/0);
    const bool cutForHeap = parts.back() == 'E';
    ASSERT_TRUE(reader.section->isTruncatedCache());
    ASSERT_EQ(reader.section->isCutForHeap(), cutForHeap);
    const auto pages = picturePages(reader);
    // The page a build is at when the heap runs out is gone; markup that ends it leaves that page, and the word before
    // the error on one more.
    ASSERT_EQ(pages.size(), cutForHeap ? 3u : 4u);
    reader.goTo(pages[1]);
    reader.giveUpLayout();
    EXPECT_EQ(reader.target.picture.number, 1);
    EXPECT_EQ(reader.target.picture.of, cutForHeap ? 0 : 4);
  }
}

// The last page of a cut chapter can as well be one of text.
TEST(RelayoutKeepsPlace, ThePagesOfACutChapterKeepTheirText) {
  TurnedReader reader(picturedBook("cut_text", "TPPTETPT"), 0, /*cellTexts=*/0);
  ASSERT_TRUE(reader.section->isCutForHeap());
  const int cutPages = reader.section->pageCount;
  for (int page = 0; page < cutPages; ++page) {
    SCOPED_TRACE("page " + std::to_string(page));
    reader.goTo(page);
    const auto offset = reader.section->getVisibleTextOffsetForPage(static_cast<uint16_t>(page));
    ASSERT_TRUE(offset.has_value());
    const auto shown = reader.look(page);
    reader.giveUpLayout();
    reader.finishSideways();
    ASSERT_FALSE(HasFatalFailure());
    const int sideways = reader.load(kSidewaysWidth);
    if (shown.words) {
      expectOffsetOnPage(*reader.section, sideways, *offset);
    } else {
      EXPECT_TRUE(share(reader.look(sideways).pictures, shown.pictures));
    }
    reader.giveUpLayout();
    EXPECT_EQ(reader.loadUpright(), page) << "turned back";
  }
}
