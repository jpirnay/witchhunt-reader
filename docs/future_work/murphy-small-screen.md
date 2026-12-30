# Murphy M3: fixed sizes that assume a bigger panel

Audit of the Murphy port, 2026-11-03. The M3 is a 416x240 panel with four-level gray
([grayscale-aa-rendering.md](../grayscale-aa-rendering.md#murphy-m3-gray-and-its-bw-waveforms)); the UI runs Portrait,
so the logical screen is 240x416. **P** = Portrait 240x416, **L** = Landscape 416x240. Paths are relative to the repo
root.

**Status.** The audit's root causes R1-R5, R8 and R10 are fixed and were checked on the panel, with the slider, the
cover grid (six items a page, c247ba86c) and Calibre's layout. R1 is the compact theme metrics (`forPanel()` in
`BaseTheme.h`, switched by `PanelMetrics.h`) and R2-R3 the hint strips, both 2910c82ff; R8 is the screens laid out at
absolute positions (21cdf87f7); long text (7db7d086d) and the keyboard (4f63bb36f) were fixed in the same round. Fixed
but never seen on the panel: the reader defaults (they only apply to a fresh settings file), Carousel leaving the theme
list, the Finished Book and OTA text bounds, Weather's moon line, and Calibre's upload bar. How a compact panel is handled, and what was accepted as it is, is in
[board-support.md](../contributing/board-support.md#gotchas).

The tables below keep only the rows still open. Their pixel figures are arithmetic from the code before the compact
metrics, so they are out of date: check a row against the panel before acting on it. Text widths ignore kerning, and of
the translations only de, fr and ru were measured. Not audited at all: EPUB CSS absolute margins and table cell
minimums on a 230 px column, the TXT and Markdown body layout beyond its constants, and the SDK components
`publication-page.h`, `cover-grid.h`, `sheet.h` and `tile-grid.h` (grepped only). The QR pages
(`CrossPointWebServerActivity`, `WifiSelectionActivity`) have their own compact layout (`PanelMetrics`,
`QrUtils::compactSpacing()`) and are not covered here: the full layout puts text beside the code, and
`http://crosspoint.local/` does not fit next to a code in 240 px.

**Open, most useful first:**
- XTC: a page encoded for another panel is cropped (`XtcReaderActivity::renderPage`, and
  `drawCurrentPageToBuffer` for the sleep overlay: the source is clamped to the display, so 480x800 shows its top-left
  quarter). Needs a 2:1 reduction and a test file.
- KOReader Sync's comparison screen (`KOReaderSyncActivity`) was reflowed (21cdf87f7) but never seen: it needs
  credentials and a server. Its arithmetic fits in both orientations.
- Reading Stats book detail in landscape overflows (`ReadingStatsBookDetailActivity::render`; the same screen at the
  Large UI font is in [screen-layout.md](screen-layout.md), fix both together), and `QrDisplayActivity` in landscape
  forces a large payload to 1 px modules (`QrUtils::drawQrCode`).
- Button Actions Overview lists all 7 keys, some of which Murphy does not have (`kButtonRows` in
  `ButtonActionsOverviewActivity.cpp`).

The texts a screen draws into its own body wrap in the room there is and go down a face before they are cut
(`GUI.drawBodyText()`, `BodyText.h`), and so do the popups and the questions (`ConfirmDialog.h`); a header's title goes
down a face too. List rows and tab bars give a text room as `UiTextRoom.h` says: a value goes below its label, a long
tab takes room from the short ones, then a face down. `BodyTextTest` takes the texts from the sources,
`ConfirmDialogTest` lists the questions, `ListLabelsTest` has the settings rows and the tabs; all measure every
translation at every size. Still cut:
- The longest titles at the Large size ("Netzwerknamen eingeben (SSID)"): 63 across all languages. Two small lines have
  no room in the 52 px header. In Classic, where the title stands between the clock and the battery, more of them, at
  Normal too.
- The labels of the button hints, where all four are long: a box takes the room its neighbours leave, and the arrow
  before a word goes ("« Zurück") before a letter is cut. Left on the Murphy: 134 of 7,256 strips over all languages
  (`HintLabelsTest`).
- The Wi-Fi list's subtitle beside its title.

A background build on the S3 boards still gives way to a render, although the PSRAM arena it builds in holds nothing
the page needs: in [reader-priority-scheme.md](reader-priority-scheme.md), "A page turn on an S3 board discards
Background-B's live build".

## Ground rules

**Which screens can be landscape at all.** Only these: the readers and whatever opens over them (reader menu, chapter
and footnote lists, percent slider, printed-page input, dictionary, starred pages, quick overrides, QR, keyboard, book
info, book stats), plus two screens that force it: Weather (`WeatherActivity::onEnter`) and Button Actions Overview
(`ButtonActionsOverviewActivity::onEnter`). Everything else runs in Portrait (`EpubReaderActivity::onExit` restores
it), so "L" does not apply to Home, Settings, Library, network, OPDS. `KOReaderSyncActivity` replaces the reader, so it
is Portrait too.

**Fonts on Murphy.** Measured from the generated glyph tables (advances only, kerning ignored, so widths are slightly
high). The point sizes are at 150 DPI, so these are bigger than the names suggest.

| Slot | Face | Line height | Average px/char (en) | Chars across 240 |
|---|---|---|---|---|
| SMALL_FONT_ID | notosans_6 | 17 | 6.1 | 39 |
| UI_10_FONT_ID | inter_ui_8 | 20 | 8.2 (bold 8.4) | 29 |
| UI_12_FONT_ID | inter_ui_10 | 25 | 10.2 (bold 10.4) | 23 |

Content rects come from `UITheme::getContentRect` with the compact metrics.

## Root cause left: Home (R6)

Since #890 the default theme is Lyra Tiles, which is sized for the compact panel and was checked on the Murphy
(`lyra/HomeTilesLayout.h`); what follows concerns Lyra and Classic when a reader picks them. There Home is laid out as
a fixed tile plus a fixed menu, with floors that exceed the panel: the theme's `homeLayout()` and
`stackedHomeRules()` (`BaseTheme.h`; before the move, `CLASSIC_MIN_RECENT_TILE_HEIGHT` and `computeHomeScreenLayout`
in `HomeActivity.cpp`),
`LyraTheme::drawRecentBookCover` and `LyraTheme::drawButtonMenu`, `BaseTheme::drawRecentBookCover` and
`BaseTheme::drawButtonMenu`. The compact metrics
fix most of the menu (`forPanel()` caps `menuRowHeight` at 36); the card still needs a narrow-column path (the Home
rows below).

## Theme chrome, shared drawing

| Sev | Where | Constant / expression | What happens at 240x416 / 416x240 | Fix |
|---|---|---|---|---|
| S2 | `BaseTheme::drawList` | `- (rowValue != nullptr ? 60 : 0)`, value drawn untruncated | Classic: row text 97 px at width 202, and a value over 60 px overprints the title. | Local: truncate the value |
| S3 | `maxListValueWidth` in `LyraTheme.cpp` (`LyraTheme::drawList`, which Carousel uses too since #891) | `= 200` | Larger than the whole row text area (183 at 240). A value over about 170 px drives `rowTextWidth` <= 0, `truncatedText` returns "", and the title disappears. Only `ButtonRemapActivity` and Wi-Fi pass values, and remap's are short, so low exposure today. | Local: `min(200, rect.width/2)` |

## Home

With Lyra or Classic picked, the menu on Murphy is 5 rows (Library, Stats, File Transfer, Weather, Settings), 6 with
bookmarks: `useWeather` and every `show*OnHome` default to 1 (`CrossPointSettings.h`). Simulated from
`computeHomeScreenLayout` + `drawButtonMenu`, before the compact metrics and before the layout moved into the themes
(`BaseTheme::homeLayout()`), so the Classic row needs one look on the panel before anyone acts on it:

| Theme | Entries | Tile | Menu height | Row height |
|---|---|---|---|---|
| Lyra | 4 / 5 / 6 | 170 | 146 | 36 / 29 / 24 |
| Classic | 4 / 5 / 6 | 280 | 54 | 13 / 10 / 9 |

| Sev | Where | Constant / expression | What happens at 240x416 | Fix |
|---|---|---|---|---|
| S2 | `LyraTheme::drawRecentBookCover` | `coverWidth = coverHeight * 3 / 5` = 92, `textWidth = 200-16-16-92` = 76 | Text column is x=136..212, 76 px: about 7 title chars a line. The status line is truncated since 7db7d086d. | Below a column minimum put the status and history under the cover or shrink the cover. R6 |
| S1 | Classic's tile floor (`BaseTheme::stackedHomeRules()`, once `CLASSIC_MIN_RECENT_TILE_HEIGHT`), `BaseTheme::drawRecentBookCover` | `= 280` | Menu gets 54 px, rows 9-13 px with 20 px text: labels overprint each other and are unreadable. | Lower floor. R6 |

## FreeInkUI widgets as the firmware calls them

| Sev | Where | Constant / expression | What happens at 240x416 / 416x240 | Fix |
|---|---|---|---|---|
| S3 | `GfxRendererTarget::text` in the SDK, drawing `ConfirmDialog`'s message | `wrappedText()` breaks at spaces only, `measureWrappedText()` inside words too | Every board: a file name without spaces that is wider than the panel is one line with an ellipsis, in room kept for the lines it was measured at. | SDK: break a word wider than the line, as `layoutText()` does |

## Settings-side activities

| Sev | Where | Constant / expression | What happens at 240x416 / 416x240 | Fix |
|---|---|---|---|---|
| S1 | `ReadingStatsBookDetailActivity::render` | cards stacked, only the 30-day spark checks the room left (`sparkFits`) | L (opened from the reader menu): body 135 px, summary 55 + time 104 already exceed it. History card off-panel. P: fits. | Local: paging |
| S2 | `kButtonRows` in `ButtonActionsOverviewActivity.cpp` | all 7 keys | Rows name keys Murphy does not have (it has Confirm, Up and Down). The layout fits since 21cdf87f7. | Local: list the board's keys |

## Reader and its overlays

| Sev | Where | Constant / expression | What happens at 240x416 / 416x240 | Fix |
|---|---|---|---|---|
| S1 | `XtcReaderActivity::renderPage`, `XtcReaderActivity::drawCurrentPageToBuffer` | `min(pageWidth, getDisplayHeight())`, `min(pageHeight, getDisplayWidth())` | XTC/XTCH pages are pre-rendered bitmaps. A 480x800 page shows only its top-left 240x416, a quarter of the page, and the book cannot be read. Only files encoded for 240x416 work. The sleep overlay crops the same way. | Local: downscale, or refuse with a message |
| S2 | `UITheme::getStatusBarItemsHeight`, `statusBarVerticalMargin` in `LyraTheme.h` | status lane = 19+8+4 = 31 | L: 13 % of the height; viewport 204 px. The comment in `UiFontScale.h` warns that moving it invalidates pagination caches, which is no issue on a new board. | Central: cap `statusBarVerticalMargin` in `forPanel()` (not capped yet) |
| S2 | `BaseTheme::drawStatusBar` | `titleMarginLeft/Right = cluster + 30` | P defaults: left cluster 53 + 30, right cluster 71 + 30, leaves 230-83-101 = 46 px, about 7 chars of chapter title. With a left clock (+40) about 6 px, so the title is reduced to an ellipsis. No overlap, it truncates cleanly. | Local: drop the 30 on compact |
| S1 | `QrDisplayActivity::render`, `QrUtils::drawQrCode` | `px = max(1, maxDim/size)` | L: bounds height 103. A payload above about version 21 (over 101 modules) is forced to 1 px and exceeds the bounds: it overlaps the header and is clipped at the bottom, so it will not scan. P: bounds 200, fits up to version 40 at 1 px; dense codes at 1 px are probably unscannable (S3). | Local: refuse or truncate payload so `size <= maxDim` |
| S3 | `screenMarginHorizontal` in `SettingsList.h` | `{SCREEN_MARGIN_MIN, SCREEN_MARGIN_MAX, SCREEN_MARGIN_STEP}` = `{5, 40, 5}` (`CrossPointSettings.h`) | At 40 the column is 160 px: 10 chars at 14 pt. | Murphy: cap at 20 |

## A label keeps its narrow space after the value beside it got smaller

Planned for: 2.61. In a list row whose value is too long, the SDK draws the value in the smaller font. The value then
needs less room, but the label was measured before that and does not get the difference: it is cut or wrapped earlier
than it has to be. Found by reading the code; every board with such a row, seen soonest on 240 px.

- Where: `freeink-sdk/libs/ui/FreeInkUI/include/components/lists/list.h`, the block behind `props.fitFont != NO_FONT`:
  `result.valueWidth` shrinks and `result.labelWidth` stays.
- Next step: give the label what the value gave up, then decide its font. An SDK change with a test in its UI suite.

## A value on its own line although it would fit beside its label

Planned for: 2.61. A settings row whose label fits only in the smaller font keeps its value on a line of its own, also
where label and value would fit beside each other in the smaller font. Seen on the Murphy.

- Where: the SDK's list row, where it goes down to `fitFont`.
- Next step: measure label and value again with the smaller font before the value gets its own line.
