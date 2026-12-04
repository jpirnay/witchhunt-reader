# UC8279: N2OCP, and idle power-off on the X4 family

Part of [Panel controllers](../panel-controllers.md).

**Findings:** F10, its CDI and idle power-off points
([UC8179c review](../../superpowers/specs/2026-12-03-display-datasheet-review-uc8179.md)), and the UC8279d note under
"Lower value" ([X3 and Murphy review](../../superpowers/specs/2026-12-03-display-datasheet-review-x3-murphy.md)). All
of it is sibling-sheet inference: no UC8279, UC8279d or UC8279C sheet is public ([vendor README](../../vendor/README.md)).

Paths are in `libs/display/FreeInkDisplay/src/driver/` at SDK `aa0074c6`.

**Open.**

- **N2OCP.** The UC8279 X4 driver's CDI is one byte, `0x97` or `0xD7` (`Uc8279X4Driver.cpp:231-233`; the A4's
  `Uc8279cA4Driver.cpp:257`). If it follows the UC8179c layout (p. 27), D3, N2OCP, is 0 in both, so the DTM1 upload
  after each refresh (`Uc8279X4Driver.cpp:573`, A4 `:213`) is needed today. `0x9F` and `0xDF` would set it. The
  UC8279d X3 sends the same two CDI values (`kUc8279X3_CdiFirst`, `kUc8279X3_CdiLater` in `lut/Uc8279X3Luts.h`) and
  re-uploads DTM1 after each refresh (`Uc8279Driver.cpp:218`), 21 ms each.
- **Idle power-off.** `Uc8279X4Driver` has `beginPowerOn()` (`:402-406`) but no `powerOffBetweenFrames()`. The
  firmware powers the panel off when idle only on the Murphy, the X3 and the A4 (`powersPanelOffWhenIdle()` in
  `lib/hal/HalCapabilities.h`). The plan's Task 8 adds the X4 family for the SSD1677 and UC8179 drivers and leaves
  `Uc8279X4Driver` as it is.

For the UC8179, the plan's Task 6 relies on N2OCP for the B/W and base-transition uploads. For the one-pass text
path it ports upstream's deferred DTM1 restore instead, because there the DTM1 and DTM2 writes are not duplicates
([upstream-commits review](../../superpowers/specs/2026-12-03-display-datasheet-review-upstream-commits.md), the F2
correction).

**Caveat for both.** `Uc8279X4Driver.cpp:12-16` records that a PON reloads the MTP defaults, which is why its PSR is
written after PON. An idle power-off puts a PON before the next refresh, so a register that init writes and a refresh
does not would be back at its MTP default. The refresh writes TSSET and CDI after its PON (the comment on
`beginPowerOn()`, `:400-401`).

**Device tests.**

- **N2OCP** (F2's test, which F10 names; controller RAM cannot be read back). Build with CDI `0x9F`/`0xDF` and the
  post-refresh DTM1 upload skipped. Show page A, FAST to B, then FAST to C, with some pixels white in A, black in B
  and white in C. If OLD still held A, those pixels select white-to-white on the B-to-C turn and stay black. Run with
  `turnOff` false and true, and after a HALF. Do it on the UC8279 X4 and on the UC8279d X3. For the UC8279d the X3
  review asks for the Murphy's one-plane test (M-2) first.
- **Idle power-off** (as the plan's Task 8 for the UC8179). Open a page and wait out the idle timer; the log shows
  the power-down. Turn a page: a FAST, as clean as any other turn. Repeat 10 times, and once after a menu. Record the
  time from key to the refresh wait line against master.
- **Static-page drift check.** Leave one text page shown with the rails off for 30 minutes, and overnight if
  possible, and compare it with a photo taken right after the power-down. Free-Ink moved the EEGO A4 (UC8279C) from
  deep sleep to an idle POF because, with the rails off, static pages "drift and get dirty" (9371f111). A page that
  drifts is a stop.

**Gate.** N2OCP: the A/B/C test clean in all three conditions on a controller, then that controller drops the
upload. Idle power-off: clean first turns after a power-down, no drift, and a measured current saving, or the sheet's
figures quoted as figures from the sheet.

**Expected gain.** One plane upload less per refresh: 21 ms on the UC8279d X3 (X3 review). Idle: up to 4 mA of
DC-DC current with no load against about 26 µA with the booster off, the UC8179c's figures (p. 57); nobody has
measured a UC8279.
