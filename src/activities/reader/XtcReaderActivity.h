/**
 * XtcReaderActivity.h
 *
 * XTC ebook reader activity for CrossPoint Reader
 * Displays pre-rendered XTC pages on e-ink display
 */

#pragma once

#include <Xtc.h>

#include <optional>

#include "DeferredProgressSave.h"
#include "OpenBookkeeping.h"
#include "ReaderUtils.h"
#include "UnreadPlace.h"
#include "activities/Activity.h"

class XtcReaderActivity final : public Activity {
  std::shared_ptr<Xtc> xtc;

  uint32_t currentPage = 0;
  int pagesUntilFullRefresh = 0;
  bool grayAreasOnScreen_ = false;  // the page on screen has a gray area (GrayAreaFinder)
  ReaderUtils::InputDrainGuard inputDrainGuard;
  // render() posts the page it showed; loop() writes it, and onExit() writes one still owed.
  DeferredProgressSave<uint32_t> progressSave;
  // state.json's last book and the recent books, owed from onEnter() until render() has shown a page.
  OpenBookkeeping openBookkeeping;

  void renderPage();
  // One page on or back, for the keys, a touch, a tilt and the Page Forward and Page Back actions. Past the last page
  // comes the end screen; forward from there opens the finished-book flow, back returns to the last page.
  void turnPage(bool forward);
  // progress.bin: the page, and a percent byte that only the home screen reads.
  static constexpr size_t RECORD_PAGE_BYTES = sizeof(uint32_t);
  UnreadPlace unreadPlace_;
  void saveProgress(uint32_t page);
  void loadProgress();
  std::optional<uint32_t> pageInRecord(const uint8_t* data, size_t size) const;
  // Open the chapter list. False when the book has none, so the caller can let the input that
  // asked for it go on to mean something else. Shared by Confirm and the touch menu gesture --
  // one entry point, so the two can never open different things.
  bool openChapterSelection();

 public:
  explicit XtcReaderActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::unique_ptr<Xtc> xtc)
      : Activity("XtcReader", renderer, mappedInput), xtc(std::move(xtc)) {}
  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool isReaderActivity() const override { return true; }
  ScreenshotInfo screenshotInfo() const override;
  void onButtonAction(CrossPointSettings::BUTTON_ACTION action, uint8_t pagesTurnedAhead) override;
  bool handleForcedRefresh(HalDisplay::RefreshMode mode) override;
  // Not on the clock's minute (MinuteTick): a page comes from the file with its own status bar, and neither it nor the
  // end screen shows our clock. The redraw changed nothing, counted as a page of Refresh Frequency, and drove a gray
  // page through its whole gray refresh again (T5S3: a flash of about a second).
  bool shouldSkipPeriodicUpdate() const override { return true; }

  // Renders the last saved page to the frame buffer without flushing to display.
  // Used by SleepActivity to prepare the background for the overlay sleep mode.
  // Returns false if the page cannot be loaded (missing cache / file error).
  static bool drawCurrentPageToBuffer(const std::string& filePath, GfxRenderer& renderer);
};
