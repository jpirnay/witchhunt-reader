#pragma once

#include <Epub/FootnoteEntry.h>

#include <cstdint>
#include <string>
#include <vector>

#include "../Activity.h"

class EpubReaderFootnotesActivity final : public Activity {
 public:
  // textAt: where each footnote's text stands in the book's note store, which is in bookCachePath (parallel to
  // footnotes; FootnotePreviews::NO_TEXT, or a text the card does not give, renders as the plain marker). The texts are
  // read for the rows on screen as they are drawn: those of a page with many notes are too much to hold on the C3.
  // isNote: 1 where the entry is a real footnote, 0 where it is navigation (a contents link, a
  // cross-reference). Parallel to footnotes; an empty vector means "all notes", which is what a
  // book with no preview store looks like.
  explicit EpubReaderFootnotesActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                       const std::vector<FootnoteEntry>& footnotes, std::string bookCachePath,
                                       std::vector<uint32_t> textAt, std::vector<uint8_t> isNote)
      : Activity("EpubReaderFootnotes", renderer, mappedInput),
        footnotes(footnotes),
        bookCachePath(std::move(bookCachePath)),
        textAt(std::move(textAt)),
        isNote(std::move(isNote)) {}

  void onEnter() override;
  void onExit() override;
  // Tap on a footnote row -> move the selection there; ActivityManager synthesizes Confirm.
  ListRowTap::Result selectListRow(int index) override;
  void loop() override;
  void render(RenderLock&&) override;
  // The key set to show footnotes opens the selected entry, as Confirm does; the sheet that opens takes the same key
  // to close. So one key goes from the page to the list, to the note and back to the page (#1118). Closing the list
  // with it instead left a page with several notes without a way to a note on that key. This is not the reader, so
  // main.cpp hands the action here only because takesButtonAction() asks for it.
  bool takesButtonAction(CrossPointSettings::BUTTON_ACTION action, MappedInputManager::Button button) const override;
  void onButtonAction(CrossPointSettings::BUTTON_ACTION action, uint8_t pagesTurnedAhead) override;

 private:
  // Back to the page with nothing picked.
  void cancel();
  // Back to the page with the selected entry, for the reader to open. Nothing on an empty list.
  void openSelected();
  void advanceSelection(int delta);
  // True when entry `i` is a footnote rather than navigation. Absent kinds read as notes.
  bool entryIsNote(size_t i) const { return i >= isNote.size() || isNote[i] != 0; }

  const std::vector<FootnoteEntry>& footnotes;
  const std::string bookCachePath;
  const std::vector<uint32_t> textAt;
  const std::vector<uint8_t> isNote;
  // Display order: notes first, then navigation links, each keeping its page order. Holds indices
  // into `footnotes`, so selection and activation go through it rather than indexing directly.
  // Grouping rather than interleaving is what makes ONE divider enough to separate them.
  std::vector<uint16_t> order;
  // Row in `order` where the navigation links begin, or -1 when the page has only one kind. The
  // divider is drawn at the top of that row; it is not a row of its own, so nothing has to be
  // skipped when moving the selection and the touch band stays a plain contiguous run.
  int firstLinkRow = -1;
  int selectedIndex = 0;
  int scrollOffset = 0;
};
