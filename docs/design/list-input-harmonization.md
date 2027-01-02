# One button scheme for every list — design

> **Status.** Implemented for the `MenuListActivity`, `UiListActivity` and `TabbedUiListActivity`
> families and the OPDS catalog and format picker (issue #374; PRs #383 to #387 and #392). Screens
> that still use their own input or `drawList` are tracked in
> `docs/future_work/list-input-harmonization.md`. Section 1 is the normative scheme: code cites it
> by rule number (R1 to R9), so the numbering stays. Rendering moved onto FreeInkUI's `list()`
> wherever that brings a functional or memory benefit (section 2b).

## Problem

There are about 36 list screens and five ways of binding buttons to them. The same physical
button means different things depending on which base class a screen happens to use:

| Pattern | Screens | Up / Down | Left / Right | Hold |
|---|---|---|---|---|
| `ButtonNavigator::onNextList` default | `MenuListActivity` family, chapter/TOC lists, OPDS format picker, 8 older settings/network screens | step | page | Up/Down 1.5 s → ends; Left/Right repeat page |
| Step-only navigator + own actions | Bookmarks, Starred pages, Wi-Fi, OPDS catalog, file browser | step | Rename/Delete, Forget/Rescan, Search/Info, Options | per screen |
| `UiListActivity` base | Enum, Font, Dictionary, Keyboard-layout, Language pickers | step (on release) | step | any arrow 0.5 s → repeat page |
| `TabbedUiListActivity` | Settings, reader menu | step | step | any arrow → switch tab |
| Hand-rolled | Footnotes, KOReader sync result, Home list, … | varies | varies | varies |

What that costs the reader:

- **Labels lie.** About a dozen screens label front Left/Right "Up"/"Down" while those buttons
  page once the list is longer than a screen; OPDS labelled them "Up"/"Down" while they did nothing (#374); the file context menu
  pages under blank labels, which on touch boards makes the boxes untappable.
- **"Page" is not a page.** Eight screens pass no page size and page by a hard-coded 10 rows,
  snapped to multiples of 10, while the theme draws 15–22 rows; a "page" often stays on the
  same screen.
- **Holds are unreachable by touch.** Every hold feature reads the global held time
  (`MappedInputManager::getHeldTime`), which an injected press never sets, so a long tap on a
  hint box — the only way to hold Left/Right/Back/Confirm on the X4 Pro and the T5S3 — triggers
  none of them.
- **A 300 ms lag on every Left/Right press outside the reader.** The default double-press
  bindings on Left/Right (`PAGE_BACK_10` / `PAGE_FORWARD_10`) are reader-scoped, but
  `ButtonEventManager::hasDoubleAction` still makes every Short wait out the double window, and
  two quick presses become a `Double` that lists ignore — the file browser pages zero times.
- **A swipe fires actions.** `ActivityManager::dispatchListSwipe` injects a raw Left/Right press
  because no screen overrides `Activity::pageList()`. On Bookmarks and Starred pages a swipe up
  **deletes the selected entry without confirmation**; on Wi-Fi it rescans, on OPDS it opens
  Info or Search, on the button-remap wizard it is captured as an assignment.
- **The OPDS catalog cannot page at all**, though a feed holds up to 2000 entries.
- **Unlocked render-state writes.** `MenuListActivity::handleNavigation` calls `nav.follow()`
  and the file browser writes `nav.top` from the loop task; `ListNav` documents both as
  render-owned.

The device matrix the scheme has to serve:

| | X3 / X4 | X4 Pro | LilyGo T5S3 |
|---|---|---|---|
| Up / Down | physical | physical | Down physical; **no Up** |
| Left / Right | physical | hint boxes only | hint boxes only |
| Back / Confirm | physical | Home key: hold / tap; hint boxes | Home key: hold / tap; hint boxes |
| Hold of Left/Right/Back/Confirm | physical | hint-box long tap only | hint-box long tap only |
| Touch | — | yes | yes |

## Goals

1. One button scheme for every single-column selectable list, identical across screens.
2. Hint labels generated from the same declaration as the behaviour, so they cannot drift.
3. Every action reachable on every board: by physical key on X3/X4, by hint-box tap or long
   tap on the X4 Pro and the T5S3.
4. One input implementation for lists (`ListGrammar` + `ListController`) in place of five.
5. The user guide describes the scheme once and every screen that changed.
6. One row renderer: every list drawn by FreeInkUI's `list()` where that brings a functional or
   memory benefit, with the legacy `drawList` implementations deleted.
7. Less divergence from upstream crosspoint-reader: a screen upstream already draws with FUI is
   ported from upstream rather than re-invented.
8. The series ends with less flash than `master` had before it started.

## Non-goals

- **Upstream's input model.** Upstream's list bases step on the press edge, page on any held
  arrow with wrap-around, open a row on the first tap and draw no hint boxes on touch boards.
  That conflicts with §1 by design (the T5S3 is not in upstream's model), so their input code
  is not adopted; only their rendering is (§2b).
- **Two-dimensional screens** keep geometric arrows: the file browser's cover grid, the Home
  carousel layout, the keyboard, the dictionary word selector, the Wi-Fi yes/no prompts, value
  pickers (slider, printed-page input). The full list with reasons is in §3.
- **The SDK.** No FreeInkUI change. Our pin's `libs/ui` is byte-identical to upstream's
  (checked 2026-10-04: ours `c6e1d2b`, upstream `aef1a6c`), which is what lets upstream's FUI
  screens port without an SDK bump; adding SDK features would end that.
- **Reader controls** (page turns, chapter skip) and the global button-action settings keep
  their current meaning.
- **Delete without confirmation** on Bookmarks and Starred pages is a separate issue. This
  design removes the swipe that triggers it by accident; it does not add a confirmation.

## Design

### 1. The scheme (normative)

| Button | Short press | Long press (1 s) |
|---|---|---|
| **Up / Down** | step one row; two quick taps jump a page | first / last selectable row; **on tabbed lists**, previous / next tab |
| **Left / Right** | step one row (**default pair**), or the screen's **declared pair** | page back / forward; repeats every 500 ms while still held |
| **Confirm** | open / select | the screen's second action if declared, otherwise the same as short |
| **Back** | the screen's back | Home |

Home never discards a change: a screen whose Back commits something goes Home through its own way
out (Settings saves; the reader menu runs its Go Home action), and while a book is open below the
list, or on the file options menu, a long Back is Back.

| Touch | Effect |
|---|---|
| Tap a row | point-then-confirm via `ListRowTap`, unchanged |
| Swipe up / down over the list | page forward / back — the same page as a long Left/Right, selection included, called directly, never as an injected button |
| Tap / long tap a hint box | the same as a short / long press of that button (unchanged mechanism) |

Rules:

- **R1 — Step** moves to the next/previous selectable row and wraps at the ends, as today.
- **R2 — The declared pair.** A screen may replace the short Left/Right pair, as a unit, with
  `none / action`, `action / none` or `action / action`. Declaring either side overloads the
  pair: **neither side steps any more**. The declaration is made once per screen; an action
  that does not apply to the selected row or the current feed (no search link, a folder rather
  than a book, an unsaved network) makes that side **none** for the moment — it never falls
  back to stepping. A button therefore never changes between moving and acting as the
  selection moves.
- **R3 — Page is a screenful.** The render publishes the window it drew: its top row and how
  many rows it drew. A page turn moves the screen by the window the last render drew (forward:
  the new screen starts with the first row below it; back: one window above it), never past the
  ends of the list, and the selection keeps its line on the screen. Where the rows above are taller
  and fewer of them fit, the render moves the screen down until it reaches the row above the old one
  (`ListViewport::moved()`), and a selection left above it goes to the first row. Where the screen cannot move
  any further, the selection goes to the first / last row. From a selection outside the window
  (the window is a render old) the page is measured from the selection, which lands on the new
  top row. A header the selection lands on is passed over to the next selectable row, else the
  nearest one before it. A header directly above the new top opens the new screen. Rows may
  differ in height (wrapped titles, touch row heights), so a window is whatever was drawn, not a
  fixed count. A screen that lays rows out a page at a time (OPDS) pages between page
  boundaries, and a tab bar above the rows is not a line of the page. Hold-repeat needs the
  live key level, so on the X4 Pro and the T5S3 a long tap pages once.
  (Revised after X4 testing: the selection used to land on the new screen's top row.)
- **R4 — Long Up / Down** jumps to the first / last selectable row. On a tabbed list (Settings,
  reader menu, Reading Stats' book list) it switches to the previous / next tab instead, wrapping;
  tabbed lists use the default Left/Right pair. Where Left, Right, Up and Down are keys of their own
  (`HalCapabilities::hasFourDirectionKeys()`: the X3, X4 and X4 Classic), the default pair of a
  tabbed list switches tabs too: a short Left / Right is the previous / next tab, opening where it
  was left as a long Up/Down does, and a double press moves two tabs. Stepping with Left/Right there
  only repeated Up/Down, and another tab meant climbing back to the bar first (#1174). Long
  Left/Right still page. On the other boards Left/Right are hint boxes on a touch screen, a tab is
  one tap away, and the pair keeps stepping.
- **R5 — Events, not levels.** All six buttons act on `ButtonEventManager` events: Short at
  release, Long while held at `LONG_PRESS_MS` (1 s). Each event carries the time its key went
  down on the sampler's clock (`ButtonEvent::pressMs`). This is lossless (events are classified
  from the sampler's edge queue) and treats a physical key and an injected long tap
  identically. The jump to the ends moves from 1.5 s to 1 s.
- **R5a — Double-tap Up/Down pages.** Two taps of the same Up/Down key whose presses land
  within `DOUBLE_WINDOW_MS` (300 ms) jump a page, as `ButtonNavigator` did on `master`. The
  first tap steps at once (single steps never wait); the second undoes that step and pages from
  where the pair started, so the pair moves exactly one page. On a list that fits one page the
  two taps stay two steps. The window is measured between the presses, not between the loop
  ticks that handle them, so a redraw between the taps does not break the pair. A `Double`
  event (only when a double action is bound to the page-turn keys and falls through) is the
  same double-tap; elsewhere a `Double` counts as one press (an action, Confirm, Back) or as
  two steps on the default Left/Right pair.
- **R6 — No needless double-press wait.** `ButtonEventManager::hasDoubleAction(btn)` returns
  false when the key's configured double action is reader-scoped
  (`CrossPointSettings::isReaderScopedAction`) and the screen on top does not take it
  (`ActivityManager::currentTakesButtonAction`: the reader, or a screen that opts in). That
  lookup is injected (a function pointer set from `main.cpp`), so the button manager does not
  depend on `ActivityManager`.
- **R7 — Global bindings win.** An event consumed by a user-bound global action never reaches
  the list (existing behaviour of the dispatch in `main.cpp`). So a user who binds a global
  action to long Left loses hold-to-page on lists; documented, not worked around.
- **R8 — Labels.** Resolved through `MappedInputManager::mapHints`, so they follow the
  orientation:
  - Front Left / Right: the page glyph first, then the short-press label —
    `« Up` / `» Down` (default pair), `« Display` / `» Controls` (the tabs a tab-switching pair
    goes to, R4), `« Search` / `» Info` (declared), `«` / `»` alone for a side that is none at the
    moment. Hint boxes truncate at the end ("Downlo…"), so the glyph
    goes first to survive long and translated labels. «/» consistently means "hold to page".
  - Side Up / Down: `Up` / `Down`, **drawn and active on every list**, so a none front box
    never leaves the T5S3 without a way to step. List content rects reserve the side gutter.
  - Confirm and Back: the screen's labels (Open, Select, Download, Home, …).
- **R9 — Known limitation.** Up/Down are the same physical keys as PageBack/PageForward. A
  user-bound global *Short* action on PageBack/PageForward and the list step both act on one
  press. Rare configuration; documented only.

### 2. Architecture

```
ButtonEventManager ──events──▶ ListController ──command──▶ screen callbacks
                                  │   ▲                      (activate, back, actions)
                                  ▼   │
                              ListGrammar (pure)  ◀── declaration + list state
                                  │
                                  └──▶ hint labels ──▶ mapHints ──▶ GUI.drawButtonHints /
                                                                  drawSideButtonHints
touch: dispatchListTap ─▶ selectListRow ─▶ ListController::tapRow
       dispatchListSwipe ─▶ pageList     ─▶ ListController::page
```

**`ListGrammar`** (`src/util/ListGrammar.{h,cpp}`) — pure logic, no Arduino, no hardware. It reads
a `Shape` (the declaration reduced to what the rules use) and an `Availability` (whether each declared
action applies to the selected row), which the controller derives from the declaration and the host.

- `Result commandFor(Key, Press, const Shape&, const Availability&)` returns a `Command` —
  `StepPrev`, `StepNext`, `PagePrev`, `PageNext`, `First`, `Last`, `TabPrev`, `TabNext`,
  `Activate`, `ActivateLong`, `Back`, `Home`, `LeftAction`, `RightAction` or `None` — and how many
  times to apply it (a `Double` on the default pair is two steps, or two tabs).
- `Labels labelsFor(const Shape&, const Availability&)` says what each front Left/Right box shows
  after its page glyph (`FrontLabel`: the step label, the declared action, the tab it goes to, or the
  glyph alone). The controller composes the six labels from it, taking a tab's name from
  `ListHost::listTabLabel()`.
- Row arithmetic over `Rows` (row count, the drawn window, lead positions such as a tab bar, an
  optional selectable predicate): `step`, `page` (the row to select and the new top, R3), `first`,
  `last`, `fitsOnePage`, and `completesDoubleTap` (R5a). Replaces the list half of
  `ButtonNavigator`'s static helpers.
- Both outputs derive from the one shape; host tests pin them together.

**`ListDeclaration`** — what a screen states once, as a `static constexpr` value:

```cpp
struct ListAction {
  bool declared;                                 // short Left/Right runs a screen action
  StrId label;                                   // short-press label, e.g. STR_SEARCH
};
struct ListDeclaration {
  ListAction left;                               // neither declared = default pair (step)
  ListAction right;
  bool confirmLong;                              // long Confirm has an action of its own
  bool tabbed;                                   // long Up/Down switch tabs
  bool leftRightSwitchTabs;                      // ...and, on a tabbed list, short Left/Right (R4)
};
```

The screen implements the virtual `ListHost` interface rather than registering function-pointer
slots with a `ctx`: `listCount`, `listWindow`, `listLeadPositions`, `listPagesAligned`,
`listSelectable`, `listActionAvailable`, `listSelected`, `listSelect`, `listShowPage(row, top)`,
`onListActivate(row, longPress)`, `onListBack`, `onListHome`, `onListAction`, `onListTab` and
`onListOtherEvent`. A screen with two lists gives
each its own host. A virtual interface costs one vtable pointer, not a `std::function` (heap
discipline).

**List state** — per tick, the controller asks the host for the row count, the window its last
render drew (top row and row count), the selectable predicate, and whether each declared action is
available on the selected row. `listWindow()` returns what the screen's last render published: it
is called on the loop task, and the renderer's live orientation must not be measured there.

**`ListController`** (`src/activities/ListController.{h,cpp}`) — a member of each list screen,
not a base class.

- `update()`, called from the screen's `loop()`: the **only** consumer of button events on a
  list screen. Walks the pending events, maps each through `ListGrammar`, applies movement, runs
  callbacks, and stops at the first event the screen acts on, leaving later presses for the next
  tick. Every state of a list screen must therefore read events, never levels. Matches Up/Down and
  discards their PageBack/PageForward alias events. Events the grammar does not use go to the
  host's `onListOtherEvent` (meant for Power on Footnotes, once that screen moves).
- Hold-repeat for Left/Right paging after a Long, while `isPressed` stays true.
- `page(int dir)` for swipes, `tapRow(int row)` for row taps (wraps `ListRowTap`).
- `drawHints(renderer, backLabel, confirmLabel)` composes the labels into stack buffers per call
  (no allocation per render) and draws both strips.
- Selection access: the host owns the selection (`listSelected()` / `listSelect()`); a page turn
  asks it to show a page (`listShowPage(row, top)`, which takes the RenderLock to set
  `ListNav::top`). The loop task never writes render-owned `ListNav` fields otherwise.
- Under 100 bytes per instance.

**Base classes.** `UiListActivity` holds one `ListController` and hosts it through a private
adapter (`ControllerHost`) over position hooks (`positionCount`, `selectPosition`,
`activatePosition`, `backFromPosition`, `homeFromList`, `switchTab`, …); a subclass passes its
`ListDeclaration` to the constructor. `MenuListActivity` and `TabbedUiListActivity` derive from it
and inherit the controller; `TabbedUiListActivity` declares `tabbed` and makes its tab bar
position 0, a lead position above the rows. `UiListActivity::navigateButtons()` is one call to the
controller. The file browser still overrides it with its own `ButtonNavigator` loop; moving it onto
a declaration is open (`docs/future_work/list-input-harmonization.md`).

**Touch hooks.** On a screen that draws its own rows (the OPDS catalog and format picker),
`ListController` backs `Activity::selectListRow` (`tapRow`) and `Activity::pageList` (`page`).
`UiListActivity` takes row taps through FreeInkUI's row action and `ListRowTap`, and sends a swipe
to `ListController::page` from its own loop, so it pages the selection like every other list
instead of scrolling the viewport. Once every list screen pages through its controller, the
injected-button fallback in `dispatchListSwipe` is deleted.

**`ButtonNavigator`.** Its list functions (`onNextList` / `onPreviousList`, `onListNav`,
`onListPageNav`, the press-log double-tap logic) are deleted once the last list has moved.
`onPressAndContinuous` and friends stay for the slider, keyboard and frontlight panel.

### 2b. Rendering on `fui::list` (hybrid with upstream)

**Rule.** A list moves its row drawing onto FreeInkUI's `list()` + `ListNav` when that brings a
functional benefit (touch rows, wrapping, one paging model) or a memory benefit (less flash or
heap). Its input always goes through `ListController` (§2); upstream's input code is not taken.

**Source of the render code.** Where upstream crosspoint-reader already draws a screen with FUI,
that screen's row building is ported from upstream, attributed per the repo's porting convention
(source comment and commit message; `Co-authored-by` only where the result is mainly theirs).
Where upstream has no FUI version, the screen follows the closest upstream pattern. Home's list
layout stays drawn by the theme (a themed launcher; no memory benefit), with buttons through the
controller. The Home carousel, cover grid, keyboard and dictionary word select are not lists.

**No SDK additions; follow upstream's workarounds instead,** with one exception:
- Chapter levels are indented with `fui::ListItem::indent` (SDK `5bd4a0a`), not with leading spaces
  in the label as upstream does. Our rows wrap to two lines, and both wrapping paths drop leading
  spaces, so a wrapped sub-chapter would land on the left margin and read as a top-level entry
  (#582).
- The Lyra "value pill" (`highlightValue`) is dropped; values draw in FUI's normal value slot.
- A page turn's top and selection (R3) are applied app-side under `RenderLock` (setting
  `ListNav::top` and requesting the selection; the build's follow then scrolls the least it must
  to keep the selection visible), as both file browsers already do; the input task never writes
  render-owned fields without the lock.

**Rows on demand.** A migrated screen supplies rows through `ListProps::rowProvider` rather than
a materialized window of `ListItem`s and `std::string`s, so an open list does not hold ~2–3 KB
of row copies on the heap. A small fixed list (≤ a dozen rows, e.g. a settings submenu) may
keep a materialized array where that is simpler and no larger.

**Borrowed from upstream:** per-tab selection memory for tabbed lists (one `ListNav` per tab,
as upstream's `UiTabListActivity`), the `onRowLongPress` hook, `rowProvider` usage as in their
file browser.

**Deleted once the last caller moves:** `BaseTheme::drawList` and `LyraTheme::drawList` with
their `std::function` row callbacks. The `ListTouchBand` path stays while the Home carousel
records a band.

**Tap flash.** FreeInkUI paints a tapped row gray in the refresh that shows the result
(`FreeInkApp::route()`), so rows on `fui::list` acknowledge a tap with nothing more. A screen that
draws its own rows and records a `ListTouchBand` gets only the selection repaint
(`ActivityManager::dispatchListTap()`). A flash of its own for that path, a partial refresh bounded
to the row, was ruled out: the SDK primitive it would have used, `ListNav::rowRectFor()`, was removed
upstream, and a windowed refresh on the SSD1677 and UC8279 costs nearly as much as a full one
(measurements in `docs/future_work/display-and-refresh.md`, "Windowed refresh"). Such a screen gets
the flash by moving its rows onto `fui::list`.

**Viewport.** `ListNav`'s own follow keeps the selection visible while stepping; paging (R3)
sets the top explicitly. The render publishes the drawn window for the input side (a
render-published atomic, never a loop-task measurement — see `listWindow()` in §2).

### 3. Screen mapping

| Screen | Left / Right short | Long Confirm | Notes |
|---|---|---|---|
| `MenuListActivity` family: file context menu, Home "More", settings submenus, clock, quick overrides, KOReader settings, weather menu | default | — | |
| Pickers: Enum, Font, Dictionary, Keyboard layouts, Language | default | — | |
| Settings, reader menu, reading-stats book list | default; on the X3, X4 and X4 Classic previous / next tab | — | `tabbed`; `leftRightSwitchTabs` from `hasFourDirectionKeys()` |
| OPDS server list, OPDS settings, network mode, status bar, font download, finished book, weather city results | default | — | |
| Chapter / TOC lists (EPUB, Markdown, XTC), footnotes, KOReader sync result | default; a contents that folds (`TocOutline`): Collapse / Expand | — | footnotes: Power via `onListOtherEvent` |
| OPDS format picker | default | — | |
| **OPDS catalog** | Search (feed has a search link) / Info (book selected) | — | closes #374; gains paging |
| **Bookmarks, Starred pages** | Rename / Delete | — | |
| **Wi-Fi networks** | Options (saved network; opens the forget prompt) / Rescan | — | |
| **File browser**, list views | none / Options | KOReader pull, then open (Books mode) | Back: parent folder; in the Library `tabbed` (long Up/Down already switch tabs); cover grid out of scope |
| **File browser**, folder picker | New folder / Move here | — | |
| Home, list layout | default | — | buttons only; rows stay drawn by the theme (§2b) |

The rows for the screens still on their own input (Bookmarks, Starred pages, Wi-Fi, the file browser,
Home's list layout, the chapter lists) are the target scheme. Which screens remain is in
`docs/future_work/list-input-harmonization.md`.

Not lists, so outside this design:

| Screen | Why |
|---|---|
| Home carousel layout, file-browser cover grid | 2-D grids: Left/Right move within a row, Up/Down between rows |
| Keyboard, dictionary word selection | 2-D cursors (key grid, words on a page) |
| Wi-Fi save / forget prompts, confirmation dialog | horizontal 2–3-button dialogs |
| Frontlight panel, slider picker, printed-page input | value pickers: Left/Right change a value |
| Dictionary definition, system information, button / gesture overviews, book info, reading-stats dashboard | read-only pagers; nothing is selected |

### 4. Testing

- **Host (new `test/list_grammar/`):** every button × press type × declaration shape (default,
  none/action, action/none, action/action, tabbed, long-Confirm) × list shape (empty, one page,
  several pages, selectable predicate with headers at the ends) → expected command **and**
  expected labels. Index arithmetic: wrap on step, clamp on page, paging by the drawn window, first/last
  selectable.
- **Host:** R6 — the double-wait decision is the pure `doubleActionNeedsWait`
  (`src/util/DoubleActionWait.h`, `test/double_action_wait/`), since `ButtonEventManager` does not
  run in the host suite.
- **Device:** a checklist per screen touched. X3 / X4: short and long on all six buttons,
  hold-repeat paging. T5S3 / X4 Pro: hint-box tap and long tap, side boxes, swipe, row tap. Lists
  opened from the reader (chapter list, reader menu, quick overrides) in portrait and both landscapes.

### 5. Costs

- **Heap.** No `std::function`; labels composed in stack buffers per draw; under 100 bytes per
  controller; nothing allocated per tick or per render; rows built on demand (`rowProvider`) rather
  than held in per-screen windows.
- **Flash.** The C3 partition is about 95 % full, so each step of the series had to be
  flash-negative or name what it bought instead.
