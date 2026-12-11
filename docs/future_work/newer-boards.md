# Newer boards: EEGO A4, X4 Classic, Sticky

Status: open items as of 2026-12-11, after a first device run of the Xteink X4 Classic and the EEGO Reader A4
([what ran](../contributing/board-support.md#xteink-x4-classic-and-eego-reader-a4)), which are supported boards since
then. The Seeed reTerminal Sticky has not been run here and is still
[experimental](../contributing/board-support.md#experimental-boards). The gaps below come from that run, from comparing
our reader code with upstream CrossPoint's (`upstream/develop`, 2026-11-27), from reading the SDK profiles, and for the
A4 from its stock firmware V1.1.7.

## Still to run on the X4 Classic and the A4

Sleep and wake by the Power key, an OTA and an SD update, battery life, and Wi-Fi beyond the A4's scan. On the A4,
touch in the three rotated orientations. On the X4 Classic, its motion sensor: the five poses of
[Ask what the board can do](../contributing/board-support.md#ask-what-the-board-can-do), then Tilt Page Turn.

## Graduating a board

A board stops being experimental once a unit is here and the basics have run on it: boot to Home, a book opens and
turns pages, the keys, and touch where it has touch. Then its `[<board>_board]` block moves above the "EXPERIMENTAL
BOARDS" line in `platformio.ini` without `-DCROSSPOINT_EXPERIMENTAL_BOARD=1`, and its `experimental` marks go from
`.github/workflows/release*.yml` and `flasher/lib.js`. The README table, the user guide and
[Board Support](../contributing/board-support.md) move it to the supported boards.

## EEGO A4: the rest of upstream's board code

The three fixes the board needs most are in (the active-high Power key, the panel powered down when idle, the Wi-Fi
TX cap). Upstream has about fifty more A4-specific lines in its reader code:

- **The SDK's A4 display work is in the pinned SDK; the firmware's idle call is unchecked.** Upstream's SDK commit
  `de19f154e` (including 18 changes to the A4's UC8279C driver: a three-level gray mode in one pass, idle in light
  sleep rather than deep sleep, the driver timing its own power-off 500 ms after a refresh, a refresh idle hook for
  text page turns, gray buffers from PSRAM) came with the resync of 2026-11-27 (#946, SDK `3550cbf2`).
  `HalDisplay::powerOffPanelBetweenFrames()` still calls `controllerIdle()`, written against the older driver, where
  it meant power-off and controller deep sleep. In the pinned driver it only powers the panel off, and does nothing
  until 500 ms after the last refresh (`Uc8279cA4Driver::controllerIdle()`). `powerOffPanelWhenIdle()` in `main.cpp`
  records the panel as off after one call, whether or not the driver acted, and calls again only after new input or
  a new render pass. The comment on `HalCapabilities::panelIdlesThroughControllerSleep()` still describes the old
  driver. Read in the code, not seen on a device. To check: whether a call that comes less than 500 ms after a
  refresh leaves the panel powered until the next input; then correct the comment.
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
  outline loses a few pixels at the corners.
- **The touch key off the glass.** The profile says the touch panel reports one (`hasHomeKey`), so a tap of it is
  Confirm and a hold Back. Whether the unit here has such a key has not been checked, and it
  matters: with the flag set, Power does not stand in for Confirm and Back, and Touch Lock counts on the key to be
  switched off again (`CrossPointSettings::touchLockCanBeLifted()`). Without the key, Touch Lock would leave no way to
  confirm.
- **Idle light sleep and touch.** Stock's reader light-sleeps while idle and wakes on the touch interrupt (GPIO9,
  active high) as well as the keys; we poll the touch panel and stay awake. The panel's supply is off when idle either
  way. What it costs in battery is not measured.
- **Closing the reader's bars** takes 1.9 s: the first page after a B/W screen is a full B/W refresh and a gray one,
  which is how the driver clears what was there.
- **Factory UID** in About (`HalSystem`, upstream #4520), which EEGO's own service uses.

## X4 Classic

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
