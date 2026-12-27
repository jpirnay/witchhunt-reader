#pragma once
#include <Xtc.h>

#include <memory>
#include <optional>

#include "../Activity.h"
#include "util/ButtonNavigator.h"

class XtcReaderChapterSelectionActivity final : public Activity {
  std::shared_ptr<Xtc> xtc;
  ButtonNavigator buttonNavigator;
  uint32_t currentPage = 0;
  int selectorIndex = 0;
  int totalItems = 0;

  int getPageItems() const;
  // Both read the book's file, which render() reads too: on the loop task under a RenderLock.
  int findChapterIndexForPage(uint32_t page) const;
  std::optional<uint32_t> chapterStartPage(int index) const;

 public:
  explicit XtcReaderChapterSelectionActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                             const std::shared_ptr<Xtc>& xtc, uint32_t currentPage)
      : Activity("XtcReaderChapterSelection", renderer, mappedInput), xtc(xtc), currentPage(currentPage) {}
  void onEnter() override;
  void onExit() override;
  // Tap on a chapter row -> move the selection there; ActivityManager synthesizes Confirm.
  ListRowTap::Result selectListRow(int index) override;
  void loop() override;
  void render(RenderLock&&) override;
};
