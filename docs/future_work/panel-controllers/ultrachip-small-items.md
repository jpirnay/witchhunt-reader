# UltraChip: small items (UC8179, X3)

Part of [Panel controllers](../panel-controllers.md).

**Findings:** F9 ([UC8179c review](../../superpowers/specs/2026-12-03-display-datasheet-review-uc8179.md)); X-8 and
the X3 notes under "Lower value" ([X3 and Murphy review](../../superpowers/specs/2026-12-03-display-datasheet-review-x3-murphy.md)).
F9's 200 Hz check and its border after `displayGray()` are filed with F3; its PT_SCAN point is on the topic page's
"Not to do".

Lines are at SDK `aa0074c6`. The drivers are in `libs/display/FreeInkDisplay/src/driver/`, the bus in
`libs/display/FreeInkDisplay/src/bus/`.

**Open.**

- **120 padding rows per plane** (F9; plausible, the sheet is silent). A UC8179 plane is 100 bytes × 600 rows: 480
  visible rows and 120 white ones, 12,000 bytes or 20 % of the upload (`Uc8179Driver.cpp:349-372`). GxEPD2, the SDK's
  named secondary source for this chip's RAM lifecycle (`docs/display-driver-references.md:11` in the SDK), writes
  only a window's bytes after PTL and PTIN. This is about upload size, not refresh time. Test: PTIN, PTL rows 0-479,
  send 48,000 bytes to DTM2, PTOUT, refresh, and look for a shifted image.
- **AUTO `0xA7` for the sleep screen** (F9). "AUTO (0x17) + Code(0xA7) = (PON DRF POF DSLP)" (p. 18): the MCU could
  enter deep sleep right after the command instead of waiting out the refresh. UC8179 only: the UC8279 needs a PSR
  write between PON and DRF (`Uc8279X4Driver.cpp:519-522`). Small next to the idle power-off (F4, the plan's Task 8).
- **FLG and LPD are never read** (F9). FLG (`0x71`, p. 32) reports PTL mode, data complete, PON, POF and BUSY; LPD
  (`0x51`, p. 29) flags low VDD. On the X3, FLG could replace the hand-tracked `_isScreenOn` (X3 review).
- **`waitBusy()` has no timeout** on these chips (`bus/EpdBus.cpp:392-408`), so a stuck BUSY hangs with no log line.
  The code says the missing timeout is deliberate: "issuing the next command while BUSY_N is still LOW can make the UC
  controller discard plane or LUT writes". Any change keeps that rule.
- **The border, and Dark Mode** (X-8, information). CDI `0x29` drives the border with LUTKW (toward white) on every
  FAST; `0xA9` floats it. The Murphy's `0x97` does the same. BDV=01 would give a black border for Dark Mode, if the
  border is visible.
- **The X3's DSP `0x11` and TRES** (X3 review). The X3 sends DSP after its planes. By UC8179c p. 17 it could start a
  refresh on complete data. It never does on the X3, because TRES says 600 rows and only 528 are sent. Do not change
  TRES to 528 without retesting.

**Device tests.** The padding test above. For the sleep screen, compare the time the MCU stays awake after the
command, AUTO against today's sequence. For FLG and LPD, log them beside the refresh waits on an X3 and an X4 Pro. For
the border, photograph it in Dark Mode with BDV=10 and with BDV=01. The review gives no tests beyond the padding one.

**Gate.** Each item on its own. Padding: no shifted image, and a shorter upload in the log. AUTO: the sleep image
completes with the MCU already asleep. FLG: it agrees with `_isScreenOn` over a reading session before it replaces
it. Border: a visible difference in Dark Mode. TRES: only with a full retest of the X3's refresh paths.

**Expected gain.** Padding: 20 % of each UC8179 plane upload (the review's 48 ms per plane at 10 MHz). AUTO: the
awake time at sleep, small. The rest are diagnostics or cosmetics.
