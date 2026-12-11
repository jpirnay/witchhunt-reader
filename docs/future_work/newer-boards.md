# Newer boards: EEGO A4, X4 Classic, Sticky

Status: open items as of 2026-12-11, after a first device run of the Xteink X4 Classic and the EEGO Reader A4
([what ran](../contributing/board-support.md#xteink-x4-classic-and-eego-reader-a4)), which are supported boards since
then. The Seeed reTerminal Sticky has not been run here and is still
[experimental](../contributing/board-support.md#experimental-boards). The gaps below come from that run, from
the A4's stock firmware V1.1.7, and from upstream CrossPoint's and FreeInk's code for the two boards, read again on
2026-12-11.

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

## EEGO A4: to check on the unit

- **The round touch key below the screen.** The unit here has it; nobody has pressed it on our firmware yet. A tap
  should be Confirm and a hold Back, each logged as `[BTN] HOMEKEY`. The driver knows the key by one raw position of
  the touch controller (`pollGslx680()`: 0x3a0, 0x20, the one the stock firmware tests for), and drops everything
  else past the glass. It matters more than a shortcut would: with the profile's `hasHomeKey` set, Power does not
  stand in for Confirm and Back, and Touch Lock counts on the key to be switched off again
  (`CrossPointSettings::touchLockCanBeLifted()`).
- **Taps while the reader idles on battery.** Off USB the A4 light-sleeps between 50 ms polls, and only Power is armed
  as a wake. The boards whose touch cannot wake the chip stay awake instead, but that test sits under
  `BoardConfig::hasPwmFrontlight()` (`HalPowerManager::lightSleep()`), which the A4's I2C light does not meet. To
  check on battery: leave a page for a few seconds, then 20 short taps and 10 swipes. If any is lost, take the touch
  test out from under the light's, or wake on the touch interrupt as the stock firmware does (GPIO9, active high).

## X4 Classic: with the next SDK resync

FreeInk has reworked the UC8179's and UC8279's text path on the X4 Pro and the X4 Classic to follow stock 26120701:
the power and frame-rate registers, the waveforms, and the panel's own VCOM voltage (`07d33cae`, `07e4430e`,
`597c914d`, `9a05a806`, `d838d23c`). The voltage is worth having: the A4's panel here measures 0x42 where its stock
firmware sends 0x32 to every one. None of it stands alone, and `witchhunt` has text waveforms of its own for that
controller, so it waits for a resync with an X4 Pro on the desk. So does the 16 MHz display clock (`a09064e9`):
[SPI clock](panel-controllers/spi-clock.md).

## Sticky

- **The flasher.** Its USB port is a WCH bridge (vendor ID 0x1A86), which the page's port filter hides. Listing the
  board needs that vendor ID for it, and a check that esptool-js's classic reset reaches the ROM loader through the
  bridge.
- **Serial test API.** It reads the native USB port; on the Sticky it would have to read `Serial0`
  (`BoardConfig::serialTransport()`).
- **The SD card on the panel's SPI bus.** The profile marks this as inferred, not exercised by Seeed's demo. Our
  `HalSpiBus` lock covers it as on the C3 boards; a first device run should open a book while pages turn.
