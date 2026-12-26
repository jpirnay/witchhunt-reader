#pragma once

#include <Epub/ProgressPpb.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "components/themes/BodyText.h"
#include "components/themes/HintLayout.h"
#include "components/themes/HomeGridNav.h"
#include "components/themes/PanelMetrics.h"

class Bitmap;
class GfxRenderer;
class Epub;
class Txt;
class Xtc;
struct RecentBook;

struct Rect {
  int x;
  int y;
  int width;
  int height;

  explicit Rect(int x = 0, int y = 0, int width = 0, int height = 0) : x(x), y(y), width(width), height(height) {}
};

// How drawPopup() ships the frame it just composed.
enum class PopupShip : uint8_t {
  Blocking,  // displayBuffer(): return once the panel has finished painting the box.
  Async,     // triggerDisplayAsync(): return while the panel is still painting, so the caller can
             // start the slow work the popup is announcing. The caller then owes the panel a
             // GfxRenderer::finishDisplayAsync() before it next writes the framebuffer: the X3 can
             // read the frame again after the waveform (asyncRefreshHoldsFrameBuffer). Display
             // calls, and a borrow or release of the secondary buffer, drain a refresh in flight
             // themselves, so the wait then lands there.
  Caller,    // Not shipped: the box is only drawn into the write buffer, and the caller's own
             // displayBuffer() ships it with the rest of the frame. For a popup drawn inside a
             // render that ships itself, such as UiListActivity::render() via drawFooter(): a ship
             // here would swap the buffers, and the render's displayBuffer() would then ship the
             // stale one. Pass overlayDisplayedFrame=false with it, since the caller composed the frame.
};

struct ThemeMetrics {
  int batteryWidth;
  int batteryHeight;

  int topPadding;
  int batteryBarHeight;
  int headerHeight;
  int verticalSpacing;

  int contentSidePadding;
  int listRowHeight;
  int listWithSubtitleRowHeight;
  int menuRowHeight;
  int menuSpacing;

  int tabSpacing;
  int tabBarHeight;

  int scrollBarWidth;
  int scrollBarRightOffset;

  int homeTopPadding;
  int homeCoverHeight;
  int homeCoverTileHeight;
  int homeRecentBooksCount;
  bool homeContinueReadingInMenu = false;
  int homeMenuTopOffset = 0;

  int buttonHintsHeight;
  int sideButtonHintsWidth;

  int progressBarHeight;
  int progressBarMarginTop;
  int statusBarHorizontalMargin;
  int statusBarVerticalMargin;

  int keyboardKeyWidth;
  int keyboardKeyHeight;
  int keyboardKeySpacing;
  bool keyboardCenteredText;
  int keyboardVerticalOffset;
  int keyboardTextFieldWidthPercent;
  int keyboardKeyCornerRadius = 0;

  // The line kept at the foot of the content for a header subtitle, when the theme draws it there
  // rather than in the header band (HeaderLayout::subtitleLine): one line of SMALL_FONT_ID. 0 for a
  // theme that fits the subtitle in the band, which then reserves nothing.
  int headerSubtitleLine = 0;
};

// A theme's table as this panel needs it: unchanged except on a compact one (PanelMetrics.h).
// Sized for 240 px and Murphy's fonts: a body line is 20 px, a title line 25, a small line 17.
constexpr ThemeMetrics forPanel(ThemeMetrics m) {
  using PanelMetrics::capped;
  m.batteryBarHeight = capped(m.batteryBarHeight, 20);
  m.headerHeight = capped(m.headerHeight, 52);  // Lyra: the bar, its 3 px gap, a title line, the rule
  m.verticalSpacing = capped(m.verticalSpacing, 6);
  m.contentSidePadding = capped(m.contentSidePadding, 8);
  m.listRowHeight = capped(m.listRowHeight, 30);
  m.listWithSubtitleRowHeight = capped(m.listWithSubtitleRowHeight, 60);  // a title and two small lines
  m.menuRowHeight = capped(m.menuRowHeight, 36);
  m.menuSpacing = capped(m.menuSpacing, 4);
  m.tabBarHeight = capped(m.tabBarHeight, 30);
  m.homeTopPadding = capped(m.homeTopPadding, 28);  // clear of the battery line
  m.homeCoverHeight = capped(m.homeCoverHeight, 154);
  m.homeCoverTileHeight = capped(m.homeCoverTileHeight, 170);
  m.homeRecentBooksCount = capped(m.homeRecentBooksCount, 2);  // three covers leave each a 66 px tile
  m.buttonHintsHeight = capped(m.buttonHintsHeight, 30);
  // No side column: the boxes are placed for the X4's keys, and it cost a list 16 % of its width.
  m.sideButtonHintsWidth = capped(m.sideButtonHintsWidth, 0);
  m.keyboardKeyHeight = capped(m.keyboardKeyHeight, 34);
  m.headerSubtitleLine = capped(m.headerSubtitleLine, 18);
  return m;
}

enum UIIcon { Folder, Text, Image, Book, File, Recent, Settings, Transfer, Library, Weather, Stats, Ellipsis };

enum class HomeNavigation { Linear, Carousel };

// Where the home screen's parts go, as the theme lays them out. HomeActivity asks once when it
// draws and once when it loads covers, and both must get the same answer: the cover height and
// the thumbnail boxes name the files the cover pass writes and the draw reads.
struct HomeLayout {
  static constexpr int kMaxThumbSizes = 2;

  Rect books;           // drawRecentBookCover() draws the recent books here
  Rect menu;            // drawButtonMenu() draws the entries here
  Rect coverSnapshot;   // the part of `books` Home copies once its covers are drawn, and restores after
  int coverHeight = 0;  // the thumbnail height on the single-height path (thumbSizeCount == 0)
  // Exact thumbnail boxes, cropped to fit, for a theme that draws covers at fixed sizes.
  int thumbSizeCount = 0;
  std::pair<int, int> thumbSizes[kMaxThumbSizes]{};
  // How many recent books the screen has places for. Home selects and opens only those; a theme
  // that cycles through more (homeSwipeCyclesBooks) loads them all and shows the front ones.
  int bookSlots = std::numeric_limits<int>::max();
};

// Default theme implementation (Classic Theme)
// Additional themes can inherit from this and override methods as needed

namespace BaseMetrics {
constexpr ThemeMetrics values = forPanel({.batteryWidth = 15,
                                          .batteryHeight = 12,
                                          .topPadding = 5,
                                          .batteryBarHeight = 20,
                                          .headerHeight = 45,
                                          .verticalSpacing = 10,
                                          .contentSidePadding = 20,
                                          .listRowHeight = 30,
                                          .listWithSubtitleRowHeight = 65,
                                          .menuRowHeight = 45,
                                          .menuSpacing = 8,
                                          .tabSpacing = 10,
                                          .tabBarHeight = 50,
                                          .scrollBarWidth = 4,
                                          .scrollBarRightOffset = 5,
                                          .homeTopPadding = 40,
                                          .homeCoverHeight = 400,
                                          .homeCoverTileHeight = 400,
                                          .homeRecentBooksCount = 1,
                                          .buttonHintsHeight = 40,
                                          .sideButtonHintsWidth = 30,
                                          .progressBarHeight = 16,
                                          .progressBarMarginTop = 1,
                                          .statusBarHorizontalMargin = 5,
                                          .statusBarVerticalMargin = 19,
                                          .keyboardKeyWidth = 22,
                                          .keyboardKeyHeight = 40,
                                          .keyboardKeySpacing = 0,
                                          .keyboardCenteredText = false,
                                          .keyboardVerticalOffset = -13,
                                          .keyboardTextFieldWidthPercent = 85,
                                          .headerSubtitleLine = 23});
}

enum class SyncIndicator : uint8_t { None, Active, Failed };

// The places Home leads to, as a theme that draws its own shortcuts to them names them
// (BaseTheme::homeWidgetActions, homeShownDestinations). A set of them is a bit mask, 1 << value.
enum class HomeDestination : uint8_t { Library, ReadingStats, Bookmarks, FileTransfer, Weather, Recent, Count };
constexpr uint32_t destinationBit(const HomeDestination d) { return 1u << static_cast<uint8_t>(d); }

// A picture a widget on Home shows, to be made from `source` (JPEG or PNG) at the widget's size into
// `target`, cut to fill and dithered, as the cover pass makes a cover thumbnail
// (BaseTheme::homePictureJobs).
struct HomePictureJob {
  std::string source;
  std::string target;
  int width = 0;
  int height = 0;
};
// The most jobs homePictureJobs() lists: one a widget, and Lyra Tiles places at most six rows of two
// (LyraTilesTheme asserts it). With four, a fifth size said Loading for the whole visit.
inline constexpr int kMaxHomePictureJobs = 12;

class BaseTheme {
 public:
  virtual ~BaseTheme() = default;

  // Component drawing methods
  // The bar, and its percentage centred below it: a screen does not draw its own. Returns the y below the
  // percentage, where the screen's next line goes.
  virtual int drawProgressBar(const GfxRenderer& renderer, Rect rect, size_t current, size_t total) const;
  virtual void drawBatteryLeft(const GfxRenderer& renderer, Rect rect,
                               bool showPercentage = true) const;  // Left aligned (reader mode)
  virtual void drawBatteryRight(const GfxRenderer& renderer, Rect rect,
                                bool showPercentage = true) const;  // Right aligned (UI headers)
  virtual void drawButtonHints(GfxRenderer& renderer, const char* btn1, const char* btn2, const char* btn3,
                               const char* btn4) const;
  virtual void drawSideButtonHints(GfxRenderer& renderer, const char* upBtn, const char* downBtn) const;
  virtual void drawList(const GfxRenderer& renderer, Rect rect, int itemCount, int selectedIndex,
                        const std::function<std::string(int index)>& rowTitle,
                        const std::function<std::string(int index)>& rowSubtitle = nullptr,
                        const std::function<UIIcon(int index)>& rowIcon = nullptr,
                        const std::function<std::string(int index)>& rowValue = nullptr,
                        bool highlightValue = false) const;
  virtual void drawListSeparator(const GfxRenderer& renderer, Rect rowRect, int textX, int textWidth,
                                 const std::string& title) const;
  virtual void drawHeader(const GfxRenderer& renderer, Rect rect, const char* title,
                          const char* subtitle = nullptr) const;
  virtual void drawSubHeader(const GfxRenderer& renderer, Rect rect, const char* label,
                             const char* rightLabel = nullptr) const;
  virtual void drawRecentBookCover(GfxRenderer& renderer, Rect rect, const std::vector<RecentBook>& recentBooks,
                                   const int selectorIndex, bool& coverRendered, bool& coverBufferStored,
                                   bool& bufferRestored, std::function<bool()> storeCoverBuffer) const;
  virtual void drawButtonMenu(GfxRenderer& renderer, Rect rect, int buttonCount, int selectedIndex,
                              const std::function<std::string(int index)>& buttonLabel,
                              const std::function<UIIcon(int index)>& rowIcon) const;
  // Home's menu, in HomeLayout::menu. The last `trailingCount` entries are More and Settings, which
  // a theme may set apart from the destinations; the default draws every entry alike.
  virtual void drawHomeMenu(GfxRenderer& renderer, Rect rect, int buttonCount, int trailingCount, int selectedIndex,
                            const std::function<std::string(int index)>& buttonLabel,
                            const std::function<UIIcon(int index)>& rowIcon) const {
    (void)trailingCount;
    drawButtonMenu(renderer, rect, buttonCount, selectedIndex, buttonLabel, rowIcon);
  }
  // Draws a centered message box and ships it. By default the box is overlaid on the frame that is
  // currently on screen: displayBuffer() ends in a buffer swap, so the write buffer holds the frame
  // from two refreshes ago, and a bare overlay would diff stale content around the box (ghosting).
  // Syncing the write buffer from the displayed frame first fixes that. Callers that have already
  // composed a full fresh frame into the write buffer (clearScreen + render, then popup in the same
  // displayBuffer) must pass overlayDisplayedFrame=false so their render is not discarded.
  // ship=Async returns while the panel paints; see PopupShip for what the caller then owes.
  // ship=Caller draws without shipping; the caller's displayBuffer() ships the frame.
  virtual Rect drawPopup(const GfxRenderer& renderer, const char* message, bool overlayDisplayedFrame = true,
                         PopupShip ship = PopupShip::Blocking) const;
  // Screen-centred, icon-only "working on it" box: an hourglass, no words. Deliberately wordless —
  // a transition indicator is glanced at, not read, so text draws the eye for no added meaning and
  // would need translating besides. Same frame, sync rule and ship contract as drawPopup(),
  // including what PopupShip::Async leaves the caller owing.
  virtual Rect drawBusyIndicator(const GfxRenderer& renderer, bool overlayDisplayedFrame = true,
                                 PopupShip ship = PopupShip::Blocking) const;
  virtual void fillPopupProgress(const GfxRenderer& renderer, const Rect& layout, const int progress) const;
  // lowMemory: the page is drawn short of memory (an image as a "not enough memory" box, see ImageMemoryLadder): a
  // chip icon beside the sync indicator says so.
  virtual void drawStatusBar(GfxRenderer& renderer, const ProgressPpb bookProgress, const int currentPage,
                             const int pageCount, std::string title, const int paddingBottom = 0,
                             const bool isStarred = false, const std::string& printedPageLabel = std::string(),
                             const bool fillMargin = true, const bool pageCountApproximate = false,
                             const SyncIndicator syncIndicator = SyncIndicator::None, const bool lowMemory = false,
                             const bool fillFromRight = false) const;
  virtual void drawHelpText(const GfxRenderer& renderer, Rect rect, const char* label) const;
  virtual void drawTextField(const GfxRenderer& renderer, Rect rect, const int textWidth, bool cursorMode = false,
                             int contentStartX = 0, int contentWidth = 0) const;
  virtual bool showsFileIcons() const { return false; }

  // ---- Home screen navigation / rendering contract ----

  // Return Carousel to opt in to left/right book navigation and tryFastHomeRender().
  virtual HomeNavigation getHomeNavigation() const { return HomeNavigation::Linear; }

  // Where the recent books and the menu go inside `content` (HomeLayout). `menuTrailing` of the
  // `menuCount` entries are More and Settings, at the end of the list (homeMenuTrailingCount). The
  // default stacks the recent-book tile over the menu rows: it keeps the theme's tile height while
  // the rows fit, and otherwise gives up the gap, then tile height down to
  // stackedHomeRules().minTileHeight.
  virtual HomeLayout homeLayout(const GfxRenderer& renderer, Rect content, int menuCount, int menuTrailing) const;

  // How many places besides Settings Home has for entries (collectHomeMenuEntries): the rest go
  // behind More, and a theme with a fixed number fills the free ones with switched-off entries. A
  // theme whose menu grows with the list has no limit (kHomeMenuNoLimit, this value).
  virtual int homeMenuCapacity() const { return std::numeric_limits<int>::max(); }

  // A horizontal swipe on Home brings the next or previous recent book to the front (the carousel
  // scrolls its own row instead). Same direction as a page turn: a swipe to the left is "next".
  virtual bool homeSwipeCyclesBooks() const { return false; }

  // Home is about to be built. A theme whose Home the reader arranges reads the arrangement now,
  // before Home builds its menu: homeMenuCapacity() and homeShownDestinations() follow it.
  // `available` is the destinations with something behind them (bit mask over HomeDestination): a
  // shortcut to one without is left out, as its menu entry would be. Called from
  // HomeActivity::onEnter with the render lock held.
  virtual void prepareHome(uint32_t /*available*/) {}
  // The destinations the theme shows on Home itself, as widgets (bit mask over HomeDestination):
  // they are neither Home's menu entries nor behind More. A shortcut whose row does not fit the
  // panel is not shown, so More offers it.
  virtual uint32_t homeShownDestinations(const GfxRenderer& /*renderer*/, Rect /*content*/) const { return 0; }
  // The pictures Home's widgets show, as files Home's cover pass makes (it has the scratch for a
  // decode): up to `max` (kMaxHomePictureJobs), one a file, whether made already or not; Home checks.
  // Not those with nothing to make from (a source not on the card) or given up on this start.
  virtual int homePictureJobs(const GfxRenderer& /*renderer*/, Rect /*content*/, HomePictureJob* /*out*/,
                              int /*max*/) const {
    return 0;
  }
  // The menu Home built: a theme that lays its widgets out around it needs the counts in every draw,
  // and drawRecentBookCover() is not given them. Same caller and lock as prepareHome(), afterwards.
  virtual void setHomeMenu(int /*menuCount*/, int /*menuTrailing*/) {}
  // The widgets on Home that open something, numbered after Home's menu in reading order: what each
  // opens. None for a theme without such widgets.
  virtual int homeWidgetActions(const GfxRenderer& /*renderer*/, Rect /*content*/, HomeDestination* /*out*/,
                                int /*max*/) const {
    return 0;
  }
  // Whether Home shows the time in a widget of its own, apart from the header's clock that Use Clock
  // switches. Home then asks for the clock's minute tick whatever Use Clock says, at its idle pace
  // (HomeClockCadence). Asked when Home opens, after setHomeMenu().
  virtual bool homeShowsClock(const GfxRenderer& /*renderer*/, Rect /*content*/) const { return false; }
  // The day turned while Home is up, or the clock was set: a theme whose widgets show the day (a
  // calendar, the week's reading) reads what they show for it again, and returns true so Home
  // redraws. Called by HomeActivity on the loop task with the render lock held.
  virtual bool refreshHomeDay(const GfxRenderer& /*renderer*/, Rect /*content*/) { return false; }

  // Home's rows in screen order (HomeGridNav): Up and Down between rows and Left and Right along one
  // on a board with a key for each direction, and the order Up and Down alone step through. None
  // (rowCount 0) for a theme laid out as a list, which Up and Down step through in Home's order.
  virtual HomeGridNav::Grid homeGrid(const GfxRenderer& renderer, Rect content, int shownBooks, int menuCount,
                                     int menuTrailing) const {
    (void)renderer;
    (void)content;
    (void)shownBooks;
    (void)menuCount;
    (void)menuTrailing;
    return {};
  }

  // Return the cover thumbnail sizes this theme needs for its home screen.
  // HomeActivity calls generateThumbBmp() for each pair. Empty = use height-only path.
  virtual std::vector<std::pair<int, int>> getCoverThumbSizes(int coverHeight) const { return {}; }

  // Attempt a full home-screen render from pre-cached state.
  // Return true if the theme handled the render (HomeActivity must not draw anything else).
  // Return false to fall through to the standard slow-path render in HomeActivity.
  virtual bool tryFastHomeRender(GfxRenderer& renderer, const std::vector<RecentBook>& recentBooks, int selectorIndex,
                                 int menuCount, const std::function<std::string(int)>& menuLabel,
                                 const std::function<UIIcon(int)>& menuIcon, const char* hintBtn1, const char* hintBtn2,
                                 const char* hintBtn3, const char* hintBtn4) const {
    return false;
  }

  // Called by readers just before releasing the book object. Themes that cache
  // cover thumbnails can generate them here while the book is still loaded.
  // Only one of epub/xtc/txt will be non-null depending on the reader.
  virtual void onBookWillClose(const std::string& path, Epub* epub, Xtc* xtc, Txt* txt) {}

  // Called when HomeActivity exits. Themes that hold heap-allocated render caches
  // should free them here so the memory is available to child activities.
  virtual void invalidateFrameCache() {}

  // Mark the frame cache stale without freeing it. tryFastHomeRender will
  // rebuild on the next render pass. Multiple dirty marks coalesce into one
  // rebuild — use this instead of invalidateFrameCache() when a cover BMP was
  // just written so back-to-back cover arrivals don't each trigger an SD re-read.
  virtual void markFrameCacheDirty() {}

  // Bytes of lent memory the frame cache would live in instead of the heap; 0 = it keeps none.
  // HomeActivity keeps the secondary framebuffer lent after its cover pass and offers it here: the
  // carousel's one cached frame (49 104 B on the X3, 45 120 B on the X4) is larger than any block
  // Home's heap has while the buffer is resident, so on the heap it never fit.
  virtual size_t frameCacheRegionBytes(const GfxRenderer& /*renderer*/) const { return 0; }
  // Give the frame cache a lent region to live in, or take it back (null). Whatever frame the cache
  // held is dropped either way. Call under the RenderLock: tryFastHomeRender reads the cache on
  // the render task.
  virtual void setFrameCacheRegion(uint8_t* /*region*/, size_t /*bytes*/) {}

  // ---- Shared constants and helpers for battery drawing (used by all themes) ----
  static constexpr int batteryPercentSpacing = 4;
  static void drawBatteryOutline(const GfxRenderer& renderer, int x, int y, int battWidth, int rectHeight);
  static void drawBatteryLightningBolt(const GfxRenderer& renderer, int boltX, int boltY);

  // Footprint actually occupied by drawBatteryLeft(): the icon plus, when shown, the live
  // percentage text. Anything placed to its right (the clock, the title) must reserve this rather
  // than estimate it — a three digit percentage ("100%") is wider than any fixed guess, which is
  // how the clock ended up drawn on top of the battery percentage (issue #214).
  static int statusBarBatteryWidth(const GfxRenderer& renderer, const ThemeMetrics& metrics, bool showPercentage);

  // ---- A header's status line ----
  // The clock starts at `left`, the battery ends at `right`, both at `y`. `sidePadding` is the theme's, before the
  // clock. On a panel with rounded corners (GfxRenderer::getCornerClearance) the ends move in and the board's
  // headerOffsetY moves the line down; on every other board they are the header's own.
  struct HeaderStatusLine {
    int y;
    int left;
    int right;
  };
  static HeaderStatusLine headerStatusLine(const GfxRenderer& renderer, const Rect& header, int sidePadding);

  // ---- A book's cover thumbnail, as every Home theme draws it ----
  // What became of it: drawn, not on the card yet (the Home cover pass has not written it), or
  // nothing to draw (no cover recorded, an unreadable file, or the no-cover marker).
  enum class CoverThumb : uint8_t { Drawn, Pending, Absent };
  // Opens the thumbnail at `thumbPath` (UITheme::getCoverThumbPath()) and hands it to `draw`. An
  // empty path, a book with no cover recorded, is Absent. The 1x1 no-cover marker is never handed
  // over: scaled into a slot it paints a solid block, so it is Absent and the theme draws its own
  // no-cover tile instead.
  static CoverThumb withCoverThumb(const std::string& thumbPath, const std::function<void(Bitmap&)>& draw);
  // "Loading" centred in `box`, where a cover the pass is still making will go.
  static void drawCoverLoading(const GfxRenderer& renderer, Rect box);

  // ---- Texts in a screen's own body, see BodyText.h ----
  // Every status, hint and error a screen draws itself goes through these; a line cap of its own is too small for
  // some language, and a single line has no room on a narrow panel.

  // `text` between the side margins of `area`, its first line at `y`. It is whole while the room from there to the
  // foot of `area` takes it, in a smaller face if it has to. Returns the y below it, where the next line goes.
  static int drawBodyText(const GfxRenderer& renderer, const Rect& area, int y, const char* text,
                          const BodyText::Style& style = {});
  // The two halves of it, for a screen that places a text by its height: fitted to `height`, then drawn.
  static BodyText::Fitted fitBodyText(const GfxRenderer& renderer, const Rect& area, const char* text, int height,
                                      const BodyText::Style& style = {});
  static int drawFittedText(const GfxRenderer& renderer, const Rect& area, int y, const BodyText::Fitted& text,
                            const BodyText::Style& style = {});

  // The bare title of a screen over the book (HeaderLayout::overlayTitleY), whose body starts right below its line: one
  // that does not fit goes down a face, and then takes two lines, upwards.
  static void drawOverlayTitle(const GfxRenderer& renderer, const Rect& content, const char* title);

  // A bold label and its value, UI_10, across `area`: side by side with the value from `valueX`, or where either is
  // too wide for its column the value below its label, both across all of `area`. An empty label takes no line.
  static BodyText::Row fitBodyRow(const GfxRenderer& renderer, const Rect& area, int valueX, const char* label,
                                  const char* value);
  static void drawBodyRow(const GfxRenderer& renderer, const Rect& area, int valueX, int y, const BodyText::Row& row);

 protected:
  // The floors the default homeLayout() shrinks to before the menu rows lose height.
  struct StackedHomeRules {
    int minTileHeight;
    int minGap;
  };
  virtual StackedHomeRules stackedHomeRules() const { return {280, 2}; }
  // The cover thumbnail height for a stacked tile this tall. It goes into the thumbnail's
  // filename, so the theme that draws the cover and the cover pass must agree on it.
  virtual int stackedCoverHeight(const int tileHeight) const { return tileHeight > 120 ? tileHeight : 120; }

  // Up/down triangles marking that the list continues past the visible rows. Used by themes
  // without a scroll bar.
  static void drawListOverflowArrows(const GfxRenderer& renderer, Rect rect);

  // Ships the frame a drawPopup() override just composed, blocking or not, or leaves it to the
  // caller (PopupShip::Caller). One place so the two popup looks cannot drift on the part that
  // isn't a look at all.
  static void shipPopup(const GfxRenderer& renderer, PopupShip ship);
  // The frame on the panel into the write buffer for a popup over it, where the display knows it
  // (GfxRenderer::restoreDisplayedFrame). Where it does not, the popup draws over the write buffer as it stands, and a
  // debug line names it: the old sync copied the secondary all the same, which after a lend came back without a word
  // was the write buffer's frame of that moment, not the panel's. Not the screen's own redraw, as the manager's
  // routine asks for: a popup is drawn from the middle of the screen's own work.
  static void overlayOnDisplayedFrame(const GfxRenderer& renderer, const char* what);

  // A popup message too wide for one line wraps to this many lines (each theme's drawPopup()), the last one cut short
  // when more is left. The box has to stay on the panel, or it loses its frame and both ends of the message.
  static constexpr int POPUP_MAX_LINES = 4;
  // The lines a popup draws `message` in (UI_12, bold or regular), each no wider than `maxWidth`, and the widest one's
  // width. Never empty.
  static std::vector<std::string> popupLines(const GfxRenderer& renderer, const char* message, int maxWidth, bool bold,
                                             int& widest);

  // ---- Hint box sizing, shared by every drawButtonHints() / drawSideButtonHints() ----
  // See HintLayout.h for the rule: a box grows to fit its label, then the label shrinks, then
  // it is clipped.

  // Width of `label` in `fontId`; 0 for a null or empty label, which needs no room.
  static int hintLabelWidth(const GfxRenderer& renderer, int fontId, const char* label);
  // `label` fitted to `maxWidth`: in `fontId` if it fits, else the default-size face, clipped
  // only if even that will not fit. A whole word a size smaller is still the word, where
  // "Down..." is a guess at which of Down and Download the button means.
  struct FittedHintLabel {
    int fontId;
    std::string text;
  };
  static FittedHintLabel fitHintLabel(const GfxRenderer& renderer, int fontId, const char* label, int maxWidth);

  // A short message on a card `maxWidth` wide, the empty recent-book card's: in `fontId` when it
  // fits on one line, else in `smallerFontId`, wrapped over at most `maxLines` lines when even that
  // does not. A translation can run well past the English the card was drawn around.
  struct FittedMessage {
    int fontId;
    std::vector<std::string> lines;
  };
  static FittedMessage fitMessage(const GfxRenderer& renderer, const char* text, int fontId, int smallerFontId,
                                  int maxWidth, int maxLines, bool bold = false);

  // Where each bottom box goes and how wide it is: as wide as its label needs in `fontId`, up to
  // a fair quarter of the panel, laid out around the `tuned` positions. Empty labels keep `base`.
  static void layOutButtonHints(const GfxRenderer& renderer, int fontId, int base, const int (&tuned)[4],
                                const char* const (&labels)[4], int (&x)[4], int (&width)[4]);

  // The stretch of the side column the side boxes may grow into, in panel coordinates. Call it
  // BEFORE forcing the draw into the panel frame: where the header lies depends on the live
  // orientation.
  static HintLayout::Span sideHintSpan(const GfxRenderer& renderer);
  // Length the longer of the two side labels needs in `fontId`, padding included.
  static int sideHintNeededLength(const GfxRenderer& renderer, int fontId, const char* upLabel, const char* downLabel);
};
