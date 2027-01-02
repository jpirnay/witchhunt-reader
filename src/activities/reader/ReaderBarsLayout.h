#pragma once

#include <FreeInkApp.h>
#include <FreeInkUIIcon.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <iterator>

#include "ReaderLayoutSheet.h"
#include "components/icons/lightIcons.h"
#include "components/icons/readerBarIcons.h"

// The reader bars' layout, kept out of ReaderBarsController so that it needs FreeInkUI and nothing else of the
// firmware's: the controller draws it, and test/reader_bars_layout lays it out at every board's size in both
// orientations.
//
// Two bands over the page, which stays standing between them:
//  - the top bar: back out of the book on the left, the book's title, the page's star on the right, and on a board
//    with a reading light the light drawer's button beside the star;
//  - the bottom band: the tab bar (Navigation, Progress, Text, Layout, Orientation, More: an icon each) and the open
//    panel above it: Navigation (the chapter list, the starred pages, a printed page, leaving the book), Progress
//    (where the book and the chapter stand, the time spent in the book, previous chapter / Go to % / next chapter, and
//    KOReader sync's pull and push where it is set up), Text or Layout (the two parts of ReaderLayoutSheet) or
//    Orientation (the four ways to hold it).
//
// A screen too short to leave a strip of page under a panel gives the panel the whole height: the top bar goes
// (coversPage). A list too long for one column takes two (listColumns). A screen too short even for that has no such
// panel (panelFits): its tab does what the reader menu does.
//
// A change on the Layout sheet folds it to the row it was made in (Model::foldedRow): that row stays where it is, and
// the rest of the sheet and both bars go, for the page to be seen as it changes. A line under the row says how to get
// them back.
//
// The arrangement follows the reader bars of the stock XT Licorice firmware (the idea only; nothing of its code).
namespace ReaderBarsLayout {
namespace fui = freeink::ui;

// Three actions for the bars and their panels (ReaderLayoutSheet::ACTION_SHEET the third), each value naming its
// target: FreeInkApp keeps 8 handlers a screen and drops any past that without a sign.
constexpr fui::ActionId ACTION_BAR = 1;  // the value is the Button
constexpr fui::ActionId ACTION_TAB = 3;  // the value is the Tab

// The bars' own buttons: the top bar's three (the title opens the book's details) and the light where there is one,
// Progress's chapter row and sync row, and the rows of the Navigation and Orientation lists. The four orientations in
// CrossPointSettings::ORIENTATION's order, from Portrait; then Auto-Rotate, on a board with an IMU.
enum class Button : uint8_t {
  Exit,
  Star,
  PrevChapter,
  GoTo,
  NextChapter,
  Info,
  SyncPull,
  SyncPush,
  Chapters,
  StarredPages,
  PrintedPage,
  Search,
  GoHome,
  Portrait,
  LandscapeCw,
  Inverted,
  LandscapeCcw,
  AutoRotate,
  Light,
};

enum class Tab : uint8_t { Navigation, Progress, Text, Layout, Orientation, More, Count };
constexpr uint8_t kTabCount = static_cast<uint8_t>(Tab::Count);

// What the keys' cursor rests on. None on a touch board until a key moves it: a cursor nobody asked for would only say
// which control the next Confirm hits, and a finger needs no such hint. Layout: a target of the Layout sheet, on either
// of its tabs. List: a row of the Navigation or Orientation list (Model::listFocus).
enum class Focus : uint8_t {
  None,
  Exit,
  Star,
  Tabs,
  PrevChapter,
  GoTo,
  NextChapter,
  Layout,
  Title,
  SyncPull,
  SyncPush,
  List,
  Light
};

// The panel open above the tab bar.
enum class Panel : uint8_t { None, Progress, Text, Layout, Navigation, Orientation };

// The panel `tab` opens; none for More, which opens the reader menu.
constexpr Panel panelOf(const Tab tab) {
  switch (tab) {
    case Tab::Navigation:
      return Panel::Navigation;
    case Tab::Progress:
      return Panel::Progress;
    case Tab::Text:
      return Panel::Text;
    case Tab::Layout:
      return Panel::Layout;
    case Tab::Orientation:
      return Panel::Orientation;
    case Tab::More:
    case Tab::Count:
      break;
  }
  return Panel::None;
}

// The panel is the Layout sheet, and the part of it that it shows.
constexpr bool isSheet(const Panel panel) { return panel == Panel::Text || panel == Panel::Layout; }
constexpr ReaderLayoutSheet::Part partOf(const Panel panel) {
  return panel == Panel::Text ? ReaderLayoutSheet::Part::Text : ReaderLayoutSheet::Part::Layout;
}

// One row of the Navigation or Orientation list. `marked`: the orientation the book is read in.
struct ListRow {
  const char* label = nullptr;
  Button button = Button::Chapters;
  bool marked = false;
};
constexpr uint8_t kMaxListRows = 5;

// What the bars show. The strings are the caller's, already translated and formatted, alive until build() returns.
struct Model {
  const char* title = nullptr;
  bool starred = false;
  // The light drawer's button beside the star, on a board with a reading light: the reader says so, the bars ask no
  // board.
  bool showLight = false;
  Panel panel = Panel::None;
  Focus focus = Focus::None;
  Tab focusedTab = Tab::Navigation;  // the tab under the cursor while focus is Tabs
  // The Progress rows. A row without a value is left out.
  const char* bookLabel = nullptr;
  const char* bookValue = nullptr;
  const char* chapterLabel = nullptr;
  const char* chapterValue = nullptr;
  const char* timeLabel = nullptr;
  const char* timeValue = nullptr;
  const char* goToLabel = nullptr;
  // Progress's sync row, where KOReader sync is set up; null leaves it out.
  const char* syncPullLabel = nullptr;
  const char* syncPushLabel = nullptr;
  // The Layout sheet, while a part of it is the panel. Its focus is the target the cursor is on when focus is Layout.
  const ReaderLayoutSheet::Model* layout = nullptr;
  // The row of it the bars are folded to, or kAllRows for none: then nothing else of them is there. And what its band
  // covers of the page beyond its rules, above and below: the rest of a line of text one of them would cut.
  int8_t foldedRow = ReaderLayoutSheet::kAllRows;
  int16_t foldAbove = 0;
  int16_t foldBelow = 0;
  // What brings the rest of the bars back, said under the folded row.
  const char* unfoldHint = nullptr;
  // The Navigation or Orientation list, while it is the panel, and the row under the cursor while focus is List.
  ListRow list[kMaxListRows]{};
  uint8_t listCount = 0;
  uint8_t listFocus = 0;
};

struct Metrics {
  int16_t topBar = 0;     // the top bar's height, rule included
  int16_t tabBar = 0;     // the tab bar's height
  int16_t row = 0;        // one Progress row
  int16_t button = 0;     // the Progress buttons' height, and the chapter buttons' width
  int16_t sideInset = 0;  // between the screen's sides and the Progress rows and buttons
  int16_t gap = 0;        // above and below the Progress buttons
  int16_t rule = 2;       // the line that parts the bottom band from the page
  int16_t minPage = 44;   // the least strip of page worth leaving between the bars: a finger's width
  int16_t hint = 0;       // the line under a folded sheet's row
  ReaderLayoutSheet::Metrics sheet{};
};

// `tabBarHeight` is ListTabBar::HEIGHT, the reader menu's tab bar, so the two read alike. `touch` makes the Progress
// buttons finger-sized; with keys alone a row's height is enough. `width` and `height` are the screen's, held as it
// is now.
inline Metrics metricsFor(const fui::DrawTarget& target, const fui::ThemeTokens& theme, const int16_t tabBarHeight,
                          const bool touch, const int16_t width, const int16_t height) {
  Metrics metrics;
  metrics.minPage = theme.minTouchSize;
  metrics.sheet = ReaderLayoutSheet::metricsFor(target, theme, width,
                                                static_cast<int16_t>(height - tabBarHeight - metrics.rule), touch);
  const int body = target.lineHeight(theme.bodyText.font);
  metrics.topBar = static_cast<int16_t>(std::max<int>(theme.headerHeight, 32 + theme.spaceMd * 2));
  metrics.tabBar = tabBarHeight;
  metrics.row = static_cast<int16_t>(body + theme.spaceSm * 2);
  metrics.button = static_cast<int16_t>(touch ? std::max<int>(theme.minTouchSize, body + theme.spaceMd * 2)
                                              : body + theme.spaceMd * 2);
  metrics.sideInset = theme.spaceLg;
  metrics.gap = theme.spaceMd;
  metrics.hint = target.lineHeight(theme.smallText.font);
  return metrics;
}

inline uint8_t rowCount(const Model& model) {
  return static_cast<uint8_t>((model.bookValue ? 1 : 0) + (model.chapterValue ? 1 : 0) + (model.timeValue ? 1 : 0));
}

// The value rows, then the chapter buttons, then the sync row where there is one.
inline int16_t progressHeight(const Metrics& metrics, const uint8_t rows, const bool syncRow) {
  return static_cast<int16_t>(rows * metrics.row + metrics.gap + metrics.button + metrics.gap +
                              (syncRow ? metrics.button + metrics.gap : 0));
}

// One row a value, or, where that leaves too little of the page between the bars (the Murphy held sideways), the
// values together on one line. The bars may take at most three fifths of the screen.
inline bool stacksRows(const Model& model, const Metrics& metrics, const int16_t screenHeight) {
  const int stacked = metrics.topBar + metrics.rule + metrics.tabBar + progressHeight(metrics, rowCount(model), false);
  return stacked * 5 <= screenHeight * 3;
}

// The sync row, where KOReader sync is set up and the screen still has a finger's width of page with it. The Murphy
// held sideways has not: there sync stays in the reader menu, one step past More.
inline bool showsSyncRow(const Model& model, const Metrics& metrics, const int16_t screenHeight) {
  if (!model.syncPullLabel || !model.syncPushLabel) return false;
  const uint8_t rows = stacksRows(model, metrics, screenHeight) ? rowCount(model) : uint8_t{1};
  return metrics.topBar + metrics.rule + metrics.tabBar + progressHeight(metrics, rows, true) + metrics.minPage <=
         screenHeight;
}

// A list of `rows` rows of buttons, a gap above, between and below them.
inline int16_t listHeight(const Metrics& metrics, const uint8_t rows) {
  return static_cast<int16_t>(rows * metrics.button + (rows + 1) * metrics.gap);
}

inline uint8_t listRows(const uint8_t count, const uint8_t columns) {
  return static_cast<uint8_t>((count + columns - 1) / columns);
}

// One column, or two where one would leave less than a finger's width of page with the top bar there.
inline uint8_t listColumns(const Model& model, const Metrics& metrics, const int16_t screenHeight) {
  const int oneColumn =
      metrics.topBar + metrics.rule + metrics.tabBar + listHeight(metrics, model.listCount) + metrics.minPage;
  return oneColumn > screenHeight ? uint8_t{2} : uint8_t{1};
}

// The control `step` (-1 left, +1 right) from `focus` along the top bar, the Progress buttons or the sync row, round
// the row's ends. The tabs, a list and the Layout sheet each keep their place in the row beside the focus: for them it
// stays as it is.
inline Focus focusAlong(const Focus focus, const bool hasLight, const int step) {
  const auto along = [&](const auto& row) {
    for (size_t i = 0; i < std::size(row); ++i) {
      if (row[i] == focus) {
        return row[ReaderLayoutSheet::alongRow(static_cast<int>(i), static_cast<int>(std::size(row)), step)];
      }
    }
    return focus;
  };
  static constexpr Focus kTopRow[] = {Focus::Exit, Focus::Title, Focus::Star};
  static constexpr Focus kTopRowLit[] = {Focus::Exit, Focus::Title, Focus::Light, Focus::Star};
  static constexpr Focus kChapterRow[] = {Focus::PrevChapter, Focus::GoTo, Focus::NextChapter};
  static constexpr Focus kSyncRow[] = {Focus::SyncPull, Focus::SyncPush};
  switch (focus) {
    case Focus::Exit:
    case Focus::Title:
    case Focus::Light:
    case Focus::Star:
      return hasLight ? along(kTopRowLit) : along(kTopRow);
    case Focus::PrevChapter:
    case Focus::GoTo:
    case Focus::NextChapter:
      return along(kChapterRow);
    case Focus::SyncPull:
    case Focus::SyncPush:
      return along(kSyncRow);
    case Focus::None:
    case Focus::Tabs:
    case Focus::Layout:
    case Focus::List:
      break;
  }
  return focus;
}

// The same along a row of a list's `count` entries laid out in `columns`. A row of one entry has nothing beside it.
inline uint8_t listAlong(const uint8_t index, const uint8_t count, const uint8_t columns, const int step) {
  if (index >= count) return index;
  const int first = index / columns * columns;
  const int size = std::min<int>(columns, count - first);
  return static_cast<uint8_t>(first + ReaderLayoutSheet::alongRow(index - first, size, step));
}

// The open panel's height above the tab bar.
inline int16_t panelHeight(const Model& model, const Metrics& metrics, const int16_t screenHeight) {
  switch (model.panel) {
    case Panel::None:
      return 0;
    case Panel::Progress: {
      const uint8_t rows = stacksRows(model, metrics, screenHeight) ? rowCount(model) : uint8_t{1};
      return progressHeight(metrics, rows, showsSyncRow(model, metrics, screenHeight));
    }
    case Panel::Text:
    case Panel::Layout:
      return ReaderLayoutSheet::height(metrics.sheet, partOf(model.panel));
    case Panel::Navigation:
    case Panel::Orientation:
      return listHeight(metrics, listRows(model.listCount, listColumns(model, metrics, screenHeight)));
  }
  return 0;
}

// The panel and the tab bar under it fit the screen at all, the top bar given up if need be. A screen they do not fit
// has no such panel: its tab hands over to the reader.
inline bool panelFits(const Model& model, const Metrics& metrics, const int16_t screenHeight) {
  return metrics.rule + metrics.tabBar + panelHeight(model, metrics, screenHeight) <= screenHeight;
}

// The panel takes the whole height: with the top bar there it would leave less than a finger's width of page.
// Progress never does: its rows go onto one line instead (stacksRows).
inline bool coversPage(const Model& model, const Metrics& metrics, const int16_t screenHeight) {
  if (model.panel == Panel::None || model.panel == Panel::Progress) return false;
  const int withTopBar =
      metrics.topBar + metrics.rule + metrics.tabBar + panelHeight(model, metrics, screenHeight) + metrics.minPage;
  return withTopBar > screenHeight;
}

inline int16_t bottomHeight(const Model& model, const Metrics& metrics, const int16_t screenHeight) {
  if (coversPage(model, metrics, screenHeight)) return screenHeight;
  return static_cast<int16_t>(metrics.rule + metrics.tabBar + panelHeight(model, metrics, screenHeight));
}

// The Layout sheet is folded to one of its rows.
inline bool folded(const Model& model) {
  return isSheet(model.panel) && model.foldedRow != ReaderLayoutSheet::kAllRows;
}

// The bars as `over` lies hide all of them as `under` lay: the top bar is there in both or `over` takes the whole
// height, and `over`'s bottom band reaches as high as `under`'s. A folded sheet lies within the whole one. A switch
// from `under` to `over` paints over the frame on the panel; one that does not cover it leaves part of the old panel
// there, and the page under it is drawn again.
inline bool covers(const Model& over, const Model& under, const Metrics& metrics, const int16_t screenHeight) {
  if (folded(over)) return folded(under) && over.panel == under.panel && over.foldedRow == under.foldedRow;
  return bottomHeight(over, metrics, screenHeight) >= bottomHeight(under, metrics, screenHeight);
}

// The top bar, or nothing while the Layout sheet covers the page.
inline fui::Rect topRect(const fui::Rect& area, const Model& model, const Metrics& metrics) {
  if (coversPage(model, metrics, area.height)) return fui::Rect{area.x, area.y, area.width, 0};
  return fui::Rect{area.x, area.y, area.width, metrics.topBar};
}

inline fui::Rect bottomRect(const fui::Rect& area, const Model& model, const Metrics& metrics) {
  const int16_t height = bottomHeight(model, metrics, area.height);
  return fui::Rect{area.x, static_cast<int16_t>(area.bottom() - height), area.width, height};
}

// The Layout sheet's rect: the bottom band above the tab bar, below the rule.
inline fui::Rect sheetRect(const fui::Rect& area, const Model& model, const Metrics& metrics) {
  const fui::Rect bottom = bottomRect(area, model, metrics);
  const int16_t height = ReaderLayoutSheet::height(metrics.sheet, partOf(model.panel));
  return fui::Rect{bottom.x, static_cast<int16_t>(bottom.bottom() - metrics.tabBar - height), bottom.width, height};
}

// The band of a folded sheet: its row where the whole sheet has it, the line that says how to unfold it, and a gap and
// a rule above and below. The whole sheet has room for both rules and the line: its own rule, and the tab bar.
inline fui::Rect foldRect(const fui::Rect& area, const Model& model, const Metrics& metrics) {
  const auto row = static_cast<uint8_t>(model.foldedRow);
  const fui::Rect cell =
      ReaderLayoutSheet::cellRect(sheetRect(area, model, metrics), metrics.sheet, partOf(model.panel), row, 0);
  const int edge = metrics.sheet.gap + metrics.rule;
  return fui::Rect{area.x, static_cast<int16_t>(cell.y - edge), area.width,
                   static_cast<int16_t>(cell.height + metrics.hint + 2 * edge)};
}

// The line under the row in `band`, half the gap clear of the row and of the rule.
inline fui::Rect hintRect(const fui::Rect& band, const Metrics& metrics) {
  const int below = metrics.rule + metrics.sheet.gap / 2 + metrics.hint;
  return fui::Rect{static_cast<int16_t>(band.x + metrics.sheet.inset), static_cast<int16_t>(band.bottom() - below),
                   static_cast<int16_t>(band.width - 2 * metrics.sheet.inset), metrics.hint};
}

// The list's rect, as the sheet's: above the tab bar, its rows from the top down.
inline fui::Rect listRect(const fui::Rect& area, const Model& model, const Metrics& metrics) {
  const fui::Rect bottom = bottomRect(area, model, metrics);
  const int16_t height = panelHeight(model, metrics, area.height);
  return fui::Rect{bottom.x, static_cast<int16_t>(bottom.bottom() - metrics.tabBar - height), bottom.width, height};
}

// Row `index` of the list in `rect`, laid in `columns` columns left to right, then down.
inline fui::Rect listCell(const fui::Rect& rect, const Metrics& metrics, const fui::ThemeTokens& theme,
                          const uint8_t columns, const uint8_t index) {
  const int16_t inner = static_cast<int16_t>(rect.width - 2 * metrics.sideInset);
  const int16_t width = static_cast<int16_t>((inner - (columns - 1) * theme.spaceMd) / columns);
  const uint8_t column = static_cast<uint8_t>(index % columns);
  const uint8_t row = static_cast<uint8_t>(index / columns);
  return fui::Rect{static_cast<int16_t>(rect.x + metrics.sideInset + column * (width + theme.spaceMd)),
                   static_cast<int16_t>(rect.y + metrics.gap + row * (metrics.button + metrics.gap)), width,
                   metrics.button};
}

// True when (x, y) falls on a bar. A tap anywhere else lands on the page: it closes the bars, or unfolds them. The
// strip of the screen beside `area`, which the case covers, belongs to what lies along it: taps at the screen's edge
// are reported there (ReaderLayoutSheet::touchRect).
inline bool onBars(const fui::Rect& area, const Model& model, const Metrics& metrics, const int x, const int y) {
  const auto px = static_cast<int16_t>(std::clamp<int>(x, area.x, area.right() - 1));
  const auto py = static_cast<int16_t>(std::clamp<int>(y, area.y, area.bottom() - 1));
  if (folded(model)) return foldRect(area, model, metrics).contains(px, py);
  return topRect(area, model, metrics).contains(px, py) || bottomRect(area, model, metrics).contains(px, py);
}

// A square icon button, inverted while the keys' cursor is on it.
template <typename ScreenT>
void iconButton(ScreenT& screen, const fui::Rect rect, const freeink::Icon& icon, const Button button,
                const bool focused) {
  fui::ButtonProps props;
  props.icon = fui::bitmapFromIcon(icon);
  props.action = ACTION_BAR;
  props.value = static_cast<int16_t>(button);
  props.state = focused ? fui::StateSelected : fui::StateNormal;
  props.styles.normal.background = fui::Paint::none();
  props.styles.selected.background = fui::Paint::solid(fui::Color::Black);
  props.styles.selected.foreground = fui::Paint::solid(fui::Color::White);
  props.styles.selected.radius = 8;
  props.styles.focused = focused ? props.styles.selected : props.styles.normal;  // see textButton()
  props.styles.explicitlySet = true;
  props.borderEdges = fui::EdgesNone;
  screen.button(props, rect);
}

// A text button of a panel, framed, inverted while the keys' cursor is on it. A label with no room on its line takes a
// second one, in a button that is high enough, or goes down a face. `aside`: what it leaves free at either end, for a
// mark at the start.
template <typename ScreenT>
void textButton(ScreenT& screen, const fui::Rect rect, const char* label, const Button button, const bool focused,
                const int16_t aside = 0) {
  fui::ButtonProps props;
  props.label = label;
  props.action = ACTION_BAR;
  props.value = static_cast<int16_t>(button);
  props.padding.left = props.padding.right = std::max(props.padding.left, aside);
  props.text = screen.theme().bodyText;
  // Said here too: the small face with nothing else set reads as no style at all, and is drawn as body text.
  props.text.align = fui::TextAlign::Center;
  const fui::Rect inside = rect.inset(props.padding);
  // Two lines stay as clear of the frame as the padding has one at the ends.
  UiTextRoom::fitLabel(screen.target(), label, props.text,
                       fui::Size{inside.width, static_cast<int16_t>(inside.height - 2 * props.padding.top)},
                       {props.text.font, screen.theme().smallText.font, FONT_SLOT_FIT});
  props.state = focused ? fui::StateSelected : fui::StateNormal;
  props.styles.normal.border = fui::Paint::solid(fui::Color::Black);
  props.styles.normal.borderWidth = 2;
  props.styles.normal.radius = 8;
  props.styles.selected = props.styles.normal;
  props.styles.selected.background = fui::Paint::solid(fui::Color::Black);
  props.styles.selected.foreground = fui::Paint::solid(fui::Color::White);
  // FreeInkApp draws the pass that answers a tap in the focused style, over the others, and no pass follows it: as the
  // button rests, or one that switches in place (Auto-Rotate) loses its frame.
  props.styles.focused = focused ? props.styles.selected : props.styles.normal;
  props.styles.explicitlySet = true;
  screen.button(props, rect);
}

// Draws the bars over whatever the frame holds. `tabs` is the tab bar's props (ListTabBar::props, ACTION_TAB), its
// TabItem array alive until this returns.
template <typename ScreenT>
void build(ScreenT& screen, const Model& model, const Metrics& metrics, const fui::TabBarProps& tabs) {
  const fui::ThemeTokens& theme = screen.theme();
  const fui::Rect area = screen.contentRect();
  fui::DrawTarget& target = screen.target();
  const fui::Paint white = fui::Paint::solid(fui::Color::White);
  const fui::Paint black = fui::Paint::solid(fui::Color::Black);

  if (folded(model) && model.layout) {
    const fui::Rect band = foldRect(area, model, metrics);
    target.fill(fui::Rect{band.x, static_cast<int16_t>(band.y - model.foldAbove), band.width,
                          static_cast<int16_t>(band.height + model.foldAbove + model.foldBelow)},
                white);
    target.fill(fui::Rect{band.x, band.y, band.width, metrics.rule}, black);
    target.fill(fui::Rect{band.x, static_cast<int16_t>(band.bottom() - metrics.rule), band.width, metrics.rule}, black);
    ReaderLayoutSheet::build(screen, sheetRect(area, model, metrics), *model.layout, metrics.sheet, partOf(model.panel),
                             model.foldedRow);
    if (model.unfoldHint) {
      fui::TextStyle style = theme.smallText;
      style.align = fui::TextAlign::Center;
      style.color = fui::Color::Black;
      target.text(hintRect(band, metrics), model.unfoldHint, style);
    }
    return;
  }

  // The top bar: the title, kept clear of the square buttons at its ends (the light's beside the star), and the rule
  // under it. Drawn as text and a fill rather than through fui::header, whose battery and clock chrome would come along
  // unused (2.5 KB on a C3).
  const fui::Rect top = topRect(area, model, metrics);
  if (top.height > 0) {
    target.fill(top, white);
    target.fill(fui::Rect{top.x, static_cast<int16_t>(top.bottom() - metrics.rule), top.width, metrics.rule}, black);
    // The title between the two buttons: a tap there opens the book's details. Inverted under the keys' cursor.
    const fui::Rect title{static_cast<int16_t>(top.x + metrics.topBar), top.y,
                          static_cast<int16_t>(top.width - (model.showLight ? 3 : 2) * metrics.topBar),
                          static_cast<int16_t>(metrics.topBar - metrics.rule)};
    const bool titleFocused = model.focus == Focus::Title;
    if (titleFocused) target.fill(title.inset(fui::Insets{4, 0, 4, 0}), black, 8);
    fui::TextStyle titleStyle = theme.bodyText;
    titleStyle.align = fui::TextAlign::Center;
    titleStyle.color = titleFocused ? fui::Color::White : fui::Color::Black;
    target.text(title, model.title ? model.title : "", titleStyle);
    screen.frame().hit(title, ACTION_BAR, static_cast<int16_t>(Button::Info));
    const int16_t square = static_cast<int16_t>(metrics.topBar - metrics.rule - theme.spaceSm);
    const int16_t squareY = static_cast<int16_t>(top.y + (metrics.topBar - metrics.rule - square) / 2);
    iconButton(screen, fui::Rect{static_cast<int16_t>(top.x + theme.spaceSm), squareY, square, square}, icon_back_32,
               Button::Exit, model.focus == Focus::Exit);
    iconButton(screen, fui::Rect{static_cast<int16_t>(top.right() - theme.spaceSm - square), squareY, square, square},
               model.starred ? icon_star_filled_32 : icon_star_32, Button::Star, model.focus == Focus::Star);
    // The light drawer, one square further in: the reading light from the book without the top-edge swipe (from
    // PR #855, trungtypo).
    if (model.showLight) {
      iconButton(screen,
                 fui::Rect{static_cast<int16_t>(top.right() - metrics.topBar - theme.spaceSm - square), squareY, square,
                           square},
                 icon_lightbulb_32, Button::Light, model.focus == Focus::Light);
    }
  }

  // The bottom band: the rule along its top edge, the tab bar along its bottom one.
  const fui::Rect bottom = bottomRect(area, model, metrics);
  target.fill(bottom, white);
  target.fill(fui::Rect{bottom.x, bottom.y, bottom.width, metrics.rule}, black);
  fui::tabBar(screen.frame(),
              fui::Rect{bottom.x, static_cast<int16_t>(bottom.bottom() - metrics.tabBar), bottom.width, metrics.tabBar},
              tabs);
  if (isSheet(model.panel) && model.layout) {
    ReaderLayoutSheet::build(screen, sheetRect(area, model, metrics), *model.layout, metrics.sheet,
                             partOf(model.panel));
    return;
  }
  if (model.panel == Panel::Navigation || model.panel == Panel::Orientation) {
    const fui::Rect rect = listRect(area, model, metrics);
    const uint8_t columns = listColumns(model, metrics, area.height);
    for (uint8_t i = 0; i < model.listCount && i < kMaxListRows; ++i) {
      const ListRow& row = model.list[i];
      const fui::Rect cell = listCell(rect, metrics, theme, columns, i);
      const bool focused = model.focus == Focus::List && model.listFocus == i;
      const int16_t dot = static_cast<int16_t>(std::max<int>(8, metrics.button / 5));
      textButton(screen, cell, row.label, row.button, focused,
                 row.marked ? static_cast<int16_t>(theme.spaceMd + dot + theme.spaceSm) : int16_t{0});
      // The orientation the book is read in: a dot at the row's start, in the button's own ink.
      if (row.marked) {
        target.fill(fui::Rect{static_cast<int16_t>(cell.x + theme.spaceMd),
                              static_cast<int16_t>(cell.y + (cell.height - dot) / 2), dot, dot},
                    focused ? white : black, static_cast<int16_t>(dot / 2));
      }
    }
    return;
  }
  if (model.panel != Panel::Progress) return;

  const int16_t left = static_cast<int16_t>(bottom.x + metrics.sideInset);
  const int16_t width = static_cast<int16_t>(bottom.width - 2 * metrics.sideInset);
  int16_t y = static_cast<int16_t>(bottom.y + metrics.rule);
  // A label on the left, its value on the right, both down a face where one line has no room for them. Plain text: the
  // rows take no input.
  fui::TextStyle labelStyle = theme.bodyText;
  fui::TextStyle valueStyle = theme.bodyText;
  valueStyle.align = fui::TextAlign::Right;
  const auto addRow = [&](const char* label, const char* value) {
    if (!value) return;
    const fui::Rect rect{left, y, width, metrics.row};
    for (const fui::FontId font : {theme.bodyText.font, theme.smallText.font, FONT_SLOT_FIT}) {
      labelStyle.font = valueStyle.font = font;
      const int labelNeeds = label ? target.measureText(font, label, labelStyle).width + theme.spaceMd : 0;
      if (labelNeeds + target.measureText(font, value, valueStyle).width <= width) break;
    }
    if (label) target.text(rect, label, labelStyle);
    target.text(rect, value, valueStyle);
    y = static_cast<int16_t>(y + metrics.row);
  };
  if (stacksRows(model, metrics, area.height)) {
    addRow(model.bookLabel, model.bookValue);
    addRow(model.chapterLabel, model.chapterValue);
    addRow(model.timeLabel, model.timeValue);
  } else {
    // One line, the values without their labels: the book, the chapter, the time.
    char line[96];
    snprintf(line, sizeof(line), "%s  ·  %s%s%s", model.bookValue ? model.bookValue : "",
             model.chapterValue ? model.chapterValue : "", model.timeValue ? "  ·  " : "",
             model.timeValue ? model.timeValue : "");
    valueStyle.align = fui::TextAlign::Center;
    addRow(nullptr, line);
  }

  y = static_cast<int16_t>(y + metrics.gap);
  // The chapter buttons give way, down to a square, to a Go To that needs the room.
  int16_t chapterWidth = static_cast<int16_t>(metrics.button + metrics.button / 2);
  if (model.goToLabel &&
      target.measureText(theme.bodyText.font, model.goToLabel, theme.bodyText).width + theme.spaceMd >
          width - 2 * (chapterWidth + theme.spaceMd)) {
    chapterWidth = metrics.button;
  }
  textButton(screen, fui::Rect{left, y, chapterWidth, metrics.button}, "\xC2\xAB", Button::PrevChapter,
             model.focus == Focus::PrevChapter);
  textButton(screen,
             fui::Rect{static_cast<int16_t>(left + chapterWidth + theme.spaceMd), y,
                       static_cast<int16_t>(width - 2 * (chapterWidth + theme.spaceMd)), metrics.button},
             model.goToLabel, Button::GoTo, model.focus == Focus::GoTo);
  textButton(screen, fui::Rect{static_cast<int16_t>(left + width - chapterWidth), y, chapterWidth, metrics.button},
             "\xC2\xBB", Button::NextChapter, model.focus == Focus::NextChapter);
  if (!showsSyncRow(model, metrics, area.height)) return;
  // KOReader sync: pull, push, half the width each.
  y = static_cast<int16_t>(y + metrics.button + metrics.gap);
  const int16_t half = static_cast<int16_t>((width - theme.spaceMd) / 2);
  textButton(screen, fui::Rect{left, y, half, metrics.button}, model.syncPullLabel, Button::SyncPull,
             model.focus == Focus::SyncPull);
  textButton(screen, fui::Rect{static_cast<int16_t>(left + width - half), y, half, metrics.button}, model.syncPushLabel,
             Button::SyncPush, model.focus == Focus::SyncPush);
}

}  // namespace ReaderBarsLayout
