# Experimental boards

Status: open items as of 2026-12-11, after a first device run of the Xteink X4 Classic and the EEGO Reader A4
([what ran](../contributing/board-support.md#experimental-boards)). The Seeed reTerminal Sticky has not been run here.
The gaps below come from that run, from comparing our reader code with upstream CrossPoint's (`upstream/develop`,
2026-11-27), from reading the SDK profiles, and for the A4 from its stock firmware V1.1.7.

Background: [Experimental boards](../contributing/board-support.md#experimental-boards).

## Graduating a board

A board stops being experimental after a device run: boot to Home, a book opens and turns pages, sleep and wake by
the Power key, the battery reading, Wi-Fi, an OTA or SD update, and touch in all four orientations where the board
has touch. Then its `[<board>_board]` block moves above the "EXPERIMENTAL BOARDS" line in `platformio.ini` without
`-DCROSSPOINT_EXPERIMENTAL_BOARD=1`, and its `experimental` marks go from `.github/workflows/release*.yml` and
`flasher/lib.js`. The README table and [Board Support](../contributing/board-support.md) move it to the supported
boards. Ask a user with the board for the run, or for a unit.

## EEGO A4: the rest of upstream's board code

The three fixes the board needs most are in (the active-high Power key, the panel powered down when idle, the Wi-Fi
TX cap). Upstream has about fifty more A4-specific lines in its reader code:

- **The SDK's A4 display work (SDK resynced).** Upstream's SDK commit `de19f154e` (including 18 changes to the A4's
  UC8279C driver: a three-level gray mode in one pass, idle in light sleep rather than deep sleep, the driver timing
  its own power-off 500 ms after a refresh, a refresh idle hook for text page turns, gray buffers from PSRAM) was
  merged into `witchhunt` in `2eab7151` and pinned in PR #1027 (now in pinned SDK `e04f5f6b`). Still to check on the
  firmware side: whether `HalDisplay::powerOffPanelBetweenFrames()` should still call `controllerIdle()` itself.
- **Gray reader pages.** Text pages are one refresh; a page with pictures is still a B/W page and a gray pass (about
  2.2 s). Upstream's `EpubReaderActivity` combines the base for image pages on the A4, draws clipping
  highlights and the status bar into the gray planes, and asks for a full refresh after a menu closes over the page;
  `ActivityManager` gives Home a clean first refresh after the reader. These depend on the driver above.
- **A foreground build keeps the panel powered.** The idle power-off skips a busy render lock. Upstream calls
  `controllerIdle()` between section build slices for that reason; check whether our first-open build holds the lock
  that long on the A4.
- **Power key timing.** Upstream wants a wake press held 400 ms past boot and a long press 400 ms longer on the A4
  (`CrossPointSettings::getPowerButtonDuration()`, its `main.cpp` wake gate), and defaults double Power to the
  frontlight.
- **Panel shape.** The header, the reader's status bar and the sleep and wake icons keep clear of the rounded corners
  (`PanelCorners.h`). The profile's `statusBarOffsetY` and tab-bar fields are still unread, the reader toolbar's
  outline loses a few pixels at the corners, and the side-key hints sit where the fallback puts them: where the keys
  are on the case has not been measured.
- **Idle light sleep and touch.** Stock's reader light-sleeps while idle and wakes on the touch interrupt (GPIO9,
  active high) as well as the keys; we poll the touch panel and stay awake. The panel's supply is off when idle either
  way. What it costs in battery is not measured.
- **Closing the reader's bars** takes 1.9 s: the first page after a B/W screen is a full B/W refresh and a gray one,
  which is how the driver clears what was there.
- **Factory UID** in About (`HalSystem`, upstream #4520), which EEGO's own service uses.

## X4 Classic

- **Button hints.** `ButtonGeometry::forActiveBoard()` places the side keys' hints at the X4 Pro's height; where the
  keys are on this case has not been measured.
- **Overlay refreshes.** Upstream treats it as an X4-family panel in the reader (`xteinkClassPanel()`): chrome drawn
  over a fresh page gets the HALF ghost clean-up, and closing re-renders the page.

## Sticky

- **The flasher.** Its USB port is a WCH bridge (vendor ID 0x1A86), which the page's port filter hides. Listing the
  board needs that vendor ID for it, and a check that esptool-js's classic reset reaches the ROM loader through the
  bridge.
- **Serial test API.** It reads the native USB port; on the Sticky it would have to read `Serial0`
  (`BoardConfig::serialTransport()`).
- **The SD card on the panel's SPI bus.** The profile marks this as inferred, not exercised by Seeed's demo. Our
  `HalSpiBus` lock covers it as on the C3 boards; a first device run should open a book while pages turn.
