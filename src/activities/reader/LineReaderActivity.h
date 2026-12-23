#pragma once

#include <Txt.h>

#include <memory>
#include <optional>
#include <vector>

#include "CrossPointSettings.h"
#include "DeferredProgressSave.h"
#include "LineIndexBuild.h"
#include "LineReadTarget.h"
#include "OpenBookkeeping.h"
#include "ReaderUtils.h"
#include "activities/Activity.h"

// Shared scaffolding for the line-oriented file readers (Markdown; TXT too, until it became a book of the
// EPUB reader).
// Owns the document handle, page-offset index, viewport layout, reading
// progress persistence and status-bar freshness tracking, plus the common
// enter/exit lifecycle (orientation, recents, reading-stats session) and the
// loop() input handling (back/page buttons, tilt page turns, finished-book
// flow). Subclasses provide the format-specific parsing and page rendering,
// and hook in via onReaderEnter()/onReaderExit() for extras such as bookmarks
// or headings, onConfirmShortPress() for their navigation overlay, and
// onPageChanged() for per-page bookkeeping.
class LineReaderActivity : public Activity, protected LinePager {
 protected:
  std::unique_ptr<Txt> txt;
  // Module tag used for storage/log calls so TXT and MD keep distinct logs.
  const char* logTag;

  int currentPage = 0;
  int totalPages = 1;  // the pages in pageOffsets: while the build runs, the pages known so far
  int pagesUntilFullRefresh = 0;
  ReaderUtils::InputDrainGuard inputDrainGuard;
  bool drainWasActive = false;

  // Streaming reader state: file offset for the start of each page.
  std::vector<size_t> pageOffsets;
  // The index build adds each page it reaches; Markdown also keeps the state the page starts in.
  void addIndexPage(size_t offset, const LinePageState& start) override {
    (void)start;
    pageOffsets.push_back(offset);
    totalPages = static_cast<int>(pageOffsets.size());
  }
  int linesPerPage = 0;
  int viewportWidth = 0;

  // The index build, sliced on the loop task (serviceIndexBuild). Held by value: nothing to allocate, nothing to fail.
  // Engaged while building. The loop task alone writes it and the wait below, under the RenderLock, so it reads them
  // without the lock and render() with it.
  std::optional<LineIndexBuild> indexBuild;
  IndexWait indexWait = IndexWait::None;
  // What a Position or NextPage wait waits for. Loop task only.
  LineReadTarget readTarget;
  // Render task, under the lock: this Position wait's popup is up (it is drawn once per wait).
  bool indexPopupShown = false;
  unsigned long indexBuildStartMs = 0;  // for the completion log
  // The build failed: the pages laid out serve the session, but the index stops short of the book (indexStatus()
  // Failed), and the page count shown stays the estimate taken when it failed. Loop task, under the lock.
  bool indexCutShort = false;
  int indexCutShortTotal = 0;

  // The page index cache (index.bin): loaded whole or not at all, and written once a build completes.
  virtual bool loadPageIndexCache() = 0;
  virtual void savePageIndexCache() const = 0;
  // Drops the index: pageOffsets, totalPages = 0. Markdown also drops its page states and headings.
  virtual void clearPageIndex();
  // The index is whole: from the cache, a completed build, or a build that failed (then for this session only).
  // Markdown numbers its headings' pages here.
  virtual void onIndexComplete() {}
  // Loop task, no lock held: a WholeIndex wait came through, the index complete (Markdown opens its ToC).
  virtual void onWholeIndexReady() {}

  // Loop task, RenderLock held: lays out the index for the current settings and orientation, aimed at `target`. A
  // cache hit settles it at once; a miss starts the build and runs its first slice, so a first open's first render
  // has page 1.
  void prepareIndex(const LineReadTarget& target);
  // Loop task, RenderLock and HalPowerManager::Lock held: one slice of the build, then settles the wait. Returns the
  // wait it ended that needs the lock released to act on (NextPage: the turn), else None.
  IndexWait runIndexSlice();
  // Loop task, no lock held: a slice when a build runs and the gate lets it start (ReaderBuildSlice::run).
  void serviceIndexBuild();
  // Loop task, no lock held: sets the wait under the lock.
  void waitForIndex(IndexWait wait);
  // render(): true when the Indexing popup stands in for the page.
  bool renderIndexWait();
  // A starred page: shown at once when laid out, else behind the popup until the build reaches it.
  void jumpToPage(int page);
  // The index's state for the decisions in LineIndexBuild.h: Building while a build runs, Failed when one stopped
  // short of the book, else Complete.
  LineIndexBuild::Status indexStatus() const;
  // The page count shown: an estimate unless the index is complete (status bar "~": pageCountIsEstimate()), else the
  // pages.
  int shownPageCount() const;
  // Where the reader is: the target it waits for, else the offset of the page shown (0 with none).
  LineReadTarget currentReadTarget() const;
  // A press on its way to a turn (ReaderBuildSlice::pressInFlight). A line-reader turn is currentPage++ and
  // requestUpdate(), so the render asked for and not started is the turn that waits for the lock.
  InputFirst::Press pressInFlight() const;

  // Cached settings for index-cache validation (font/margin/alignment changes
  // require re-indexing) and oriented layout for rendering.
  int cachedFontId = 0;
  // The Left & Right margin: the index cache's margin field, which held the one margin of all four sides before. The
  // Top & Bottom margin reaches the pages only through linesPerPage, which the cache checks as well.
  uint8_t cachedSideMargin = 0;
  uint8_t cachedParagraphAlignment = CrossPointSettings::LEFT_ALIGN;
  int cachedOrientedMarginTop = 0;
  int cachedOrientedMarginRight = 0;
  int cachedOrientedMarginBottom = 0;
  int cachedOrientedMarginLeft = 0;

  // See EpubReaderActivity for rationale — suppresses no-op minute-tick re-renders.
  mutable int lastStatusBarPage = -1;
  mutable int lastStatusBarBattery = -1;
  mutable int lastStatusBarClockMinute = -1;

  LineReaderActivity(const char* name, const char* logTag, GfxRenderer& renderer, MappedInputManager& mappedInput,
                     std::unique_ptr<Txt> txt)
      : Activity(name, renderer, mappedInput), txt(std::move(txt)), logTag(logTag) {}

  // Called from onEnter() after the cache dir is set up, before recents and
  // the stats session are touched (TXT loads bookmarks here).
  virtual void onReaderEnter() {}
  // Called from onExit() after the stats session is flushed, before the
  // document is torn down (TXT syncs bookmarks, subclasses clear their lines).
  virtual void onReaderExit() {}
  // Called from loop() on a Confirm short press. Return true when handled
  // (TXT opens starred pages, MD opens the ToC); false lets the press fall
  // through unhandled.
  virtual bool onConfirmShortPress() { return false; }
  // Called after currentPage changed through the shared page-turn handling
  // (MD recomputes the current heading here).
  virtual void onPageChanged() {}

  // Turns the reader to `orientation` (a CrossPointSettings::ORIENTATION) and saves it: the
  // orientation action and auto-rotate. The page index is laid out again, aimed at the text shown.
  void applyOrientation(uint8_t orientation);

  // Page-turn helpers used by loop(); going forward past the last page
  // launches the finished-book flow once the index is complete. Behind the popup they do nothing.
  void goToPreviousPage();
  void goToNextPage();
  void launchFinishedBookFlow();

  // Reads the current font/margin/alignment settings and fills the cached
  // layout fields (oriented margins, viewportWidth, linesPerPage).
  void computeViewportLayout();

  // Records what the status bar showed so shouldSkipPeriodicUpdate() can
  // suppress no-op minute-tick re-renders. Call at the end of renderStatusBar().
  void noteStatusBarRendered() const;

  // progress.bin, 7-byte format: page(2 LE) + file offset(4 LE) + percent(1).
  // The offset lets drawCurrentPageToBuffer render without requiring index.bin.
  // Writes nothing for a page outside the index or while a Position wait stands (replacesSavedProgress).
  void saveProgress(int page) const;
  // Reads progress.bin: the saved text position (byte offset) or, for the shorter records, the page.
  LineReadTarget loadProgressTarget() const;
  // render() posts the page it showed; loop() writes it, and onExit() writes one still owed.
  DeferredProgressSave<int> progressSave;
  // state.json's last book and the recent books, owed from onEnter() until render() has shown a page.
  OpenBookkeeping openBookkeeping;

 public:
  // Oriented text layout shared by the readers and their static sleep-overlay
  // renderers, which must reproduce the exact same wrapping geometry.
  struct TextLayout {
    int marginTop = 0;
    int marginRight = 0;
    int marginBottom = 0;
    int marginLeft = 0;
    int viewportWidth = 0;
    int viewportHeight = 0;
    int linesPerPage = 1;
  };
  static TextLayout computeTextLayout(const GfxRenderer& renderer, int fontId);

  // Draws the page a Markdown book was left on, as plain text, into the frame buffer without showing it: the background
  // of the overlay sleep screen (SleepActivity). False when the file cannot be read.
  static bool drawCurrentPageToBuffer(const std::string& filePath, GfxRenderer& renderer);

  void onEnter() override;
  void onExit() override;
  void loop() override;
  // Polled by main.cpp on the loop task, the build's only writer, with no lock held. While the build runs: the loop
  // runs fast when a slice could start, and auto-sleep waits, as for EPUB's Background-C.
  bool skipLoopDelay() override;
  bool preventAutoSleep() override;
  bool isReaderActivity() const override { return true; }
  ScreenshotInfo screenshotInfo() const override;
  bool shouldSkipPeriodicUpdate() const override;
  // A configured action arriving from a button or a bound gesture. Without this the TXT and MD
  // readers reported themselves as readers -- so main.cpp routed every reader-scoped action to
  // them -- and then dropped the lot: a swipe bound to "Next page" or "Exit reader" did nothing
  // here while working in the EPUB reader.
  void onButtonAction(CrossPointSettings::BUTTON_ACTION action, uint8_t pagesTurnedAhead) override;
  bool handleForcedRefresh(HalDisplay::RefreshMode mode) override;
  // " book=<path> page=<n>/<count>", 1-based; the count carries a "~" while it is an estimate (index building or cut
  // short).
  void appendDebugState(std::string& out) const override;
#if CP_SCREEN_WORK_QUERY
  // The Indexing popup stands in for the page, or a turn waits for the index. The loop task is the only writer of the
  // wait, so this reads it without the lock.
  bool hasPendingScreenWork() override { return indexWait != IndexWait::None; }
#endif
#if SERIAL_TEST_API
  // The index build is running (a cut-short index has none, so it is idle).
  bool hasPendingBackgroundWork() override { return indexBuild.has_value(); }
#endif
};
