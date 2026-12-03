# SPI clock of the panel controllers

Part of [Panel controllers](../panel-controllers.md).

**Findings:** X-1 and the follow-up to F1 (the X3 and the UltraChip parts), S1677-03 (the SSD1677). Sources:
[UC8179c review](../../superpowers/specs/2026-12-03-display-datasheet-review-uc8179.md),
[X3 and Murphy review](../../superpowers/specs/2026-12-03-display-datasheet-review-x3-murphy.md),
[Solomon review](../../superpowers/specs/2026-12-03-display-datasheet-review-solomon.md).

**Open.**

- **The X3 at 20, 40 and 10 MHz, cold and at low battery.** The X3 runs its own 20 MHz constant. X3 units in the
  field have run 40 MHz for months, and the maintainer measured 40 MHz as 50-100 ms faster per refresh than 20 MHz
  (reported 2026-12-03). No run here has tried 40 or 10 MHz cold or at low battery. Whether 40 MHz becomes the X3's
  default is the maintainer's decision.
- **The C3 X4's SSD1677 at 40 MHz.** `FREEINK_X4_OVERCLOCK_SPI` takes the X4 profile from 10 to 40 MHz. Nothing shows
  whether the RAM bytes arrive intact: the controller cannot report a bad byte, and the driver never reads RAM back.
- **X4 Pro and X4 Classic SSD1677 units at 10 MHz**, half the sheet's 20 MHz. The clock is shared with the UC8179
  and UC8279 batches of the same boards. Upstream moved every Xteink profile to 10 MHz in 39606d5 (2026-09-09); the
  commit gives no reason. Before it, the X4 Pro profile ran 20 MHz and noted that the OEM firmware clocks the panel
  at 5 MHz. Ask upstream why before changing it.
- **UltraChip parts on a C3 X4** (UC8179 or UC8279 units that the boot probe promotes) run at the profile's 40 MHz.
  F1 found no record that such a unit has run there.

**No cap.** F1 proposed capping UltraChip parts at 10 or 20 MHz when the probe promotes them, and the plan's draft
Task 1 capped them at 20 MHz. That is not the plan any more (plan D1, revised 2026-12-03): neither UC8179c figure
below is treated as a hard limit, the board profile keeps deciding, and Task 1 corrected only the comments.

**What the sheets say.**

- UC8179c: "Clock rate up to 20MHz" (p. 3), but the 4-wire write timing asks for a serial clock cycle of at least
  100 ns, which is 10 MHz, and pulse widths of at least 35 ns (p. 59).
- SSD1677: "Maximum 20MHz for write" (P 6/47). Write timing, read by column order: cycle 50 ns, high and low 25 ns
  each, data hold 40 ns (P 44/47). At 40 MHz the cycle is 25 ns and the hold 12.5 ns. If the hold really is 40 ns,
  mode 0 with a symmetric clock meets it only up to 12.5 MHz; every open SSD1677 driver the reviewer knows runs at
  20 MHz (S1677-03).
- A bad byte shows only as stray pixels, most likely cold or at low battery (S1677-03). On the X3, since `12c7230c`,
  a corrupted DTM2 byte is copied into OLD (X-1).

**Where.** Lines at SDK `aa0074c6`.

- `libs/hardware/BoardConfig/include/BoardConfig.h`: `XTEINK_DISPLAY_SPI_HZ`, 10 MHz (`:1181`); the X3's
  `XTEINK_X3_DISPLAY_SPI_HZ`, 20 MHz, and the comment that keeps it (`:1188-1196`); the X4's
  `FREEINK_X4_DISPLAY_SPI_HZ`, 40 or 10 MHz (`:1199-1205`); the X4 Pro and X4 Classic at 10 MHz (`:2287`, `:2437`).
- Firmware `platformio.ini`: the `[c3]` section sets `-DFREEINK_X4_OVERCLOCK_SPI` (`:420` at `c4ab1c65a`), which every
  C3 env inherits.
- `spiHz()` returns the profile's value when it is not 0: `Ssd1677Driver.cpp:439-441`, `Uc8179Driver.cpp:139-142`,
  `Uc8279X4Driver.cpp:249-252` (in `libs/display/FreeInkDisplay/src/driver/`). S1677-03 suggests that
  `Ssd1677Driver::spiHz()` return its own clock, so that SSD1677 batches need not share the UltraChip batches' value.
- `epdReadId3Wire()` (`Ssd1677Driver.cpp:185-237`) is the pattern for a bit-banged read. It is compiled for the Picco
  and the Sticky only.

## Measured on the X3

At 20 MHz, 2026-12-03: this branch's test build (firmware `491ae0cd3` with SDK `8ad9e60f`, `default` env) on the
unit with MAC 70:af:09:5f:8a:84, in a German EPUB set in BookerlyTTF 14 pt, with one-pass text AA on.

- One-pass AA page turns (n=34): page complete median 656 ms after the press (607-1312 ms). The AA frame's SPI
  upload median 56 ms (55-58 ms); BUSY wait median 446 ms; gray composition 30 ms.
- Plain FAST refreshes of a settings list (n=42): `displayBuffer` median 410 ms, BUSY 382-383 ms, so 28 ms outside
  the BUSY wait.

At 40 MHz, the same day, unit and pages: the same build with the X3 profile's `spiHz` forced to 40,000,000. The
log shows no BUSY wait that ended at all ("Wait complete" never appears). One-pass page turns took a median 1309 ms
after the press and the AA upload 83 ms; a plain FAST `displayBuffer` returned in 86 ms. `EpdBus::waitBusy()` in
X3TwoPhase mode waits up to 1000 ms for BUSY to go low and returns without a log line if it never does, so the
controller most likely never started a refresh at 40 MHz on this unit. Nobody watched the panel during the run, so
this is read from the log only. It contradicts the field units that run 40 MHz; the SDK's X3 constant has been 20 MHz
in every commit, so how those units get 40 MHz is open.

The X3's SPI time per refresh is small next to its BUSY wait, so the clock can only shorten the upload part: at
20 MHz that is 56 ms per AA frame and under 28 ms per plain FAST, so 40 MHz can save at most half of it, about 14-28
ms. A 50-100 ms gain per refresh would have to come from somewhere other than the SPI transfer.

## Device tests

- **X3 (X-1):** a 2,000-turn checkerboard soak, cold and at low battery, at each clock under test.
- **X3, as F1 wrote it for a C3 X4 with a UC8179:** show a 1-pixel checkerboard and fine text 50 times each at 40, 20
  and 10 MHz, compare photos for stray pixels, and repeat at about 5 °C. UltraChip RAM cannot be read back (F2), so
  the evidence is photographs.
- **X3 timing:** repeat the run above at 40 MHz and record the same figures.
- **C3 X4 SSD1677 (S1677-03):** write a pseudo-random plane at 40 MHz, read it back bit-banged on the data pin below
  2.5 MHz (the read-mode limit, P 44/47; "27 Read RAM ... The 1st byte of data read is dummy data", P 29/47; "41 Read
  RAM Option", P 33/47) and compare. Repeat cold and at low battery. Zero mismatches over a few hundred planes would
  be real evidence for keeping 40 MHz; today there is none.
- **X4 Pro and X4 Classic SSD1677 units:** the review gives no separate test. The same read-back at 20 MHz, and a
  FAST timed at 10 and 20 MHz, would answer it.

## Gate

- X3: the maintainer's decision, on the 20 against 40 MHz figures and a soak with no stray pixels.
- C3 X4: D2 keeps 40 MHz, and the read-back decides further. Mismatches at 40 MHz are the reason to go to 20.
- X4 Pro and X4 Classic: upstream's reason for 10 MHz known, and a clean read-back at 20 MHz on an SSD1677 unit.

## Expected gain

- X3, 40 against 20 MHz: 50-100 ms per refresh by the maintainer's field measurement (reported 2026-12-03); at most
  about 14-28 ms by the 20 MHz upload figures above, and no working refresh at all in this branch's 40 MHz run.
- X4 Pro and X4 Classic SSD1677 units, 20 against 10 MHz: 38 ms per page turn. Computed from the 96,000 bytes of a
  FAST (76.8 ms at 10 MHz, 38.4 ms at 20 MHz), not measured (S1677-03).
- C3 X4: 40 MHz saves 19.2 ms per FAST against 20 MHz and 57.6 ms against 10 MHz, computed, at an error risk nobody
  has measured (S1677-03).
