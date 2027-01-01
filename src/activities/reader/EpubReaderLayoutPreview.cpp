// EpubReaderActivity's page laid out alone for a change on the Layout sheet (LayoutPreview,
// docs/design/layout-preview.md): where it starts, when it is laid out, and how the chapter laid out anew behind it
// takes over. The passes that draw it are the reader's own (EpubReaderActivity.cpp, loadShownPage).

#include <Epub/Page.h>
#include <GfxRenderer.h>
#include <HalCapabilities.h>
#include <HalPowerManager.h>
#include <Logging.h>
#include <Memory.h>
#include <ScratchLend.h>

#include "EpubReaderActivity.h"
#include "LayoutPreview.h"
#include "LayoutPreviewPages.h"
#include "ReaderBarsController.h"
#include "SdCardFontGlobals.h"
#include "SdCardFontSystem.h"
#include "activities/RenderLock.h"

namespace {
// One idle step of the search for the page's place: short enough that a press never waits for it.
constexpr uint32_t PLACE_BUDGET_MS = 15;

// The place of a later page in the chapter's file at `path`, the one that starts with the text at `offset`, read on
// from the place of an earlier one. Null where there is none.
std::unique_ptr<PagePreview> placeFrom(const std::string& path, const PagePreview& earlier, const uint32_t offset,
                                       const bool atBreak) {
  const auto finder = makeUniqueNoThrow<PagePreviewFinder>();
  if (finder && finder->begin(path, offset, PagePreviewFinder::Starts::Text, &earlier, atBreak) &&
      finder->step(0) == PagePreviewFinder::Step::Found && finder->found().offset == offset) {
    return makeUniqueNoThrow<PagePreview>(finder->found());
  }
  LOG_INF("ERS", "Layout preview: no place for the page at text %lu", static_cast<unsigned long>(offset));
  return nullptr;
}
}  // namespace

bool EpubReaderActivity::beginPreview(const ReaderLayoutValues& sectionValues) {
  using Place = LayoutPreview::Place;
  if (layoutPreview_) return true;
  if (!epub || !section || section->hasActiveBuild() || section->currentPage < 0 ||
      section->currentPage >= section->pageCount) {
    return false;
  }
  auto preview = makeUniqueNoThrow<LayoutPreview>();
  if (!preview) return false;
  preview->spine = currentSpineIndex;
  preview->page = section->currentPage;
  preview->sectionValues = preview->wanted = sectionValues;
  if (section->currentPage == 0) {
    preview->state = Place::Found;  // the chapter as it stands
  } else {
    std::unique_ptr<Page> page = section->loadPageFromSectionFile();
    const auto offset = section->getVisibleTextOffsetForPage(static_cast<uint16_t>(section->currentPage));
    bool canBeFound = page && offset;
    if (page) preview->lookedFor = PageStart(*page);
    const bool atBreak = page && page->startsAtBreak;
    page.reset();  // before the next one is read
    const auto starts = preview->lookedFor.starts;
    preview->startsWithPicture = starts == PagePreviewFinder::Starts::Other;
    if (canBeFound && preview->startsWithPicture) canBeFound = NavigationTarget::isFirstAfterText(*section);
    if (canBeFound) preview->finder = makeUniqueNoThrow<PagePreviewFinder>();
    if (!preview->finder ||
        !preview->finder->begin(Section::sectionHtmlCachePath(epub->getCachePath(), currentSpineIndex), *offset, starts,
                                nullptr, atBreak)) {
      LOG_INF("ERS", "Layout preview: no place for page %d of spine %d; the chapter is laid out at each change",
              section->currentPage + 1, currentSpineIndex);
      preview->finder.reset();
      preview->state = Place::None;
    }
  }
  layoutPreview_ = std::move(preview);
  noteWholeSection();
  return true;
}

void EpubReaderActivity::noteWholeSection() {
  if (!layoutPreview_ || !section || section->hasActiveBuild() || sectionStale()) return;
  layoutPreview_->whole.reset();
  const Section::BuildParams params = makeSectionBuildParams();
  // The settings have moved on where a press came before the tab's first idle step.
  if (Section::layoutFingerprintFor(params) != section->layoutFingerprint()) return;
  layoutPreview_->whole =
      LayoutPreview::Whole{layoutPreview_->sectionValues, params, section->currentPage, layoutPreview_->pageIsSections};
}

bool EpubReaderActivity::goBackToWholeSection() {
  if (!layoutPreview_ || !layoutPreview_->whole) return false;
  const LayoutPreview::Whole whole = *layoutPreview_->whole;
  auto loaded = makeUniqueNoThrow<Section>(epub, currentSpineIndex, renderer);
  section.reset();  // the layout under way, out of the buffer lent to it
  if (!loaded || !loaded->loadSectionFile(whole.params) || whole.page < 0 || whole.page >= loaded->pageCount) {
    LOG_INF("ERS", "Layout preview: the layout before is not on the card any more");
    layoutPreview_->whole.reset();
    return false;
  }
  section = std::move(loaded);
  int page = whole.page;
  if (whole.turned) {
    // Where the page on screen lies in this layout; one not laid out yet has no end, and goes by its first character.
    page = (layoutPreview_->laidOut ? previewedPageInSection() : sectionPageAt(layoutPreview_->place.offset))
               .value_or(page);
  }
  section->currentPage = page;
  layoutPreview_->sectionValues = whole.values;
  layoutPreview_->page = page;
  layoutPreview_->leadsTo = LayoutPreview::kNoPage;  // a page of the layout given up
  layoutPreview_->pageIsSections = whole.pageIsSections;
  // The page on screen starts elsewhere than that one: the reader's place is its first character (readingOffset()), for
  // a book left now, and for a change that lays the chapter out at once.
  if (layoutPreview_->needed()) landedText_ = {currentSpineIndex, page, layoutPreview_->place.offset};
  anchorNavTargetToCurrentPage();
  readerPhase_ = ReaderPhase::READING;
  backgroundBuildPercent_ = -1;
  buildPageOnScreen_ = {};
  oweBuildPageAfterOverlay();
  // Nothing drew since the last push: the build has its own memory, and the bars push whatever they draw.
  recoverSecondaryBufferIfNeeded(HalDisplay::WriteBufferHolds::DisplayedFrame);
  return true;
}

bool EpubReaderActivity::lookForPreviewPlace(const uint32_t budgetMs) {
  using Place = LayoutPreview::Place;
  if (layoutPreview_->state == Place::Looking) {
    switch (layoutPreview_->finder->step(budgetMs)) {
      case PagePreviewFinder::Step::More:
        break;
      case PagePreviewFinder::Step::Found:
        layoutPreview_->place = layoutPreview_->finder->found();
        layoutPreview_->finder.reset();
        if (layoutPreview_->lookedFor.losesPicture(layoutPreview_->place)) {
          LOG_INF("ERS",
                  "Layout preview: page %d of spine %d starts with a picture in its line; the chapter is laid out"
                  " at each change",
                  layoutPreview_->page + 1, layoutPreview_->spine);
          layoutPreview_->state = Place::None;
          break;
        }
        layoutPreview_->state = Place::Found;
        LOG_DBG("ERS", "Layout preview: page %d of spine %d starts at text %lu, byte %lu, in %u elements",
                layoutPreview_->page + 1, layoutPreview_->spine,
                static_cast<unsigned long>(layoutPreview_->place.offset),
                static_cast<unsigned long>(layoutPreview_->place.begin), layoutPreview_->place.tagCount);
        break;
      case PagePreviewFinder::Step::Failed:
        layoutPreview_->finder.reset();
        layoutPreview_->state = Place::None;
        break;
    }
  }
  return layoutPreview_->state == Place::Found;
}

void EpubReaderActivity::stepPreviewPlace() {
  if (!liveBars_->layoutOpen()) return;
  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock() || (layoutPreview_ && layoutPreview_->state != LayoutPreview::Place::Looking)) return;
  // A card on the panel's bus is out of reach until the refresh is over, and the lock would be held for as long.
  // cppcheck-suppress knownConditionTrueFalse ; a constant of each board
  if (renderer.isRefreshPending() && !HalCapabilities::decodesThroughRefresh()) return;
  HalPowerManager::Lock powerLock;
  if (beginPreview(effectiveLayoutValues())) lookForPreviewPlace(PLACE_BUDGET_MS);
}

bool EpubReaderActivity::previewTakesChanges() const {
  if (layoutPreview_) return layoutPreview_->state != LayoutPreview::Place::None;
  return section && !section->hasActiveBuild() && section->pageCount > 0;
}

bool EpubReaderActivity::previewLayoutChange(const ReaderLayoutValues& before) {
  // Begun here where the press came before the first idle step.
  if (!beginPreview(before) || !lookForPreviewPlace(0) || !atPreviewedPlace()) return false;
  layoutPreview_->wanted = effectiveLayoutValues();
  // A page turned to since the change before (turnOnAlone) ended where it suited that layout, as those behind it did.
  // The page it led to is a number of that layout too, and stands for other text in the next one.
  layoutPreview_->place.breakAt = UINT32_MAX;
  layoutPreview_->place.shorter = false;
  layoutPreview_->behindCount = 0;
  layoutPreview_->leadsTo = LayoutPreview::kNoPage;
  // The chapter may have been about to be laid out behind the page on the glass: this one is not there yet.
  layoutPreview_->onGlass = false;
  if (sectionStale() && section->hasActiveBuild()) {
    // Still being laid out for the change before this one: given up, and begun again once this one's page is up.
    if (!goBackToWholeSection()) {
      aimAtPreviewedPlace();
      section.reset();
    }
  }
  if (liveBarsOpen()) liveOverlayPageOwed_ = liveLayoutChanged_ = true;
  oweBuildPageAfterOverlay();
  return true;
}

bool EpubReaderActivity::atPreviewedPlace() const {
  if (!layoutPreview_ || layoutPreview_->spine != currentSpineIndex) return false;
  if (layoutPreview_->awaitsPage()) {
    return navTarget.kind == NavigationTarget::Kind::VisibleOffset &&
           navTarget.visibleOffset == layoutPreview_->place.offset;
  }
  return section && section->currentPage == layoutPreview_->page;
}

bool EpubReaderActivity::previewShown() const {
  return layoutPreview_ && layoutPreview_->needed() && layoutPreview_->ready() && atPreviewedPlace();
}

bool EpubReaderActivity::sectionStale() const { return layoutPreview_ && section && layoutPreview_->sectionStale(); }

void EpubReaderActivity::settlePreview() {
  if (!layoutPreview_) return;
  if (!atPreviewedPlace()) {
    dropPreview();
    return;
  }
  // Only the Layout sheet changes the layout while the bars are open, and says so (previewLayoutChange).
  if (liveBarsOpen()) return;
  if (!layoutPreview_->needed() ||
      (layoutPreview_->ready() && layoutPreview_->laidOutKey != Section::layoutFingerprintFor(previewBuildParams()))) {
    dropPreview();
  }
}

Section::BuildParams EpubReaderActivity::previewBuildParams() const {
  Section::BuildParams params = makeSectionBuildParams();
  params.measureBodySize = false;  // one page says nothing of the book's
  return params;
}

void EpubReaderActivity::layOutPreviewPage() {
  if (!layoutPreview_ || (section && section->hasActiveBuild() && layoutPreview_->ready())) return;
  if (!layoutPreview_->needed()) {
    layoutPreview_->laidOut.reset();
    return;
  }
  if (layoutPreview_->ready()) return;
  const unsigned long startMs = millis();
  layoutPreview_->laidOut.reset();  // its file is the next one's too
  resetBackgroundBuild();           // the next chapter in a layout that is not the book's any more
  auto page = makeUniqueNoThrow<Section>(epub, currentSpineIndex, renderer);
  bool built = false;
  if (page) {
    const Section::BuildParams params = previewBuildParams();
    page->setPagePreview(&layoutPreview_->place);
    renderer.clearFontAccumulation();
    // Beside the chapter's section and the bars the heap of a board without PSRAM has no room for a build.
    ScratchLend lend(renderer, ScratchLend::Keeps::PageStaysOnGlass);
    HalPowerManager::Lock powerLock;
    page->setExternalBuildScratch(lend.arena());
    built = page->createSectionFile(params, nullptr, /*skipEviction=*/true) && page->pageCount > 0;
    page->setExternalBuildScratch(nullptr);
    layoutPreview_->laidOutKey = Section::layoutFingerprintFor(params);
  }
  if (!built) {
    LOG_ERR("ERS", "Layout preview: the page could not be laid out; laying the chapter out");
    page.reset();
    if (layoutPreview_->awaitsPage() && section && !section->hasActiveBuild() && !sectionStale()) {
      // A page turned to (turnOnAlone): the chapter has it, with some of the one before it.
      section->currentPage = sectionPageAt(layoutPreview_->place.offset).value_or(section->currentPage);
      anchorNavTargetToCurrentPage();
    }
    dropPreview();
    return;
  }
  page->currentPage = 0;
  layoutPreview_->laidOut = std::move(page);
  layoutPreview_->laidOutValues = layoutPreview_->wanted;
  previewIsNew_ = true;
  LOG_INF("ERS", "Layout preview: page laid out from text %lu to %lu of spine %d in %lu ms (free=%lu)",
          static_cast<unsigned long>(layoutPreview_->place.offset),
          static_cast<unsigned long>(layoutPreview_->place.end), currentSpineIndex, millis() - startMs,
          static_cast<unsigned long>(esp_get_free_heap_size()));
  if (layoutPreview_->awaitsPage() && section && !section->hasActiveBuild() && !sectionStale()) {
    // The chapter is laid out already: a page turned to.
    if (const auto standsFor = previewedPageInSection()) landOnPreviewedPage(*standsFor);
  }
}

void EpubReaderActivity::dropPreview() {
  const bool stale = sectionStale();
  layoutPreview_.reset();
  if (stale) resetSectionKeepingPosition();
}

void EpubReaderActivity::aimAtPreviewedPlace() {
  // The section goes now. Its page of that number is the one shown, or nearly (showAlone), unless a build has not
  // reached the page: the number is the layout's before it then, and so is the entry noted from that one.
  if (section && section->pageCount > 0 && !(section->hasActiveBuild() && layoutPreview_->awaitsPage())) {
    layoutPreview_->tocIndex = section->getTocIndexForPage(section->currentPage);
  }
  if (layoutPreview_->awaitsPage()) return;  // it is the target already
  navTarget = NavigationTarget::makeVisibleOffset(layoutPreview_->place.offset, layoutPreview_->page);
  // Of a build given up, its estimate. With none the status bar showed the new build's own after its first pages,
  // "27/~21" on the X3 at the fourth size in a row.
  navTarget.cachedPageCount = section ? section->estimatedTotalPages() : 0;
  navTarget.cachedSpineIdx = currentSpineIndex;
  landedText_ = {};
  // Both are pages of the layout that goes now.
  layoutPreview_->page = LayoutPreview::kNoPage;
  layoutPreview_->leadsTo = LayoutPreview::kNoPage;
}

bool EpubReaderActivity::relayoutMayStart() const {
  if (!liveBarsOpen()) return !uiOverPage();
  // Under the bars it is given up at the next change (previewLayoutChange). What could not be waits for them to close:
  // a chapter that only a blocking build lays out (chooseSectionBuildMode), and the glyph store's room, made before any
  // build, a wipe's seconds of it behind a popup. And what failed under them already.
  return !bookSearchShown() && layoutPreview_ && !layoutPreview_->waitsForBars && renderer.hasSecondaryBuffer() &&
         forceBlockingBuildSpine_ != currentSpineIndex && !sdFontSystem.ttfNeedsOpenRoom();
}

bool EpubReaderActivity::startRelayoutBehindPreview() {
  // The bars first, and the page under them, as their last input left them: the build then has them on the glass.
  if (!sectionStale() || !previewShown() || !relayoutMayStart() || settingsSaveOwed_ || liveLayoutOwed_ ||
      liveOverlayStale_ || liveOverlayPageOwed_ || overlayLeftOnPanel_ || renderer.isRefreshPending() ||
      isUpdateSuperseded() || lastRenderedSpineIndex_ != currentSpineIndex ||
      lastRenderedPageIndex_ != section->currentPage) {
    return false;
  }
  LOG_INF("ERS", "Laying spine %d out anew behind the page laid out alone", currentSpineIndex);
  layoutPreview_->onGlass = true;
  layoutPreview_->waitsForBars = false;
  aimAtPreviewedPlace();
  section.reset();
  requestUpdate();
  return true;
}

std::optional<int> EpubReaderActivity::sectionPageAt(const uint32_t offset) const {
  return NavigationTarget::makeVisibleOffset(offset).pageIn(*section);
}

std::optional<int> EpubReaderActivity::previewedPageInSection() const {
  const PagePreview& place = layoutPreview_->place;
  if (place.end == UINT32_MAX) {  // the chapter ends on it
    if (section->hasActiveBuild() || section->pageCount == 0) return std::nullopt;
    return section->pageCount - 1;
  }
  const auto next = sectionPageAt(place.end);
  if (!next) return std::nullopt;
  const bool picture = !place.hasText;
  const uint32_t lastEnd = picture ? place.offset : place.end;
  int last = -1;
  if (lastEnd > 0) {
    const auto page = sectionPageAt(lastEnd - 1);
    if (!page) return std::nullopt;
    last = *page;
  }
  return LayoutPreviewPages::standsFor(last, *next, picture);
}

void EpubReaderActivity::landOnPreviewedPage(const int page) {
  LOG_INF("ERS", "The page laid out alone stands for page %d of spine %d", page + 1, currentSpineIndex);
  section->currentPage = page;
  navTarget = NavigationTarget::makePage(page);
  layoutPreview_->page = page;
  layoutPreview_->pageIsSections = false;
  layoutPreview_->leadsTo = LayoutPreview::kNoPage;
  if (const PagePreview& place = layoutPreview_->place; place.endsAtText && place.end != UINT32_MAX && place.end > 0) {
    // One begins there when the text before it is on another. What the chapter has between the two is on this page.
    const auto next = sectionPageAt(place.end);
    const auto last = sectionPageAt(place.end - 1);
    if (next && last && *next != *last) layoutPreview_->leadsTo = *next;
  }
  landedText_ = {currentSpineIndex, page, layoutPreview_->place.offset};
  // Its number on the panel's record changes with it: it is up, or owed, as it was.
  if (buildDisplayedPage_ >= 0) buildDisplayedPage_ = page;
  if (buildPageOnScreen_.spine == currentSpineIndex) buildPageOnScreen_.page = page;
}

void EpubReaderActivity::resolveTargetInSection() {
  const bool preview = previewShown() && layoutPreview_->awaitsPage();
  navTarget.resolveInto(*section, currentSpineIndex);
  noteLandedText(navTarget);
  if (preview) landOnPreviewedPage(previewedPageInSection().value_or(section->currentPage));
}

bool EpubReaderActivity::turnsToNextPage() const {
  return !previewShown() || (section && layoutPreview_->leadsTo == section->currentPage + 1);
}

bool EpubReaderActivity::turnOnAlone() {
  LayoutPreview& preview = *layoutPreview_;
  const PagePreview& shown = preview.place;
  if (!shown.endsAtText || shown.end == UINT32_MAX) return false;
  const auto next = placeFrom(Section::sectionHtmlCachePath(epub->getCachePath(), currentSpineIndex), shown, shown.end,
                              shown.endsAtBreak);
  if (!next || !LayoutPreviewPages::movesOn(shown.offset, next->offset, next->pastPicture)) return false;
  if (section && !section->hasActiveBuild() && !sectionStale()) {
    const auto at = sectionPageAt(next->offset);
    const auto pageStart = at ? section->getVisibleTextOffsetForPage(static_cast<uint16_t>(*at)) : std::nullopt;
    const auto nextStart = at ? section->getVisibleTextOffsetAfterPage(static_cast<uint16_t>(*at)) : std::nullopt;
    if (pageStart && nextStart) {
      const auto ending = LayoutPreviewPages::endingFrom(next->offset, *pageStart, *nextStart);
      if (ending == LayoutPreviewPages::Ending::AtNextPage) next->breakAt = *nextStart;
      next->shorter = ending == LayoutPreviewPages::Ending::Shorter;
    }
  }
  if (preview.behindCount == 0) {
    preview.first = shown;
    preview.firstStartsWithPicture = preview.startsWithPicture;
    preview.firstIsBehind = true;
  }
  if (preview.behindCount == LayoutPreview::kMaxBehind) {
    std::move(preview.behind.begin() + 1, preview.behind.end(), preview.behind.begin());
    preview.behindCount--;
    preview.firstIsBehind = false;
  }
  preview.behind[preview.behindCount++] = {shown.offset, shown.startsAtBreak};
  showAlone(*next, 1);
  return true;
}

bool EpubReaderActivity::turnBackAlone() {
  LayoutPreview& preview = *layoutPreview_;
  if (preview.behindCount == 0) return false;
  const LayoutPreview::Behind start = preview.behind[preview.behindCount - 1];
  // Not by its offset: where the first is a picture's page, the page of the text after it has the same.
  const bool toFirst = preview.behindCount == 1 && preview.firstIsBehind;
  const auto before = toFirst ? makeUniqueNoThrow<PagePreview>(preview.first)
                              : placeFrom(Section::sectionHtmlCachePath(epub->getCachePath(), currentSpineIndex),
                                          preview.first, start.offset, start.startsAtBreak);
  if (!before) return false;
  before->breakAt = preview.place.offset;  // the page as it was
  before->shorter = false;
  preview.behindCount--;
  showAlone(*before, -1);
  preview.startsWithPicture = toFirst && preview.firstStartsWithPicture;
  return true;
}

void EpubReaderActivity::showAlone(const PagePreview& next, const int step) {
  if (section && section->hasActiveBuild()) {
    // The page's layout needs the chapter's memory, and its style rules are the chapter's: given up, and begun again
    // once the page is up.
    if (!goBackToWholeSection()) {
      aimAtPreviewedPlace();
      section.reset();
    }
  }
  layoutPreview_->laidOut.reset();  // it was laid out from the place that goes now
  layoutPreview_->place = next;
  layoutPreview_->startsWithPicture = false;
  layoutPreview_->pageIsSections = false;
  layoutPreview_->page = LayoutPreview::kNoPage;
  layoutPreview_->leadsTo = LayoutPreview::kNoPage;
  const bool pages = section && section->pageCount > 0;
  // Of a build given up above, or of the layout before it: the target's (aimAtPreviewedPlace).
  const int pageCount = pages                                           ? section->pageCount
                        : navTarget.cachedSpineIdx == currentSpineIndex ? navTarget.cachedPageCount
                                                                        : 0;
  const int number = std::max(
      0, pages ? std::min<int>(section->currentPage + step, section->pageCount - 1) : navTarget.fallbackPage + step);
  if (section) section->currentPage = number;
  if (layoutPreview_->whole) {
    layoutPreview_->whole->page = number;
    layoutPreview_->whole->pageIsSections = false;
    layoutPreview_->whole->turned = true;
  }
  navTarget = NavigationTarget::makeVisibleOffset(next.offset, number);
  navTarget.cachedPageCount = pageCount;
  navTarget.cachedSpineIdx = currentSpineIndex;
  landedText_ = {currentSpineIndex, number, next.offset};
}

std::optional<bool> EpubReaderActivity::turnFromPreview(const bool isForwardTurn) {
  if (!previewShown()) return std::nullopt;
  const PagePreview& place = layoutPreview_->place;
  // The chapter's last page, or its first: one of text that starts at 0 can have a picture's before it.
  const bool leaves = isForwardTurn ? place.end == UINT32_MAX
                                    : place.fromStart() || (place.offset == 0 && layoutPreview_->startsWithPicture);
  if (isForwardTurn && !sectionStale() && layoutPreview_->leadsTo != LayoutPreview::kNoPage) {
    section->currentPage = layoutPreview_->leadsTo;
    anchorNavTargetToCurrentPage();
  } else if (isForwardTurn ? turnOnAlone() : turnBackAlone()) {
    oweBuildPageAfterOverlay();
    lastPageTurnTime = millis();
    forceLoadLargeImages = false;
    pageHasPlaceholders = false;
    return true;
  } else if (!sectionStale() && !layoutPreview_->awaitsPage()) {
    if (leaves) return std::nullopt;  // as any page, from the one it stands for
    auto target = NavigationTarget::makeVisibleOffset(place.offset);
    target.turnOff(*layoutPreview_->laidOut, place, layoutPreview_->startsWithPicture, isForwardTurn);
    const auto page = target.pageIn(*section);
    if (!page || *page < 0) return std::nullopt;  // the chapter's first page after all
    section->currentPage = *page;
    anchorNavTargetToCurrentPage();
  } else if (leaves) {
    // Out of the chapter, which then need not be laid out anew now.
    if (!isForwardTurn && currentSpineIndex == 0) return false;
    currentSpineIndex += isForwardTurn ? 1 : -1;
    navTarget = isForwardTurn && currentSpineIndex < epub->getSpineItemsCount() ? NavigationTarget::makePage(0)
                                                                                : NavigationTarget::makeLastPage();
    section.reset();
  } else {
    // The chapter is not laid out that far yet: it lands there once it is.
    const bool stale = sectionStale();
    aimAtPreviewedPlace();  // with the page it was on, for a book left before that (savePlaceInText)
    navTarget.turnOff(*layoutPreview_->laidOut, place, layoutPreview_->startsWithPicture, isForwardTurn);
    if (stale) section.reset();
  }
  layoutPreview_.reset();
  landedText_ = {};
  oweBuildPageAfterOverlay();
  lastPageTurnTime = millis();
  forceLoadLargeImages = false;
  pageHasPlaceholders = false;
  return true;
}

std::unique_ptr<Page> EpubReaderActivity::loadShownPage(BuildArena* arena) const {
  if (previewShown()) return layoutPreview_->laidOut->loadPageFromSectionFile();
  if (!section) return nullptr;
  // A build's page table is not on the card before its end.
  return section->hasActiveBuild()
             ? section->loadPageFromActiveBuild(static_cast<uint16_t>(section->currentPage), arena)
             : section->loadPageFromSectionFile();
}
