# X3: the idle power-off sooner, and PWS

Part of [Panel controllers](../panel-controllers.md).

**Findings:** X-7 and X-6 ([X3 and Murphy review](../../superpowers/specs/2026-12-03-display-datasheet-review-x3-murphy.md)).
Board: the X3 (UC8179c, driven by `Uc8253X3Driver`).

**Open.**

- **X-7: the idle timer.** The X3 powers its rails down 120 s after the last input. The 120 s keeps the power-up
  (128 ms, measured 2026-11-20) off ordinary page turns: only a pause pays it (the comment on
  `panelIdlePowerOffAfterMs()`). The mechanism exists; only the timer is open.
  **Tried 15 s on 2026-12-16** (one-pass text, 25 turns 5 s apart and 5 turns 20 s apart): `X3_IDLE_POF` came
  15.5 s after the last refresh and took 53 ms. The page turn's early power-on hid about 48 ms of the 128 ms
  power-up: each turn after a power-down waited the other 80 ms (one-pass upload 54 ms → 135 ms). At more than 15 s a
  page that is every turn. A redraw on the minute (the status bar's clock) raised the rails every minute anyway
  (`X3_PON` 129 ms). The power saved is unmeasured. Without a meter reading that pays for 80 ms a turn, 15 s fails the
  gate; a shorter timer needs either that reading or a power-up the turn hides whole.
- **X-6: PWS.** PWS (`0xE3`) saves power on the source and VCOM polarity swings and is off by default (UC8179c p. 38).
  The X3 never sets it; the UC8179 driver of the X4 family sets `0x22` (`Uc8179Driver.cpp:125`). Gain unknown.

**Why it matters.** The UC8179c review reads p. 57 as up to 4 mA of DC-DC current with no load (no typical value
given), against about 26 µA with the booster off (8.2 + 2.5 + 15.5 µA typical) (F4). The real figure needs a meter.

**Where.**

- Firmware: `powersPanelOffWhenIdle()` and `panelIdlePowerOffAfterMs()` in `lib/hal/HalCapabilities.h`
  (`:255-274` at `c4ab1c65a`); `powerOffPanelWhenIdle()` in `src/main.cpp` (`:611-627`).
- SDK, `libs/display/FreeInkDisplay/src/driver/Uc8253X3Driver.cpp` at `aa0074c6`: `powerOffBetweenFrames()`, which
  logs `X3_IDLE_POF` (`:698-707`); the early power-on, which logs `X3_PON`.

**Device tests.**

- **X-7:** with a USB inline meter on a full battery, the current on a static page with the rails up and with them
  down. The 15 s trial above already counted the page turns that pay the power-up.
- **Static-page drift check** (from the plan's Task 8, added after the
  [upstream-commits review](../../superpowers/specs/2026-12-03-display-datasheet-review-upstream-commits.md)): leave
  one text page shown with the rails off for 30 minutes, and overnight if possible, and compare it with a photo taken
  right after the power-down. Free-Ink moved the EEGO A4 to an idle POF because, with the rails off, static pages
  "drift and get dirty" (9371f111). A page that drifts is a stop. The X3 already powers down after 120 s, so this
  checks today's behaviour too.
- **X-6:** with a current probe, measure the panel supply with and without PWS, and compare photos of the same pages.

**Gate.** X-7: a shorter timer that leaves ordinary page turns without the power-up, and no drift. X-6: a measured
saving with no visible change. PWS acts on the source and VCOM swings, and the X4 Pro's `0x22` is a controller-only
match, which the SDK's change policy does not accept as evidence for analog values: measure on the X3.

**Expected gain.** X-7: up to the sheet's 4 mA for the rest of each pause between the new timer and 120 s;
unmeasured. X-6: unknown.
