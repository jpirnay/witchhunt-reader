#pragma once
#include <Epub.h>

#include <memory>

#include "TocOutline.h"
#include "activities/UiListActivity.h"

// The book's table of contents as a FreeInkUI list. A long title wraps onto a second line instead
// of ending in an ellipsis, and each level's indent holds on its wrapped line (ListItem::indent).
// A contents with branches that does not fit on one screen opens folded, but for the branch being read (TocOutline):
// Left and Right fold and open one, and so does a tap on the mark at the end of a heading's row.
class EpubReaderChapterSelectionActivity final : public UiListActivity {
  std::shared_ptr<Epub> epub;
  std::string epubPath;
  int currentSpineIndex = 0;
  int currentTocIndex = 0;

  // A list row is a row of the outline, and its entry in the book's contents outline.entryAt(row). Both tasks use the
  // outline, which reads the book's file: under the RenderLock.
  TocOutline outline;

  // Where the screen was tapped in this pass of the loop, -1 where it was not.
  int tapX = -1;

  // Render task only: the row the provider is filling, and the indent of one TOC level, from the
  // label font's line height. The list reads a row's strings before it asks for the next row, so
  // one buffer serves every row; TOC entries stay on the card (BookMetadataCache) until drawn.
  char labelBuf_[256] = {};
  int16_t indentStep_ = 0;

  // Rows of the theme's height that fit below the header: a contents of no more entries stays whole.
  int rowsThatFit() const;
  // Folds or opens the branch at `row`, and selects its heading. False where there is nothing to do.
  bool foldRow(int row);
  bool openRow(int row);
  // Whether the tap that reached `row` was on its mark.
  bool tappedMark(int row);

  int listCount() const override { return outline.rowCount(); }
  const char* headerTitle() const override;
  void buildScreen(UiScreen& screen) override;
  bool handleCustomInput() override;
  ListRowTap::Result selectListRow(int index) override;
  void activateIndex(int index) override;
  bool sideActionAvailable(ListGrammar::Side side, int index) const override;
  void onSideAction(ListGrammar::Side side, int index) override;
  void onBackButton() override;

  static void provideRow(void* ctx, uint16_t index, freeink::ui::ListItem& item);

 public:
  bool drawsBookText() const override { return true; }
  explicit EpubReaderChapterSelectionActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                              const std::shared_ptr<Epub>& epub, const std::string& epubPath,
                                              const int currentSpineIndex, const int currentTocIndex)
      : UiListActivity("EpubReaderChapterSelection", renderer, mappedInput),
        epub(epub),
        epubPath(epubPath),
        currentSpineIndex(currentSpineIndex),
        currentTocIndex(currentTocIndex) {}
  void onEnter() override;
};
