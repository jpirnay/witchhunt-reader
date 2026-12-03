# Picco: deep sleep with `0x01`, which the SSD1677 sheet does not define

Part of [Panel controllers](../panel-controllers.md).

**Finding:** S1677-06 ([Solomon review](../../superpowers/specs/2026-12-03-display-datasheet-review-solomon.md)).
Boards: Picco units with an SSD1677 panel (all but the SE0400). The value is confirmed undefined; the effect is
unknown.

**Open.** The Picco's SSD1677 panels enter deep sleep with `0x10` = `0x01` (`libs/display/FreeInkDisplay/src/driver/Ssd1677Driver.cpp:1441-1442` at
SDK `aa0074c6`). The X4, X4 Pro, X4 Classic and Sticky send `0x03`. The sheet defines only A[1:0] = 11: "After this
command initiated, the chip will enter Deep Sleep Mode, BUSY pad will keep output high" (P 24/47). On other Solomon
parts `0x01` is a sleep that keeps RAM; this sheet does not list it.

**Why it matters.** The Picco has no panel power-enable pin (`libs/hardware/BoardConfig/include/BoardConfig.h:2100`), so the controller stays on its
supply through device sleep. If `0x01` is ignored, that costs about 24 µA in device sleep: sleep mode is 25 µA
typical, deep sleep 1 µA (P 43/47).

**Device test** (S1677-06). After `deepSleep()` on a Picco SSD1677 unit, read the BUSY pin: the sheet says it stays
high in deep sleep, so low means the chip did not enter it. Or compare the sleep current with `0x01` and with `0x03`.
The Picco the plan runs on is a retail SE0400 (SSD2677, its Task 9), so this needs another unit.

**Gate.** BUSY low after `0x01`, or a higher sleep current than with `0x03`. Deep sleep does not keep RAM
("Cannot retain RAM data", P 43/47), so check that the Picco's wake path does not rely on it before sending `0x03`.

**Expected gain.** About 24 µA in device sleep, if `0x01` is ignored today (sheet figures).
