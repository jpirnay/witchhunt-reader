#include "LineReaderActivity.h"

#include <HalClock.h>
#include <HalPowerManager.h>
#include <HalStorage.h>
#include <I18n.h>
#include <RecordFile.h>

#include <algorithm>

#include "BookRelocation.h"
#include "BuildSliceBudget.h"
#include "CrossPointState.h"
#include "FinishedBookActivity.h"
#include "KOReaderDocumentId.h"
#include "ReaderBuildSlice.h"
#include "ReaderUtils.h"
#include "ReadingSessionTracker.h"
#include "SerialTestApi.h"
#include "activities/home/BookDetails.h"
#include "components/UITheme.h"
#include "util/LineBreakSearch.h"
#include "util/PluginReaderEvents.h"
#include "util/SerialCommandGrammar.h"

void LineReaderActivity::onEnter() {
  Activity::onEnter();

  // See ReaderUtils::InputDrainGuard — prevents wake-up power-button hold from leaking into
  // the first page-turn check as a page turn or chapter skip.
  inputDrainGuard.arm();

  if (!txt) {
    return;
  }

  // The scaled-glyph cache, sized for this text's font (see EpubReaderActivity::onEnter).
  renderer.ensureScaledGlyphCache(SETTINGS.getTxtReaderFontId());

  {
    RenderLock lock(*this);
    ReaderUtils::applyOrientation(renderer, SETTINGS.orientation);
  }

  txt->setupCacheDir();
  onReaderEnter();

  // The last-book state and the recent books: written once the first page is up (OpenBookkeeping).
  const std::string filePath = txt->getPath();
  const std::string fileName = filePath.substr(filePath.rfind('/') + 1);
  // A text book has no metadata of its own: it is listed under its .opf sidecar's title and author
  // when it has one (the web interface's Details dialog writes it), and its file name otherwise.
  BookDetails details;
  if (!BookDetailsLookup::cached(filePath, 0, details)) BookDetailsLookup::parse(filePath, 0, details);
  const std::string title = details.title.empty() ? fileName : details.title;
  const std::string series = !details.series.empty() && !details.seriesIndex.empty()
                                 ? details.series + " #" + details.seriesIndex
                                 : details.series;
  openBookkeeping.owe(filePath, title, details.author, series);

  // Start reading-stats session. Same filename-hash policy as EPUB, so the history is keyed by the
  // file name; BookRelocation carries it over when the file is renamed. A device test's book is no history
  // (SerialTestApi::isTestBook).
  plugin_events::reader::opened(filePath);
  if (!SerialTestApi::isTestBook(filePath)) {
    globalReadingSessionTracker().begin(KOReaderDocumentId::calculateFromFilename(filePath), title, details.author);
  }

  // The index, aimed at the saved position: the cache, or the build's first slice, so the first render has the page.
  {
    RenderLock lock(*this);
    prepareIndex(loadProgressTarget());
  }

  // Trigger first update
  requestUpdate();
}

void LineReaderActivity::onExit() {
  Activity::onExit();

  // The page last shown, if loop() has not written it yet. First: the save reports to the stats session and the
  // plugins, both closed below, and reads the document, released below.
  progressSave.flush([this](const int page) {
    if (txt) saveProgress(page);
  });

  // Same rule as EpubReaderActivity::onExit(), minus its anti-aliasing clause (these readers have
  // none): on a panel where EVERY push goes through a graded canvas (supportsGrayFrame -- the
  // T5S3), a B/W page leaves that canvas holding the page and the next screen's FAST diff runs
  // against it. The EPUB reader's comment records the device symptom: the last page and Home
  // superimposed, settling a refresh later. Until now only the EPUB reader armed this; the TXT and
  // MD readers only did so on their submenu-launch paths, never on exit.
  if (renderer.supportsGrayFrame()) {
    ReaderUtils::enforceExitFullRefresh(renderer);
  }

  // Glyph caches back before the stats flush, as EpubReaderActivity::onExit() does.
  renderer.releaseGlyphCaches();

  // Flush the stats session before tearing down the document — same pattern as
  // EpubReaderActivity::onExit().
  plugin_events::reader::closed();
  globalReadingSessionTracker().end();

  onReaderExit();

  // Reset orientation back to portrait for the rest of the UI
  renderer.setOrientation(GfxRenderer::Orientation::Portrait);

  // A build left mid-way is dropped, as EPUB drops a section's: nothing is written, and the next open builds again.
  indexBuild.reset();
  indexWait = IndexWait::None;
  pageOffsets.clear();
  // A reader left before its first page was up (Back during the open, a sleep) still lists the book.
  openBookkeeping.writeIfOwed();
  APP_STATE.readerActivityLoadCount = 0;
  APP_STATE.saveToFile();
  UITheme::getInstance().getMutableTheme().onBookWillClose(txt ? txt->getPath() : "", nullptr, nullptr, txt.get());
  txt.reset();
  // Last, as in EpubReaderActivity::onExit().
  BookRelocation::bookClosed();
}

void LineReaderActivity::loop() {
  // Ahead of input: a turn handled below moves currentPage, and the post is for the page render() showed.
  progressSave.service([this](const int page) {
    if (txt) saveProgress(page);
  });
  // Outside the lock, as the save above is not: the render task never waits for these writes.
  openBookkeeping.writeOnceShown();

  const bool drainActive = inputDrainGuard.shouldDrain(mappedInput);
  if (!drainActive && drainWasActive) {
    halTiltSensor.clearPendingEvents();
  }
  drainWasActive = drainActive;

  if (drainActive) {
    buttonEvents.drain();
    return;
  }

  ButtonEventManager::ButtonEvent ev;
  while (buttonEvents.consumeEvent(ev)) {
    if (ev.button == MappedInputManager::Button::Back) {
      if (ev.type == ButtonEventManager::PressType::Long) {
        ReaderUtils::enforceExitFullRefresh(renderer);
        onGoHome();
        return;
      }
      if (ev.type == ButtonEventManager::PressType::Short) {
        // Back during the ToC's wait cancels the wait, not the reading.
        if (indexWait == IndexWait::WholeIndex) {
          waitForIndex(IndexWait::None);
          requestUpdate();
          return;
        }
        ReaderUtils::enforceExitFullRefresh(renderer);
        finish();
        return;
      }
    }

    // Behind the Indexing popup only Back acts: the page under it is not the one the reader goes to.
    if (showsIndexPopup(indexWait)) continue;

    if (ev.button == MappedInputManager::Button::Confirm && ev.type == ButtonEventManager::PressType::Short) {
      if (onConfirmShortPress()) {
        return;
      }
      continue;
    }

    if ((ev.button == MappedInputManager::Button::PageBack || ev.button == MappedInputManager::Button::Left) &&
        ev.type == ButtonEventManager::PressType::Short) {
      goToPreviousPage();
      return;
    }

    if ((ev.button == MappedInputManager::Button::PageForward || ev.button == MappedInputManager::Button::Right) &&
        ev.type == ButtonEventManager::PressType::Short) {
      goToNextPage();
      return;
    }
  }

  // A centre-third tap, or the top-edge menu swipe, opens this reader's own overlay: the heading
  // list in MD, and nothing at all in plain TXT, which has none -- exactly what its Confirm
  // does, reached through the same call so the two cannot diverge. The EPUB reader answers the
  // same gesture with its reader menu; each reader offers the navigation it has.
  //
  // Kept next to the page-turn zones as it is there, and for the same reason: the zones do not
  // overlap (outer thirds vs centre), so the order is not load-bearing.
  if (!showsIndexPopup(indexWait) && ReaderUtils::isTouchMenuGesture(renderer, mappedInput) && onConfirmShortPress()) {
    return;
  }

  uint8_t heldOrientation = 0;
  if (ReaderUtils::takeAutoRotation(heldOrientation)) {
    applyOrientation(heldOrientation);
    return;
  }

  auto [prevTriggered, nextTriggered] = ReaderUtils::detectTiltPageTurn();
  // Touch page turns join tilt here rather than in the button event queue: both
  // are gesture sources the queue does not carry, and both must lose to an
  // explicit button press. Inert on non-touch boards and when the user has set
  // touchReaderControls to Off.
  const ReaderUtils::TouchPageTurn touchTurn = ReaderUtils::detectTouchPageTurn(renderer, mappedInput);
  prevTriggered = prevTriggered || touchTurn.prev;
  nextTriggered = nextTriggered || touchTurn.next;
  if (prevTriggered) {
    goToPreviousPage();
  } else if (nextTriggered) {
    goToNextPage();
  } else {
    // A pass with no input: one slice of the index, if one is building.
    serviceIndexBuild();
  }
}

void LineReaderActivity::applyOrientation(const uint8_t orientation) {
  if (SETTINGS.orientation == orientation) {
    return;
  }
  SETTINGS.orientation = orientation;
  SETTINGS.saveToFile();
  {
    // This runs on the loop task, while the render task reads the renderer's orientation
    // and pageOffsets on every pass. Rebuilding the index here, unlocked, cleared and
    // refilled the vector under a render that was indexing it. So the lock covers both: the
    // rebuild starts here, aimed at the text shown, and its first slice runs under this lock;
    // the slices after it run from loop() (serviceIndexBuild), each under the lock.
    RenderLock lock(*this);
    const LineReadTarget target = currentReadTarget();  // before the index it reads is cleared
    // A page a pass posted and loop() has not written belongs to the index about to go: written against it now. Read
    // against the new one it would name another page's text, or the book's start.
    progressSave.flush([this](const int page) {
      if (txt) saveProgress(page);
    });
    ReaderUtils::applyOrientation(renderer, SETTINGS.orientation);
    prepareIndex(target);
  }
  requestUpdate();
}

void LineReaderActivity::onButtonAction(const CrossPointSettings::BUTTON_ACTION action,
                                        const uint8_t pagesTurnedAhead) {
  using BA = CrossPointSettings::BUTTON_ACTION;
  // Behind the Indexing popup only leaving the book acts.
  if (showsIndexPopup(indexWait) && action != BA::BTN_EXIT_READER) return;
  switch (action) {
    // Routed through the same helpers the buttons use, so the end-of-book handoff to the
    // finished-book flow and the session bookkeeping happen for a gesture too.
    case BA::BTN_PAGE_FORWARD:
      goToNextPage();
      break;
    case BA::BTN_PAGE_BACK:
      goToPreviousPage();
      break;
    case BA::BTN_PAGE_FORWARD_10: {
      // max(0, ...) because totalPages is 0 for an empty file (the index build adds no page
      // for a zero-byte document), and the naive clamp to totalPages - 1 would land
      // currentPage on -1 and render off the end of pageOffsets. While the build runs,
      // totalPages is the pages laid out so far.
      const int target = std::min(currentPage + 10 - pagesTurnedAhead, std::max(0, totalPages - 1));
      if (target != currentPage) {
        currentPage = target;
        onPageChanged();
        globalReadingSessionTracker().onPageTurn();
        ReaderUtils::powerPanelForTurn();
        requestUpdate();
      }
      break;
    }
    case BA::BTN_PAGE_BACK_10: {
      const int target = std::max(currentPage - (10 - pagesTurnedAhead), 0);
      if (target != currentPage) {
        currentPage = target;
        onPageChanged();
        globalReadingSessionTracker().onPageTurn();
        ReaderUtils::powerPanelForTurn();
        requestUpdate();
      }
      break;
    }
    // Whatever overlay this reader has -- MD's heading list, TXT's starred pages -- under all three
    // names, so no binding is silently inert here. A reader with none simply ignores it.
    case BA::BTN_OPEN_TOC:
    case BA::BTN_READER_MENU:
    case BA::BTN_READER_BARS:
      onConfirmShortPress();
      break;
    case BA::BTN_EXIT_READER:
      ReaderUtils::enforceExitFullRefresh(renderer);
      finish();
      break;
    default:
      break;
  }
}

// Re-render the current page rather than let main.cpp re-flush it: with text anti-aliasing on, a
// raw flush sends only the B/W buffer, so the refresh meant to clean the page up would strip its
// gray planes until the next turn. The override replaces whatever the refresh cycle picks, so the
// requested mode also holds with the cycle set to Never.
bool LineReaderActivity::handleForcedRefresh(const HalDisplay::RefreshMode mode) {
  if (!txt) return false;  // render() would draw nothing and leave the override armed
  renderer.setNextDisplayRefreshMode(mode);
  requestUpdate();
  return true;
}

void LineReaderActivity::goToPreviousPage() {
  if (showsIndexPopup(indexWait)) return;
  if (indexWait == IndexWait::NextPage) waitForIndex(IndexWait::None);  // the turn owed to the build is taken back
  if (currentPage > 0) {
    currentPage--;
    onPageChanged();
    globalReadingSessionTracker().onPageTurn();
    ReaderUtils::powerPanelForTurn();
    requestUpdate();
  }
}

void LineReaderActivity::goToNextPage() {
  if (showsIndexPopup(indexWait)) return;
  switch (forwardTurn(currentPage, totalPages, indexStatus())) {
    case ForwardTurn::Turn:
      currentPage++;
      onPageChanged();
      globalReadingSessionTracker().onPageTurn();
      ReaderUtils::powerPanelForTurn();
      requestUpdate();
      break;
    case ForwardTurn::WaitNextPage:
      // The next slice lays out the next page (a slice lays out at least one), and serviceIndexBuild() turns to it
      // then, or opens the finished-book flow if it found the end.
      readTarget = LineReadTarget::atPage(static_cast<uint32_t>(currentPage + 1));
      waitForIndex(IndexWait::NextPage);
      break;
    case ForwardTurn::Finish:
      launchFinishedBookFlow();
      break;
    case ForwardTurn::Stay:
      // Not the end of the book: the build failed after this page (logged then). The finished-book flow would mark it
      // finished.
      LOG_INF(logTag, "No page after %d: the index stopped short of the book", currentPage + 1);
      break;
  }
}

LineIndexBuild::Status LineReaderActivity::indexStatus() const {
  if (indexBuild) return LineIndexBuild::Status::Building;
  return indexCutShort ? LineIndexBuild::Status::Failed : LineIndexBuild::Status::Complete;
}

void LineReaderActivity::clearPageIndex() {
  pageOffsets.clear();
  totalPages = 0;
}

void LineReaderActivity::prepareIndex(const LineReadTarget& target) {
  if (!txt) return;
  indexBuild.reset();
  clearPageIndex();
  indexWait = IndexWait::None;
  indexPopupShown = false;
  indexCutShort = false;
  indexCutShortTotal = 0;
  readTarget = target;
  computeViewportLayout();

  const unsigned long startMs = millis();
  if (loadPageIndexCache()) {
    currentPage = std::max(0, resolveReadTarget(target, pageOffsets, txt->getFileSize(), true));
    onIndexComplete();
    onPageChanged();
    LOG_INF(logTag, "index from cache: %d pages in %lu ms", totalPages, millis() - startMs);
    return;
  }

  // A cache rejected part-way (Markdown's headings are read after its pages) leaves what it read.
  clearPageIndex();
  indexBuild.emplace(txt->getFileSize());
  indexWait = IndexWait::Position;
  indexBuildStartMs = millis();
  // The first slice now: it lays out at least a page, so a first open's first render has page 1, without a popup.
  // Full clock, as for the slices after it (ReaderBuildSlice::run).
  HalPowerManager::Lock powerLock;
  runIndexSlice();
}

IndexWait LineReaderActivity::runIndexSlice() {
  if (!indexBuild) return IndexWait::None;
  // The layout needs glyph metrics only. A page drawn between slices leaves an SD-card font wired to that page's
  // bitmap cache, and the layout would then load nearly every other glyph from the card (lane C measured 7.4 s of a
  // 9.6 s build, EpubReaderActivity::stepBackgroundSectionBuild). Reset it on every slice, as lane C does; the next
  // page render rebuilds its cache in its own prewarm.
  renderer.clearFontAccumulation();
  const LineIndexBuild::Status status = indexBuild->step(*this, BG_BUILD_BUDGET_MS);
  switch (status) {
    case LineIndexBuild::Status::Building:
      break;
    case LineIndexBuild::Status::Complete:
      LOG_INF(logTag, "index built: %d pages, %u slices, %lu ms", totalPages,
              static_cast<unsigned>(indexBuild->steps()), millis() - indexBuildStartMs);
      break;
    case LineIndexBuild::Status::Failed:
      // A read error or a failed allocation (the reader logged which), or a page that did not move. The pages before
      // it serve this session; nothing is saved, so the next open builds again rather than reuse an index that stops
      // short of the book.
      LOG_ERR(logTag, "index build failed at byte %u of %u after %d pages: kept for this session, not saved",
              static_cast<unsigned>(indexBuild->cursor()), static_cast<unsigned>(txt->getFileSize()), totalPages);
      indexCutShortTotal = indexBuild->estimatedTotal(pageOffsets.size());
      indexCutShort = true;
      break;
  }
  if (status != LineIndexBuild::Status::Building) {
    onIndexComplete();
    if (savesIndexCache(status)) savePageIndexCache();
    indexBuild.reset();
  }

  if (indexWait == IndexWait::None) return IndexWait::None;
  // Once the build is reset, the index is all there is: complete.
  const bool whole = !indexBuild.has_value();
  const size_t cursor = whole ? txt->getFileSize() : indexBuild->cursor();
  const IndexWaitSettle settled = settleIndexWait(indexWait, resolveReadTarget(readTarget, pageOffsets, cursor, whole),
                                                  currentPage, readTarget.value, indexStatus());
  const bool wasWholeWait = indexWait == IndexWait::WholeIndex;
  indexWait = settled.wait;
  if (wasWholeWait && settled.wait == IndexWait::None) {
    // Over: the popup comes down, and the page shows again unless the ToC opens over it.
    indexPopupShown = false;
    if (!settled.whole) {
      LOG_ERR(logTag, "toc wait ended: the index stops short of the book, the toc stays shut");
      requestUpdate();
    }
  }
  if (settled.whole) return IndexWait::WholeIndex;
  if (settled.page >= 0) {
    currentPage = settled.page;
    indexPopupShown = false;
    onPageChanged();
    requestUpdate();
  }
  return settled.turn ? IndexWait::NextPage : IndexWait::None;
}

void LineReaderActivity::serviceIndexBuild() {
  if (!indexBuild) return;
  // Input first, a render pass, a refresh holding the card's bus: the slice waits for the next loop pass
  // (ReaderBuildSlice.h). A press holds it unless the reader waits on the build (indexSliceWork).
  ReaderBuildSlice::Request request;
  request.work = indexSliceWork(indexWait);
  request.press = pressInFlight();
  IndexWait ended = IndexWait::None;
  ReaderBuildSlice::run(renderer, request, [this, &ended] { ended = runIndexSlice(); });
  // Without the lock: the turn takes it itself, and the finished-book flow navigates.
  if (ended == IndexWait::NextPage) goToNextPage();
  if (ended == IndexWait::WholeIndex) onWholeIndexReady();
}

void LineReaderActivity::waitForIndex(const IndexWait wait) {
  RenderLock lock(*this);
  indexWait = wait;
  indexPopupShown = false;
}

bool LineReaderActivity::renderIndexWait() {
  if (!showsIndexPopup(indexWait)) return false;
  if (!indexPopupShown) {
    // Over the frame on screen, once per wait. Blocking: the slices run on the loop task, not behind this pass, and a
    // refresh left pending would hold them up (serviceIndexBuild). The open's HALF is kept for the page
    // (BookOpenRefreshHold).
    const ReaderUtils::BookOpenRefreshHold bookOpenRefresh(renderer);
    GUI.drawPopup(renderer, tr(STR_INDEXING), /*overlayDisplayedFrame=*/true, PopupShip::Blocking);
    indexPopupShown = true;
  }
  return true;
}

void LineReaderActivity::jumpToPage(const int page) {
  if (!indexBuild || page < static_cast<int>(pageOffsets.size())) {
    currentPage = std::clamp(page, 0, std::max(0, totalPages - 1));
    onPageChanged();
    requestUpdate();
    return;
  }
  {
    RenderLock lock(*this);
    readTarget = LineReadTarget::atPage(static_cast<uint32_t>(page));
    indexWait = IndexWait::Position;
    indexPopupShown = false;
  }
  requestUpdate();
}

int LineReaderActivity::shownPageCount() const {
  switch (indexStatus()) {
    case LineIndexBuild::Status::Building:
      return indexBuild->estimatedTotal(pageOffsets.size());
    case LineIndexBuild::Status::Failed:
      return indexCutShortTotal;
    case LineIndexBuild::Status::Complete:
      return totalPages;
  }
  return totalPages;
}

LineReadTarget LineReaderActivity::currentReadTarget() const {
  if (indexWait == IndexWait::Position) return readTarget;
  if (currentPage >= 0 && currentPage < static_cast<int>(pageOffsets.size())) {
    return LineReadTarget::atOffset(static_cast<uint32_t>(pageOffsets[currentPage]));
  }
  return LineReadTarget::atOffset(0);
}

InputFirst::Press LineReaderActivity::pressInFlight() const {
  return ReaderBuildSlice::pressInFlight(buttonEvents, isUpdateSuperseded());
}

bool LineReaderActivity::skipLoopDelay() {
  // No slice runs while a render pass holds the lock, nor while a press holds them back (InputFirst): the loop would
  // only spin, and where the loop and render tasks share a core that spin slows the render (see EpubReaderActivity).
  return indexBuild && ReaderBuildSlice::sliceWouldRun(indexSliceWork(indexWait), pressInFlight());
}

bool LineReaderActivity::preventAutoSleep() { return indexBuild.has_value(); }

void LineReaderActivity::launchFinishedBookFlow() {
  progressSave.discard();
  saveProgress(currentPage);
  BookFinished::launchFinishedBookFlow(*this, renderer, mappedInput, txt ? txt->getPath() : std::string(),
                                       std::string(), std::string());
}

LineReaderActivity::TextLayout LineReaderActivity::computeTextLayout(const GfxRenderer& renderer, const int fontId) {
  TextLayout layout;
  renderer.getOrientedViewableTRBL(&layout.marginTop, &layout.marginRight, &layout.marginBottom, &layout.marginLeft);
  ReaderUtils::addReaderMargins(layout.marginTop, layout.marginRight, layout.marginBottom, layout.marginLeft,
                                UITheme::getStatusBarTopHeight(), UITheme::getStatusBarBottomHeight());
  layout.viewportWidth = renderer.getScreenWidth() - layout.marginLeft - layout.marginRight;
  layout.viewportHeight = renderer.getScreenHeight() - layout.marginTop - layout.marginBottom;
  layout.linesPerPage = std::max(1, layout.viewportHeight / renderer.getLineHeight(fontId));
  return layout;
}

void LineReaderActivity::computeViewportLayout() {
  // Store current settings for index-cache validation
  cachedFontId = SETTINGS.getTxtReaderFontId();
  cachedSideMargin = SETTINGS.screenMarginHorizontal;
  cachedParagraphAlignment = SETTINGS.paragraphAlignment;

  const TextLayout layout = computeTextLayout(renderer, cachedFontId);
  cachedOrientedMarginTop = layout.marginTop;
  cachedOrientedMarginRight = layout.marginRight;
  cachedOrientedMarginBottom = layout.marginBottom;
  cachedOrientedMarginLeft = layout.marginLeft;
  viewportWidth = layout.viewportWidth;
  linesPerPage = layout.linesPerPage;

  LOG_DBG(logTag, "Viewport: %dx%d, lines per page: %d", viewportWidth, layout.viewportHeight, linesPerPage);
}

void LineReaderActivity::noteStatusBarRendered() const {
  lastStatusBarPage = currentPage + 1;
  lastStatusBarBattery = SETTINGS.statusBarBattery ? static_cast<int>(powerManager.getBatteryPercentage()) : -1;
  if (SETTINGS.useClock && SETTINGS.statusBarClock && HalClock::isSynced()) {
    const time_t now = HalClock::now();
    lastStatusBarClockMinute = now > 0 ? static_cast<int>(now / 60) : -1;
  } else {
    lastStatusBarClockMinute = -1;
  }
}

bool LineReaderActivity::shouldSkipPeriodicUpdate() const {
  if (lastStatusBarPage < 0) return false;
  if (currentPage + 1 != lastStatusBarPage) return false;
  if (SETTINGS.statusBarBattery) {
    if (static_cast<int>(powerManager.getBatteryPercentage()) != lastStatusBarBattery) return false;
  }
  if (SETTINGS.useClock && SETTINGS.statusBarClock && HalClock::isSynced()) {
    const time_t now = HalClock::now();
    const int minute = now > 0 ? static_cast<int>(now / 60) : -1;
    if (minute != lastStatusBarClockMinute) return false;
  }
  return true;
}

void LineReaderActivity::saveProgress(const int page) const {
  // The record names the text shown by its byte offset. Without one (a page the index does not hold), or while the
  // reader waits for its position, it would replace the saved place with another: the book's start, or a page the
  // reader is not on.
  if (!replacesSavedProgress(indexWait, page, pageOffsets.size())) {
    LOG_DBG(logTag, "Progress kept: page %d, %zu pages laid out, %s", page, pageOffsets.size(),
            showsIndexPopup(indexWait) ? "waiting for the position" : "not laid out");
    return;
  }
  const size_t offset = pageOffsets[page];
  // Until the index is complete, the percent and the plugins' figures are of the estimated total, and never 100.
  const int pageCount = shownPageCount();
  const LineIndexBuild::Status index = indexStatus();
  const uint8_t percent =
      static_cast<uint8_t>(recordedPercent(ReaderUtils::pageProgressPercentByte(page, pageCount), index));
  uint8_t data[7];
  data[0] = page & 0xFF;
  data[1] = (page >> 8) & 0xFF;
  data[2] = offset & 0xFF;
  data[3] = (offset >> 8) & 0xFF;
  data[4] = (offset >> 16) & 0xFF;
  data[5] = (offset >> 24) & 0xFF;
  data[6] = percent;
  if (RecordFile::write(logTag, txt->getCachePath() + "/progress.bin", data, sizeof(data))) {
    globalReadingSessionTracker().updateProgress(percent);
    if (pageCount > 0) {
      plugin_events::reader::shown(static_cast<uint32_t>(page), page * 10000 / pageCount,
                                   recordedPercent((page + 1) * 100 / pageCount, index));
    }
  }
}

LineReadTarget LineReaderActivity::loadProgressTarget() const {
  FsFile f;
  if (!Storage.openFileForRead(logTag, txt->getCachePath() + "/progress.bin", f)) return LineReadTarget::atOffset(0);
  uint8_t data[7] = {0};
  const int n = f.read(data, sizeof(data));
  f.close();
  const LineReadTarget target =
      LineReadTarget::fromProgress(data, n > 0 ? static_cast<size_t>(n) : 0, txt->getFileSize());
  LOG_DBG(logTag, "Loaded progress: %s %u", target.kind == LineReadTarget::Kind::Offset ? "offset" : "page",
          static_cast<unsigned>(target.value));
  return target;
}

ScreenshotInfo LineReaderActivity::screenshotInfo() const {
  ScreenshotInfo info;
  if (!txt) return info;
  info.title = txt->getTitle();  // the file's name without its extension
  info.page = currentPage + 1;
  info.percent = recordedPercent(ReaderUtils::pageProgressPercentByte(currentPage, shownPageCount()), indexStatus());
  return info;
}

void LineReaderActivity::appendDebugState(std::string& out) const {
  using SerialCommandGrammar::appendField;
  appendField(out, "book", txt ? txt->getPath() : std::string("none"));
  char number[24];
  snprintf(number, sizeof(number), "%d/%d%s", currentPage + 1, shownPageCount(),
           pageCountIsEstimate(indexStatus()) ? "~" : "");
  appendField(out, "page", number);
}

namespace {

constexpr size_t SLEEP_CHUNK_BYTES = 8 * 1024;

// Parses and word-wraps lines from a file chunk into outLines.
// Returns the number of bytes consumed from the start of buffer.
size_t parseAndWrapLines(const uint8_t* buffer, size_t chunkSize, size_t fileOffset, size_t fileSize, int linesPerPage,
                         GfxRenderer& renderer, int fontId, int vw, std::vector<std::string>& outLines) {
  size_t pos = 0;
  while (pos < chunkSize && static_cast<int>(outLines.size()) < linesPerPage) {
    size_t lineEnd = pos;
    while (lineEnd < chunkSize && buffer[lineEnd] != '\n') lineEnd++;
    bool lineComplete = (lineEnd < chunkSize) || (fileOffset + lineEnd >= fileSize);
    if (!lineComplete && !outLines.empty()) break;

    size_t lineContentLen = lineEnd - pos;
    bool hasCR = (lineContentLen > 0 && buffer[pos + lineContentLen - 1] == '\r');
    size_t displayLen = hasCR ? lineContentLen - 1 : lineContentLen;
    std::string line(reinterpret_cast<const char*>(buffer + pos), displayLen);
    size_t lineBytePos = 0;

    if (!line.empty()) {
      renderer.ensureFontReady(fontId, line.c_str());
    }

    std::string prefix;  // the measured prefix, NUL-terminated for getTextWidth()
    while (!line.empty() && static_cast<int>(outLines.size()) < linesPerPage) {
      size_t breakPos = LineBreakSearch::lineEnd(line, 0, [&](const size_t n) {
        if (n == line.size()) return renderer.getTextWidth(fontId, line.c_str()) <= vw;
        prefix.assign(line, 0, n);
        return renderer.getTextWidth(fontId, prefix.c_str()) <= vw;
      });
      if (breakPos == line.length()) {
        outLines.push_back(line);
        lineBytePos = displayLen;
        line.clear();
        break;
      }
      if (breakPos == 0) {
        breakPos = 1;
        while (breakPos < line.length() && (line[breakPos] & 0xC0) == 0x80) breakPos++;
      }
      outLines.push_back(line.substr(0, breakPos));
      size_t skipChars = breakPos;
      if (breakPos < line.length() && line[breakPos] == ' ') skipChars++;
      lineBytePos += skipChars;
      line = line.substr(skipChars);
    }

    if (line.empty()) {
      pos = lineEnd + 1;
    } else {
      pos = pos + lineBytePos;
      break;
    }
  }
  if (pos == 0 && !outLines.empty()) {
    pos = 1;
  }
  return pos;
}

}  // namespace

bool LineReaderActivity::drawCurrentPageToBuffer(const std::string& filePath, GfxRenderer& renderer) {
  Txt txt(filePath, "/.crosspoint");
  if (!txt.load()) {
    LOG_DBG("SLP", "Text: failed to load %s", filePath.c_str());
    return false;
  }

  // Apply the reader orientation so margins match what the reader would produce
  ReaderUtils::applyOrientation(renderer, SETTINGS.orientation);

  // Compute layout values that match what computeViewportLayout() produces
  const int fontId = SETTINGS.getTxtReaderFontId();
  const uint8_t paragraphAlignment = SETTINGS.paragraphAlignment;

  const TextLayout layout = computeTextLayout(renderer, fontId);
  const int vw = layout.viewportWidth;
  const int lineHeight = renderer.getLineHeight(fontId);
  const int linesPerPage = layout.linesPerPage;

  // Where the page starts in the file: page(2) + offset(4) of the saved record. Without one, the start of the file,
  // which is always preferable to a blank screen.
  size_t savedOffset = 0;
  {
    FsFile progFile;
    if (Storage.openFileForRead("SLP", txt.getCachePath() + "/progress.bin", progFile)) {
      uint8_t data[6] = {0};
      const int n = progFile.read(data, 6);
      progFile.close();
      if (n >= 6) {
        const uint32_t off =
            (uint32_t)data[2] | ((uint32_t)data[3] << 8) | ((uint32_t)data[4] << 16) | ((uint32_t)data[5] << 24);
        if (off < txt.getFileSize()) savedOffset = off;
      }
    }
  }

  // Load the page lines from file
  std::vector<std::string> pageLines;
  const size_t fileSize = txt.getFileSize();
  size_t offset = savedOffset;
  if (offset >= fileSize) {
    LOG_DBG("SLP", "Text: page offset out of bounds");
    return false;
  }

  size_t chunkSize = std::min(SLEEP_CHUNK_BYTES, fileSize - offset);
  auto* buffer = static_cast<uint8_t*>(malloc(chunkSize + 1));
  if (!buffer) return false;

  if (!txt.readContent(buffer, offset, chunkSize)) {
    free(buffer);
    return false;
  }
  buffer[chunkSize] = '\0';

  parseAndWrapLines(buffer, chunkSize, offset, fileSize, linesPerPage, renderer, fontId, vw, pageLines);
  free(buffer);

  if (pageLines.empty()) return false;

  // Render lines to frame buffer (no displayBuffer call)
  renderer.clearScreen();
  int y = layout.marginTop;
  for (const auto& line : pageLines) {
    if (!line.empty()) {
      int x = layout.marginLeft;
      switch (paragraphAlignment) {
        case CrossPointSettings::CENTER_ALIGN:
          x = layout.marginLeft + (vw - renderer.getTextWidth(fontId, line.c_str())) / 2;
          break;
        case CrossPointSettings::RIGHT_ALIGN:
          x = layout.marginLeft + vw - renderer.getTextWidth(fontId, line.c_str());
          break;
        default:
          break;
      }
      renderer.drawText(fontId, x, y, line.c_str());
    }
    y += lineHeight;
  }
  return true;
}
