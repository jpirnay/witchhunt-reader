#pragma once

#include <I18n.h>

#include <string>

#include "ReaderBarsLayout.h"
#include "ReaderFontSizes.h"
#include "ReaderLayoutControls.h"
#include "ReaderLayoutValues.h"
#include "activities/ActivityResult.h"
#include "components/UiAppHost.h"

class GfxRenderer;
class MappedInputManager;
class Page;
struct OfferedProfile;

// The reader bars: a top bar (back out of the book, its title, the page's star, the reading light where the board has
// one) and a tab bar (Navigation, Progress, Text, Layout, Orientation, More, an icon each) painted over the page the
// reader left on the panel, which stays readable between them. Opened by Confirm, a tap in the middle of the page, or a
// tap on the status bar (EpubReaderActivity::openReaderBars).
//
// More hands back to the reader, which opens its full menu: every reader feature stays one step past More. The other
// tabs open in place, above the tab bar. Navigation: the chapter list, the starred pages, a printed page where the
// book has them, the book's search, and leaving the book, each handed back to the reader. Progress: where the book and
// the chapter stand, the time spent in the book, previous chapter / Go to % / next chapter, and KOReader sync's pull
// and push where it is set up. Orientation: the four ways to hold the device, the current one marked, and on a board
// with an IMU the Auto-Rotate switch, which flips in place and takes effect as the bars close. Text and Layout open a
// part each of the Layout sheet there (ReaderLayoutSheet). Text: the font, size, line spacing, weight and darkness.
// Layout: margin, paragraph spacing, alignment, hyphenation and the book's style. Both: what they apply to
// (LayoutScope), this book, all books or its reading profile. The reader, running under the bars, lays the page out
// again at each change; on the C3s a new font waits for them to close (`fontWaits`, below).
//
// The bars draw over the page and keep no copy of it: a C3 has no 48 KB to spare for one. Back, a tap on the page, and
// a panel closing (its tab again, or Back while it is open) close them, and the reader draws the page afresh. Another
// panel's tab switches to it in place; where the new bars leave part of the old panel showing, the reader draws the
// page again under them (takePageOwed).
//
// A press on the Layout sheet that lays the page out differently folds the bars to the row pressed, which stays where
// it is: the page shows the change. Its controls go on working. A tap on the page, or Up or Down, brings the rest back.
//
// Keys work on every board, so the X3 and X4 reach all of it: Left/Right along a row and round its ends, Up/Down
// between the rows as they lie on screen, Confirm to act, Back to close. On a touch board the keys' cursor stays hidden
// until a key is pressed.
//
// The state, input and drawing, run by the reader itself (EpubReaderActivity::liveBars_).
class ReaderBarsController final : private UiAppHost {
 public:
  // What the reader fills in. The values are formatted; an empty timeValue leaves the time row out.
  struct Info {
    std::string title;
    bool starred = false;
    std::string bookValue;
    std::string chapterValue;
    std::string timeValue;
    // The Layout sheet: the scope it opens in; the values the book is read with, the global ones and, where a reading
    // profile is in effect, those the book has with that one and none of its own; and the sizes the book's font offers.
    LayoutScope scope = LayoutScope::AllBooks;
    ReaderLayoutValues bookValues;
    ReaderLayoutValues globalValues;
    ReaderLayoutValues profileValues;
    bool hasProfile = false;
    std::string profileName;
    ReaderSizeList sizes;
    // Navigation offers a printed page (the book has page numbers of its print edition); Progress offers KOReader
    // sync (its account is set up); Orientation marks the one the book is read in.
    bool hasPrintedPages = false;
    bool hasSync = false;
    uint8_t orientation = 0;
    // Orientation offers Auto-Rotate (the board has an IMU), and whether it is on.
    bool hasAutoRotate = false;
    bool autoRotate = false;
    // The top bar offers the light drawer (the board has a reading light, and the drawer to set it).
    bool hasLight = false;
  };

  // What one input pass asks of the host: nothing, a redraw, the Layout sheet's values applied, enterNextScope() once
  // what was pressed before is applied, or the bars gone, result() saying what the reader does next.
  enum class Event : uint8_t { None, Redraw, LayoutChanged, ScopePressed, Closed };

  // `offered`: the reader's, which outlives the bars and changes with what is applied. Read on the loop task, for the
  // font behind the books' own (baseCardFont()).
  ReaderBarsController(GfxRenderer& renderer, Info info, const OfferedProfile& offered);

  // `touch`: the cursor waits for a key. A Layout change is reported at once (Event::LayoutChanged); with `fontWaits`
  // a new font is not, but carried in the result, for the reader to lay the book out with once the bars close
  // (HalCapabilities::defersLiveFontChange). `own`: the book's own values.
  void begin(bool touch, bool fontWaits, const BookReaderOverrides& own);
  void end();
  Event loop(MappedInputManager& mappedInput);
  // After Event::ScopePressed: the Layout sheet goes on to the next scope, and shows its values. What that asks for. A
  // change that is not applied yet goes in before it where appliesBeforeNextScope() says so.
  Event enterNextScope();
  bool appliesBeforeNextScope() const { return layout.appliesBeforeNextScope(info.hasProfile); }
  // With the event loop() just gave, the bars shrank: the page they uncovered is drawn again under them.
  bool takePageOwed();
  // The page the bars are about to be drawn over, in `fontId`, its top at `pageY`: folded, they cover no line of it by
  // half. Under the render lock.
  void fitToPage(const Page& page, int fontId, int pageY);
  // Paints the bars into the frame being drawn. No refresh: the host's.
  void draw();
  const ReaderBarsResult& result() const { return result_; }
  // Shown as done, but the reader's to do when the bars close, or when they are taken down open.
  bool starOwed() const { return starToggled; }
  bool autoRotateOwed() const { return autoRotateToggled; }
  // The Layout sheet has a change that waits for the bars to close: a font (TabState::owedAtClose()).
  bool layoutOwedAtClose() const { return layout.owedAtClose(); }
  // The change to lay the book out with now. The Layout sheet's, but for a font that waits for the bars to
  // close: the book keeps the one it is laid out in.
  ReaderLayoutChange liveLayoutChange() const { return layout.live(); }
  // What goes with it to storesFor() (TabState::fontAtEntry()).
  std::optional<ScopeFont>* fontAtEntry() { return layout.fontAtEntry(); }
  // The sheet as it is, its change with a font that waits among it.
  const ReaderLayout::TabState& layoutTab() const { return layout; }
  // The Layout sheet is the open panel, either part of it. Loop task.
  bool layoutOpen() const { return ReaderBarsLayout::isSheet(panel); }
  // After liveLayoutChange() was applied: the font the book is drawn in now (ReaderLayoutValues::font) and the sizes it
  // offers, and the values of the other scopes. Not `stored`, a profile that could not be written: the tab goes back to
  // the profile's values.
  void resync(uint16_t bookFont, const ReaderSizeList& sizes, const ReaderLayoutValues& global,
              const ReaderLayoutValues& profile, bool stored);
  // For the serial CMD:STATE: where the keys' cursor is, the open panel, the page's star, the Layout sheet's values.
  void appendDebugState(std::string& out) const;

 private:
  using Tab = ReaderBarsLayout::Tab;
  using Focus = ReaderBarsLayout::Focus;
  using Panel = ReaderBarsLayout::Panel;
  using Button = ReaderBarsLayout::Button;

  Info info;
  bool starred = false;
  bool starToggled = false;
  bool autoRotate = false;
  bool autoRotateToggled = false;
  // The Auto-Rotate row's label with its state ("Auto-Rotate: On"), written under the render lock.
  std::string autoRotateLabel;
  Panel panel = Panel::None;
  Focus focus = Focus::None;
  Tab focusedTab = Tab::Navigation;
  // The Navigation or Orientation list's row under the cursor while focus is List.
  uint8_t listFocus = 0;
  // The Layout sheet's values as the reader is changing them, and the target its cursor is on while focus is Layout.
  ReaderLayout::TabState layout{};
  int16_t layoutFocus = 0;
  // The bars are folded to this row of the Layout sheet (ReaderBarsLayout::Model::foldedRow), and cover this much of
  // the page beside it.
  int8_t foldedRow = ReaderLayoutSheet::kAllRows;
  int16_t foldAbove = 0;
  int16_t foldBelow = 0;
  // What the folded bars say brings the rest of them back: a tap or a key, set once in begin().
  StrId unfoldHint = StrId::STR_LAYOUT_UNFOLD_TAP;
  // Set once in begin(): the faces do not change while the bars are open, and the loop task's tap test reads them.
  ReaderBarsLayout::Metrics metrics{};
  freeink::ui::Rect area{};
  freeink::ui::TabItem tabs[ReaderBarsLayout::kTabCount]{};
  // The Layout cells' values, formatted for the pass that draws them (buildBars, on the render task), and the font's
  // name, set where the font changes.
  char cellValues[ReaderLayout::kControlCount][24]{};
  // The Font cell's label with the mark of a font that waits for the bars to close.
  std::string fontCellLabel;
  std::string fontLabel;

  ReaderBarsLayout::Model model() const;
  // The rows of list `which` (Navigation, Orientation; none for another panel) into `model`.
  void fillList(ReaderBarsLayout::Model& model, Panel which) const;
  // Panel `wanted` fits the screen, the top bar given up if need be (ReaderBarsLayout::panelFits).
  bool fits(Panel wanted) const;
  ReaderLayoutSheet::Model sheetModel();
  const char* cellValue(ReaderLayout::Control control);
  const char* scopeName() const;
  static void barsScreen(UiScreen& screen, void* user);
  void buildBars(UiScreen& screen);

  static void onAction(const freeink::ui::ActionEvent& event, void* user);
  void pressButton(ReaderBarsLayout::Button button);
  // An ACTION_SHEET target's value (ReaderLayoutSheet): the font, the scope, a control stepped. Folds the bars to its
  // row where the page comes out differently.
  void pressSheet(int16_t value);
  void fold(int16_t value);
  // Back to the whole sheet and the bars. False when they were not folded.
  bool unfold();
  void nextFont();
  // `next` as the tab's own, with its font's name and the sizes that font offers.
  void showLayout(const ReaderLayout::TabState& next);
  static std::string fontOptionLabel(uint16_t font);

  GfxRenderer& renderer;
  const OfferedProfile& offered;
  // What the last input pass did, for loop() to report; and the result once the bars closed.
  bool redraw_ = false;
  // Part of the page came out from under them (takePageOwed).
  bool pageOwed_ = false;
  bool layoutChanged_ = false;
  bool scopePressed_ = false;
  bool closed_ = false;
  ReaderBarsResult result_{};
  Event takeEvent();

  void handleInput(MappedInputManager& mappedInput);
  void close(ReaderBarsResult::Action action);
  void toggleStar();
  void toggleAutoRotate();
  void formatAutoRotateLabel();
  void openTab(Tab tab);
  void pressControl(ReaderLayout::Control control, int delta);
  void activateFocus();
  void moveAlongRow(int step);
  void moveBetweenRows(int step);
  // The Layout sheet's key targets, as it lies now.
  uint8_t layoutTargets(ReaderLayoutSheet::Target (&out)[ReaderLayoutSheet::kMaxTargets]) const;
};
