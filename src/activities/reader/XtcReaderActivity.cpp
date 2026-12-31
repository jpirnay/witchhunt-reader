/**
 * XtcReaderActivity.cpp
 *
 * XTC ebook reader activity implementation
 * Displays pre-rendered XTC pages on e-ink display
 */

#include "XtcReaderActivity.h"

#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>
#include <RecordFile.h>

#include <algorithm>
#include <cstdlib>
#include <utility>

#include "BookRelocation.h"
#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "FinishedBookActivity.h"
#include "GrayAreaFinder.h"
#include "KOReaderDocumentId.h"
#include "MappedInputManager.h"
#include "ReaderUtils.h"
#include "ReadingSessionTracker.h"
#include "SerialTestApi.h"
#include "XtcReaderChapterSelectionActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "util/PluginReaderEvents.h"

void XtcReaderActivity::onEnter() {
  Activity::onEnter();

  // See ReaderUtils::InputDrainGuard — prevents wake-up power-button hold from leaking into
  // the first page-turn check as a page turn or chapter skip.
  inputDrainGuard.arm();

  if (!xtc) {
    return;
  }

  xtc->setupCacheDir();

  // Load saved progress
  loadProgress();

  // The last-book state and the recent books: written once the first page is up (OpenBookkeeping).
  openBookkeeping.owe(xtc->getPath(), xtc->getTitle(), xtc->getAuthor(), "");

  // Start the reading-stats session. XTC has real title/author from the
  // file header. A device test's book is no history
  // (SerialTestApi::isTestBook).
  plugin_events::reader::opened(xtc->getPath());
  if (!SerialTestApi::isTestBook(xtc->getPath())) {
    globalReadingSessionTracker().begin(KOReaderDocumentId::calculateFromFilename(xtc->getPath()), xtc->getTitle(),
                                        xtc->getAuthor());
  }

  // Trigger first update
  requestUpdate();
}

void XtcReaderActivity::onExit() {
  Activity::onExit();

  // The page last shown, if loop() has not written it yet. First: the save reports to the stats session and the
  // plugins, both closed below, and reads the book, released below.
  progressSave.flush([this](const uint32_t page) {
    if (xtc) saveProgress(page);
  });

  // Same rule as EpubReaderActivity::onExit(). A 2-bit XTC page goes out through the grayscale
  // plane pass (renderPage, bitDepth == 2), which leaves grey on the glass that the controller's
  // B/W baseline does not describe; and on a graded-canvas panel (supportsGrayFrame -- the T5S3)
  // even a 1-bit page leaves the canvas holding it. Either way the next screen's FAST diff runs
  // against a frame that is not what is on the panel. The EPUB reader's comment records the
  // device symptom. Until now this reader armed the refresh only on its submenu-launch paths,
  // never on exit. Before xtc.reset() below, which this reads.
  if ((xtc && xtc->getBitDepth() == 2) || renderer.supportsGrayFrame()) {
    ReaderUtils::enforceExitFullRefresh(renderer);
  }

  // Flush stats session before tearing down the XTC reader.
  plugin_events::reader::closed();
  globalReadingSessionTracker().end();

  // A reader left before its first page was up (Back during the open, a sleep) still lists the book.
  openBookkeeping.writeIfOwed();
  APP_STATE.readerActivityLoadCount = 0;
  APP_STATE.saveToFile();

  UITheme::getInstance().getMutableTheme().onBookWillClose(xtc ? xtc->getPath() : "", nullptr, xtc.get(), nullptr);
  xtc.reset();
  // Last, as in EpubReaderActivity::onExit().
  BookRelocation::bookClosed();
}

bool XtcReaderActivity::openChapterSelection() {
  if (!xtc) return false;
  {
    RenderLock lock(*this);  // render() reads the same file
    if (xtc->chapterCount() == 0) return false;
  }
  ReaderUtils::enforceExitFullRefresh(renderer);
  startActivityForResult(std::make_unique<XtcReaderChapterSelectionActivity>(renderer, mappedInput, xtc, currentPage),
                         [this](const ActivityResult& result) {
                           if (!result.isCancelled) {
                             currentPage = std::get<PageResult>(result.data).page;
                             unreadPlace_.settle();
                           }
                         });
  return true;
}

void XtcReaderActivity::loop() {
  // Ahead of input: a turn handled below moves currentPage, and the post is for the page render() showed.
  progressSave.service([this](const uint32_t page) {
    if (xtc) saveProgress(page);
  });
  // Outside the lock, as the save above is not: the render task never waits for these writes.
  openBookkeeping.writeOnceShown();

  if (inputDrainGuard.shouldDrain(mappedInput)) {
    buttonEvents.drain();
    return;
  }

  bool buttonPrevTurn = false;
  bool buttonNextTurn = false;
  using BA = CrossPointSettings::BUTTON_ACTION;

  ButtonEventManager::ButtonEvent ev;
  while (buttonEvents.consumeEvent(ev)) {
    if (ev.button == MappedInputManager::Button::Confirm && ev.type == ButtonEventManager::PressType::Short) {
      if (openChapterSelection()) return;
    }

    if (ev.button == MappedInputManager::Button::Back) {
      if (ev.type == ButtonEventManager::PressType::Long) {
        ReaderUtils::enforceExitFullRefresh(renderer);
        onGoHome();
        return;
      }
      if (ev.type == ButtonEventManager::PressType::Short) {
        ReaderUtils::enforceExitFullRefresh(renderer);
        finish();
        return;
      }
    }

    // Built-in default for a long-press on a page-turn button is chapter skip.
    // onButtonAction() no-ops when the XTC has no chapters. The FSM emits no Short for a
    // press that already produced a Long, so the release cannot also turn the page.
    // (Mirrors EpubReaderActivity; non-default long actions are dispatched by main.cpp.)
    if (ev.type == ButtonEventManager::PressType::Long) {
      const bool prevChapter =
          (ev.button == MappedInputManager::Button::PageBack && SETTINGS.btnLongPageBack == BA::BTN_DEFAULT) ||
          (ev.button == MappedInputManager::Button::Left && SETTINGS.btnLongLeft == BA::BTN_DEFAULT);
      const bool nextChapter =
          (ev.button == MappedInputManager::Button::PageForward && SETTINGS.btnLongPageForward == BA::BTN_DEFAULT) ||
          (ev.button == MappedInputManager::Button::Right && SETTINGS.btnLongRight == BA::BTN_DEFAULT);
      if (prevChapter || nextChapter) {
        onButtonAction(nextChapter ? BA::BTN_NEXT_SECTION : BA::BTN_PREV_SECTION, 0);
        return;
      }
    }

    // Page turns for all four navigation buttons come from the event queue, one a pass (see
    // EpubReaderActivity::loop for why). A non-default short action never arrives here —
    // main.cpp dispatches it globally — but the setting is re-checked so a future caller
    // that pushes events directly cannot turn a remapped button into a page turn.
    if (ev.type == ButtonEventManager::PressType::Short) {
      if ((ev.button == MappedInputManager::Button::PageBack && SETTINGS.btnShortPageBack == BA::BTN_DEFAULT) ||
          (ev.button == MappedInputManager::Button::Left && SETTINGS.btnShortLeft == BA::BTN_DEFAULT)) {
        buttonPrevTurn = true;
        break;
      }
      if ((ev.button == MappedInputManager::Button::PageForward && SETTINGS.btnShortPageForward == BA::BTN_DEFAULT) ||
          (ev.button == MappedInputManager::Button::Right && SETTINGS.btnShortRight == BA::BTN_DEFAULT)) {
        buttonNextTurn = true;
        break;
      }
    }
  }

  // A centre-third tap, or the top-edge menu swipe, opens the chapter list -- this reader's
  // whole overlay, and what its Confirm already does. The EPUB reader answers the same gesture
  // with its reader menu; each reader offers the navigation it has, so the gesture means
  // "show me where I am in the book" wherever it is made.
  //
  // Kept next to the page-turn zones as it is there, and for the same reason: the zones do not
  // overlap (outer thirds vs centre), so the order is not load-bearing.
  if (ReaderUtils::isTouchMenuGesture(renderer, mappedInput) && openChapterSelection()) return;

  auto [prevTriggered, nextTriggered] = ReaderUtils::detectTiltPageTurn();
  // Touch page turns join tilt here rather than in the button event queue: both
  // are gesture sources the queue does not carry, and both must lose to an
  // explicit button press. Inert on non-touch boards and when the user has set
  // touchReaderControls to Off.
  const ReaderUtils::TouchPageTurn touchTurn = ReaderUtils::detectTouchPageTurn(renderer, mappedInput);
  prevTriggered = prevTriggered || touchTurn.prev;
  nextTriggered = nextTriggered || touchTurn.next;
  if (!prevTriggered && !nextTriggered) {
    if (!buttonPrevTurn && !buttonNextTurn) {
      return;
    }
    prevTriggered = buttonPrevTurn;
    nextTriggered = buttonNextTurn;
  }

  if (!prevTriggered && !nextTriggered) {
    return;
  }

  turnPage(!prevTriggered);
}

void XtcReaderActivity::turnPage(const bool forward) {
  if (currentPage >= xtc->getPageCount()) {
    if (forward) {
      progressSave.discard();
      saveProgress(currentPage);
      BookFinished::launchFinishedBookFlow(*this, renderer, mappedInput, xtc->getPath(), std::string(), std::string(),
                                           xtc->getAuthor());
    } else {
      currentPage = xtc->getPageCount() - 1;
      requestUpdate();
    }
    return;
  }

  if (forward) {
    currentPage++;
  } else if (currentPage > 0) {
    currentPage--;
  } else {
    return;
  }
  globalReadingSessionTracker().onPageTurn();
  ReaderUtils::powerPanelForTurn();
  requestUpdate();
}

void XtcReaderActivity::render(RenderLock&&) {
  if (!xtc) {
    return;
  }

  // Bounds check
  if (currentPage >= xtc->getPageCount()) {
    // Show end of book screen
    renderer.clearScreen();
    renderer.drawCenteredText(UI_12_FONT_ID, ReaderUtils::messageY(renderer), tr(STR_END_OF_BOOK), true,
                              EpdFontFamily::BOLD);
    renderer.displayBuffer();
    return;
  }

  renderPage();
  // Written by loop(), off this pass and its lock (DeferredProgressSave).
  progressSave.post(currentPage);
  openBookkeeping.notePageShown();
}

void XtcReaderActivity::renderPage() {
  const ReaderUtils::ReaderRefreshScope readerRefresh;
  const uint16_t pageWidth = xtc->getPageWidth();
  const uint16_t pageHeight = xtc->getPageHeight();
  const uint8_t bitDepth = xtc->getBitDepth();

  // Stream the page row-major instead of allocating the whole page in heap. A
  // full XTH page (e.g. 96000 bytes) does not fit the fragmented ESP32-C3 heap
  // and previously failed to render; the stream keeps the working set to a few
  // small bounded buffers (XTH is transposed once to a row-major temp file).
  xtc::XtcPageRowStream pageStream;
  if (!xtc->openPageRowStream(pageStream, currentPage)) {
    LOG_ERR("XTR", "Failed to open page stream for page %lu", currentPage);
    renderer.clearScreen();
    renderer.drawCenteredText(UI_12_FONT_ID, ReaderUtils::messageY(renderer), tr(STR_MEMORY_ERROR), true,
                              EpdFontFamily::BOLD);
    renderer.displayBuffer();
    return;
  }

  // Clear screen first
  renderer.clearScreen();

  // XTC/XTCH pages are pre-rendered for the device. Ignore logical reader
  // orientation and map file pixels directly to the physical panel, cropping
  // if the encoded page is larger than this device (X4: 480x800, X3: 528x792).
  const uint16_t maxSrcX = std::min(pageWidth, renderer.getDisplayHeight());
  const uint16_t maxSrcY = std::min(pageHeight, renderer.getDisplayWidth());
  const size_t rowBytes = (static_cast<size_t>(pageWidth) + 7) / 8;
  uint8_t* row = static_cast<uint8_t*>(malloc(rowBytes));  // freed before return
  if (!row) {
    LOG_ERR("XTR", "Failed to allocate XTC row buffer (%u bytes)", static_cast<unsigned int>(rowBytes));
    renderer.clearScreen();
    renderer.drawCenteredText(UI_12_FONT_ID, ReaderUtils::messageY(renderer), tr(STR_MEMORY_ERROR), true,
                              EpdFontFamily::BOLD);
    renderer.displayBuffer();
    return;
  }

  if (bitDepth == 2) {
    // XTH 2-bit mode (grayscale: 0=White, 1=Dark Grey, 2=Light Grey, 3=Black).
    // The stream splits the page into a cheap 1-bit ink plane (BW passes) and a
    // 2-bit gray plane (LSB/MSB passes), so the two identical BW passes only
    // touch the small plane. Right-to-left column order and bit-plane decoding
    // are handled inside the stream.
    //
    // On a single-push panel (supportsGrayFrame() -- e.g. LilyGo T5S3), stage
    // the LSB and MSB masks first, then draw the 1-bit BW carrier and push base
    // + grays together in ONE waveform with no intermediate B/W flash.
    if (renderer.supportsGrayFrame() && !renderer.isOutputInverted()) {
      const OverlayFullToneScope fullTone(true);
      GrayAreaFinder grayAreas;
      const auto stageMask = [&](const GfxRenderer::RenderMode mode, const xtc::XtcPageRowStream::GrayMask mask) {
        renderer.clearScreen(0x00);
        renderer.setRenderMode(mode);
        for (uint16_t y = 0; y < maxSrcY; y++) {
          if (!pageStream.readGrayMaskRow(y, mask, row, rowBytes, maxSrcX)) {
            return false;
          }
          if (mask == xtc::XtcPageRowStream::GrayMask::LightOrDark) grayAreas.addRow(row, maxSrcX);
          renderer.writePhysicalPortraitPackedRow(y, row, maxSrcX);
        }
        return true;
      };
      bool planesOk = false;
      if (stageMask(GfxRenderer::GRAYSCALE_LSB, xtc::XtcPageRowStream::GrayMask::DarkOnly)) {
        renderer.copyGrayscaleLsbBuffers();
        if (stageMask(GfxRenderer::GRAYSCALE_MSB, xtc::XtcPageRowStream::GrayMask::LightOrDark)) {
          renderer.copyGrayscaleMsbBuffers();
          planesOk = true;
        }
      }
      renderer.setRenderMode(GfxRenderer::BW);
      renderer.clearScreen();
      for (uint16_t y = 0; y < maxSrcY; y++) {
        bool invertBits = false;
        if (!pageStream.readBwRow(y, row, rowBytes, &invertBits)) {
          free(row);
          return;
        }
        renderer.writePhysicalPortraitPackedRow(y, row, maxSrcX, invertBits);
      }
      free(row);
      // The gray areas of the page before leave a trace that a FAST does not drive away.
      if (std::exchange(grayAreasOnScreen_, false)) pagesUntilFullRefresh = std::min(pagesUntilFullRefresh, 1);
      HalDisplay::RefreshMode mode = ReaderUtils::nextRefreshCycleMode(pagesUntilFullRefresh);
      if (!planesOk) {
        LOG_ERR("XTR", "Page %lu: a gray row could not be read; shown without its gray", currentPage + 1);
        renderer.displayBuffer(mode);
        return;
      }
      mode = ReaderUtils::pictureRefreshMode(renderer, mode, grayAreas.found(), pagesUntilFullRefresh);
      grayAreasOnScreen_ = mode == HalDisplay::FULL_REFRESH;
      renderer.displayGrayscaleFrame(mode);
      LOG_DBG("XTR", "Rendered page %lu/%lu (2-bit single-push grayscale)", currentPage + 1, xtc->getPageCount());
      return;
    }

    // Pass 1: BW buffer - draw all ink (non-white) pixels as black.
    for (uint16_t y = 0; y < maxSrcY; y++) {
      bool invertBits = false;
      if (!pageStream.readBwRow(y, row, rowBytes, &invertBits)) {
        free(row);
        return;
      }
      renderer.writePhysicalPortraitPackedRow(y, row, maxSrcX, invertBits);
    }

    // Display BW with conditional refresh based on pagesUntilFullRefresh
    ReaderUtils::displayWithRefreshCycle(renderer, pagesUntilFullRefresh);

    // Inverted output (Dark Mode) keeps no gray planes: the page stays as the B/W pass drew it.
    if (renderer.isOutputInverted()) {
      free(row);
      return;
    }

    // Passes 2 and 3 through the readers' shared plane sequence: LSB marks DARK gray only (XTH value 1), MSB LIGHT
    // and DARK gray (value 1 or 2); in the LUT a 0 bit applies the gray, a 1 bit leaves the pixel. A row the stream
    // cannot read aborts the pass before its plane reaches the controller, and the abort, like the completed pass,
    // restores the write buffer and the driver's baseline from the BW page on screen. Hand-rolled, a failed row
    // returned with the LSB plane uploaded and a plane in the write buffer, and the next FAST diffed against it.
    bool rowFailed = false;
    const OverlayFullToneScope fullTone(true);
    const auto gt = renderer.renderGrayscalePlanesSequential(
        [&](const GfxRenderer::RenderMode mode) {
          const auto mask = mode == GfxRenderer::GRAYSCALE_LSB ? xtc::XtcPageRowStream::GrayMask::DarkOnly
                                                               : xtc::XtcPageRowStream::GrayMask::LightOrDark;
          for (uint16_t y = 0; y < maxSrcY; y++) {
            if (!pageStream.readGrayMaskRow(y, mask, row, rowBytes, maxSrcX)) {
              rowFailed = true;
              return;
            }
            renderer.writePhysicalPortraitPackedRow(y, row, maxSrcX);
          }
        },
        [&] { return rowFailed; });
    free(row);
    if (gt.aborted) {
      LOG_ERR("XTR", "Page %lu: a gray row could not be read; shown without its gray", currentPage + 1);
      return;
    }
    LOG_DBG("XTR", "Rendered page %lu/%lu (2-bit grayscale)", currentPage + 1, xtc->getPageCount());
    return;
  } else {
    // 1-bit mode: ink (non-white) pixels drawn black.
    for (uint16_t y = 0; y < maxSrcY; y++) {
      bool invertBits = false;
      if (!pageStream.readBwRow(y, row, rowBytes, &invertBits)) {
        free(row);
        return;
      }
      renderer.writePhysicalPortraitPackedRow(y, row, maxSrcX, invertBits);
    }
  }
  // White pixels are already cleared by clearScreen()

  // XTC pages already have status bar pre-rendered, no need to add our own

  // Display with appropriate refresh
  ReaderUtils::displayWithRefreshCycle(renderer, pagesUntilFullRefresh);

  free(row);
  LOG_DBG("XTR", "Rendered page %lu/%lu (%u-bit)", currentPage + 1, xtc->getPageCount(), bitDepth);
}

ScreenshotInfo XtcReaderActivity::screenshotInfo() const {
  ScreenshotInfo info;
  if (!xtc) return info;
  info.title = xtc->getTitle();
  const uint32_t pageCount = xtc->getPageCount();
  if (pageCount > 0) {
    // currentPage == pageCount is the end-of-book screen: name the last page.
    const uint32_t page = currentPage < pageCount ? currentPage : pageCount - 1;
    info.page = static_cast<int>(page) + 1;
    info.percent = xtc->calculateProgress(page);
  }
  return info;
}

void XtcReaderActivity::saveProgress(const uint32_t page) {
  uint8_t old[RECORD_PAGE_BYTES];
  size_t oldSize = 0;
  switch (unreadPlace_.beforeSave("XTR", xtc->getCachePath() + "/progress.bin", old, sizeof(old), oldSize)) {
    case UnreadPlace::Save::Write:
    case UnreadPlace::Save::Lost:
      break;
    case UnreadPlace::Save::PutOff:
      return;
    case UnreadPlace::Save::GoBack:
      if (const auto saved = pageInRecord(old, oldSize)) {
        currentPage = *saved;
        requestUpdate();
        return;
      }
      break;
  }
  const uint8_t percent =
      ReaderUtils::pageProgressPercentByte(static_cast<int>(page), static_cast<int>(xtc->getPageCount()));
  uint8_t data[5];
  data[0] = page & 0xFF;
  data[1] = (page >> 8) & 0xFF;
  data[2] = (page >> 16) & 0xFF;
  data[3] = (page >> 24) & 0xFF;
  data[4] = percent;
  if (RecordFile::write("XTR", xtc->getCachePath() + "/progress.bin", data, sizeof(data))) {
    globalReadingSessionTracker().updateProgress(percent);
    if (const uint32_t pages = xtc->getPageCount(); pages > 0 && page < pages) {
      plugin_events::reader::shown(page, static_cast<int>(static_cast<uint64_t>(page) * 10000 / pages),
                                   static_cast<int>(static_cast<uint64_t>(page + 1) * 100 / pages));
    }
  }
}

// The page a progress.bin names, none for a torn one or a page the book does not have.
std::optional<uint32_t> XtcReaderActivity::pageInRecord(const uint8_t* data, const size_t size) const {
  if (size < RECORD_PAGE_BYTES) return std::nullopt;
  const uint32_t page = static_cast<uint32_t>(data[0]) | (static_cast<uint32_t>(data[1]) << 8) |
                        (static_cast<uint32_t>(data[2]) << 16) | (static_cast<uint32_t>(data[3]) << 24);
  if (page >= xtc->getPageCount()) return std::nullopt;
  return page;
}

void XtcReaderActivity::loadProgress() {
  uint8_t data[RECORD_PAGE_BYTES];
  size_t size = 0;
  switch (RecordFile::read("XTR", xtc->getCachePath() + "/progress.bin", data, sizeof(data), size)) {
    case RecordFile::Read::Whole:
      if (const auto page = pageInRecord(data, size)) {
        currentPage = *page;
        LOG_DBG("XTR", "Loaded progress: page %lu", static_cast<unsigned long>(currentPage));
      }
      break;
    case RecordFile::Read::None:
      break;
    case RecordFile::Read::Unread:
      unreadPlace_.begin();
      break;
  }
}

bool XtcReaderActivity::drawCurrentPageToBuffer(const std::string& filePath, GfxRenderer& renderer) {
  Xtc xtc(filePath, "/.crosspoint");
  if (!xtc.load()) {
    LOG_DBG("SLP", "XTC: failed to load %s", filePath.c_str());
    return false;
  }

  // Load saved page number
  uint32_t savedPage = 0;
  FsFile f;
  if (Storage.openFileForRead("SLP", xtc.getCachePath() + "/progress.bin", f)) {
    uint8_t data[4];
    if (f.read(data, 4) == 4) {
      savedPage = (uint32_t)data[0] | ((uint32_t)data[1] << 8) | ((uint32_t)data[2] << 16) | ((uint32_t)data[3] << 24);
    }
    f.close();
  }
  if (savedPage >= xtc.getPageCount()) savedPage = 0;

  const uint16_t pageWidth = xtc.getPageWidth();
  const uint16_t pageHeight = xtc.getPageHeight();
  const uint8_t bitDepth = xtc.getBitDepth();

  // Stream the page (BW pass only; grayscale is not needed under the overlay)
  // instead of allocating the whole page, which can fail on the fragmented heap.
  (void)bitDepth;
  xtc::XtcPageRowStream pageStream;
  if (!xtc.openPageRowStream(pageStream, savedPage, /*persist=*/false)) {
    LOG_ERR("SLP", "XTC: failed to open page stream for page %lu", savedPage);
    return false;
  }

  renderer.clearScreen();

  const uint16_t maxX = std::min(pageWidth, renderer.getDisplayHeight());
  const uint16_t maxY = std::min(pageHeight, renderer.getDisplayWidth());
  const size_t rowBytes = (static_cast<size_t>(pageWidth) + 7) / 8;
  uint8_t* row = static_cast<uint8_t*>(malloc(rowBytes));  // freed before return
  if (!row) {
    LOG_ERR("SLP", "XTC: failed to allocate row buffer (%u bytes)", static_cast<unsigned int>(rowBytes));
    return false;
  }

  // Both formats: stream.isInk() means a non-white pixel -> draw black.
  for (uint16_t y = 0; y < maxY; y++) {
    bool invertBits = false;
    if (!pageStream.readBwRow(y, row, rowBytes, &invertBits)) {
      free(row);
      return false;
    }
    renderer.writePhysicalPortraitPackedRow(y, row, maxX, invertBits);
  }

  free(row);
  return true;
}

void XtcReaderActivity::onButtonAction(const CrossPointSettings::BUTTON_ACTION action, const uint8_t pagesTurnedAhead) {
  using BA = CrossPointSettings::BUTTON_ACTION;
  if (!xtc) return;
  const uint32_t pageCount = xtc->getPageCount();
  switch (action) {
    case BA::BTN_PAGE_FORWARD:
      turnPage(true);
      break;
    case BA::BTN_PAGE_BACK:
      turnPage(false);
      break;
    case BA::BTN_PAGE_FORWARD_10: {
      // The jump stops at the last page. From there on it is a page turn, unless this is the rest of a double press
      // whose first press has turned already: that one may have just brought the last page or the end screen.
      if (currentPage + 1 >= pageCount) {
        if (pagesTurnedAhead == 0) turnPage(true);
        break;
      }
      const uint32_t jump = 10 - pagesTurnedAhead;
      currentPage = (currentPage + jump < pageCount) ? currentPage + jump : pageCount - 1;
      globalReadingSessionTracker().onPageTurn();
      ReaderUtils::powerPanelForTurn();
      requestUpdate();
      break;
    }
    case BA::BTN_PAGE_BACK_10: {
      const uint32_t prevPage = currentPage;
      const uint32_t jump = 10 - pagesTurnedAhead;
      currentPage = (currentPage >= jump) ? currentPage - jump : 0;
      if (currentPage != prevPage) {
        globalReadingSessionTracker().onPageTurn();
        ReaderUtils::powerPanelForTurn();
      }
      requestUpdate();
      break;
    }
    case BA::BTN_NEXT_SECTION:
    case BA::BTN_PREV_SECTION: {
      std::optional<uint16_t> start;
      {
        RenderLock lock(*this);  // render() reads the same file
        start =
            action == BA::BTN_NEXT_SECTION ? xtc->chapterStartAfter(currentPage) : xtc->chapterStartBefore(currentPage);
      }
      if (start) {
        currentPage = *start;
        unreadPlace_.settle();
        globalReadingSessionTracker().onPageTurn();
        ReaderUtils::powerPanelForTurn();
        requestUpdate();
      }
      break;
    }
    case BA::BTN_EXIT_READER:
      ReaderUtils::enforceExitFullRefresh(renderer);
      finish();
      break;
    // The chapter list is the whole of this reader's navigation, so it answers all three names: a
    // gesture bound to "Table of contents", "Reader menu" or "Reader bars" finds the same thing,
    // rather than one of them silently doing nothing here.
    case BA::BTN_OPEN_TOC:
    case BA::BTN_READER_MENU:
    case BA::BTN_READER_BARS:
      openChapterSelection();
      break;
    default:
      break;
  }
}

// Re-render the current page rather than let main.cpp re-flush it: a 2-bit page carries a gray
// overlay that a raw flush of the B/W buffer would strip. The override replaces whatever the
// refresh cycle picks for the base, so the requested mode also holds with the cycle set to Never.
bool XtcReaderActivity::handleForcedRefresh(const HalDisplay::RefreshMode mode) {
  if (!xtc) return false;  // render() would draw nothing and leave the override armed
  renderer.setNextDisplayRefreshMode(mode);
  requestUpdate();
  return true;
}
