# SPI clock of the panel controllers

Part of [Panel controllers](../panel-controllers.md).

**Findings:** X-1 and the follow-up to F1 (the X3 and the UltraChip parts), S1677-03 (the SSD1677). Sources:
[UC8179c review](../../superpowers/specs/2026-12-03-display-datasheet-review-uc8179.md),
[X3 and Murphy review](../../superpowers/specs/2026-12-03-display-datasheet-review-x3-murphy.md),
[Solomon review](../../superpowers/specs/2026-12-03-display-datasheet-review-solomon.md).

**Open.**

- **The X3 at 10 MHz, and at 20 MHz cold or at low battery.** The X3 runs its own 20 MHz constant, and the
  UltraChip cap below holds it there. The maintainer reported field X3 units at 40 MHz, 50-100 ms faster; on the
  bench 40 MHz gave no refresh (below), and the SDK's X3 constant has been 20 MHz in every commit, so how those
  units ran 40 MHz is unknown. No run has tried 10 MHz, the clock the sheet's write cycle implies.
- **The C3 X4's SSD1677 at 40 MHz.** `FREEINK_X4_OVERCLOCK_SPI` takes the X4 profile from 10 to 40 MHz. Nothing shows
  whether the RAM bytes arrive intact: the controller cannot report a bad byte, and the driver never reads RAM back.
- **X4 Pro and X4 Classic SSD1677 units at 10 MHz**, half the sheet's 20 MHz. The clock is shared with the UC8179
  and UC8279 batches of the same boards. Upstream moved every Xteink profile to 10 MHz in 39606d5 (2026-09-09); the
  commit gives no reason. Before it, the X4 Pro profile ran 20 MHz and noted that the OEM firmware clocks the panel
  at 5 MHz. Ask upstream why before changing it. Upstream went to 16 MHz for all of them in `a09064e9` (2026-12-10),
  again without a reason; the next SDK resync brings it.
- **X4 Pro and X4 Classic UltraChip units at 16 MHz.** Measured on one X4 Classic: a page turn takes 84 ms less
  (below), and a test picture looked flawless on the panel. The sheet's write cycle asks for 10 MHz; cold and at low
  battery are open, and so is an X4 Pro. The SDK branch is `perf/xteink-spi-16mhz`.
- **UltraChip parts on a C3 X4** (UC8179 or UC8279 units that the boot probe promotes) inherited the profile's
  40 MHz until the cap below. No such unit has run here at either clock.

**Capped at 20 MHz (2026-12-04).** F1 proposed capping UltraChip parts at 10 or 20 MHz when the probe promotes
them. Plan D1 first dropped the cap on the field report. The A/B below found that 40 MHz gives no refresh on a
bench X3 and could save about 21 ms of a 652 ms page turn, so the maintainer set the clock to the sheet's 20 MHz:
`ultraChipSpiHz()` (SDK `libs/display/FreeInkDisplay/src/driver/UltraChipSpi.h`) gives the UltraChip drivers the
profile's clock up to 20 MHz, and 16 MHz for a profile of 0. Only a C3 X4 with an UltraChip panel changes (40 to
20 MHz); the X3 and its UC8279d stay at 20 MHz, the X4 Pro and X4 Classic at 10 MHz, and the SSD1677 keeps the
profile's clock.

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
- `spiHz()`, in `libs/display/FreeInkDisplay/src/driver/` at SDK `e04f5f6b`: the SSD1677 returns the profile's value
  when it is not 0 (`Ssd1677Driver.cpp:445-447`); since the cap the UC8179 and the UC8279 X4 return it through
  `ultraChipSpiHz()` (`Uc8179Driver.cpp:140-143`, `Uc8279X4Driver.cpp:252-255`). S1677-03 suggests that
  `Ssd1677Driver::spiHz()` return its own clock, so that SSD1677 batches need not share the UltraChip batches' value.
- Bit-banged reads: `epdReadId3Wire()` (`Ssd1677Driver.cpp:185-237` at `aa0074c6`), compiled for the Picco and the
  Sticky only, and since SDK `11be0333` the X4's `Ssd1677Driver::readRegister()`, which reads registers and no RAM.
  A plane read-back (`readPlane()`, `0x27`) is in freeink-sdk #29, merged into `witchhunt` on 2026-12-10 behind
  `FREEINK_PLANE_DIAGNOSTICS` and not pinned yet; it is what the 40 MHz check above needs.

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
controller most likely never started a refresh at 40 MHz on this unit. Nobody watched the panel during that run, so
this is read from the log only. It contradicts the field units that run 40 MHz; the SDK's X3 constant has been 20 MHz
in every commit, so how those units get 40 MHz is open.

A/B on 2026-12-04, same unit, book and pages: the 20 and 40 MHz builds above (one tree, only the clock differs),
each 20 page turns forward and 20 back.

| | 20 MHz | 40 MHz |
|---|---|---|
| One-pass page complete, median | 652 ms (n=35) | 1310 ms (n=34) |
| BUSY wait, median | 446 ms | none ended |
| AA upload, median | 56 ms | 83 ms |

At 40 MHz the upload includes the 50 ms `EpdBus::cmdNoWait()` gives BUSY to go low after the refresh command
before it decides the refresh never started, so its SPI part was about 33 ms against 56 ms. The same result as
the day before: at 40 MHz this X3 does not start a refresh.

Watched by the maintainer the same day, six turns forward and six back at each clock: at 40 MHz the panel never
changed (no boot screen, no book opening, no page turn); at 20 MHz every turn showed.

The X3's SPI time per refresh is small next to its BUSY wait, so the clock can only shorten the upload part: at
20 MHz that is 56 ms per AA frame and under 28 ms per plain FAST, so 40 MHz can save at most half of it, about 14-28
ms. A 50-100 ms gain per refresh would have to come from somewhere other than the SPI transfer.

## Measured on an X4 Classic

2026-12-25, one unit with a UC8179 (variant 0x01), two CI builds of one tree that differ only in the clock (#1264 at
10 MHz, #1265 at 16 MHz). The same pages of an EPUB in Noto Sans 14 pt with text anti-aliasing, 25 turns forward and
15 back, then 14 plain FAST refreshes of the settings list. Medians, from the device's log:

| | 10 MHz | 16 MHz |
|---|---|---|
| Page complete after the press, forward (n=25) | 879 ms | 799 ms |
| Page complete after the press, back (n=15) | 932 ms | 858 ms |
| Page complete, all (n=40) | 889 ms | 805 ms |
| The panel's own time for a page | 530 ms | 529 ms |
| Settings list, `displayBuffer` FAST (n=14) | 667 ms | 629 ms |

The panel takes as long at both, so all of the gain is transfer time. The log cannot show a wrong pixel, and this
controller's RAM cannot be read back (F2). The maintainer looked at a full-screen test picture shown at 16 MHz the
same day: flawless.

## Device tests

- **X3 (X-1):** a 2,000-turn checkerboard soak, cold and at low battery, at each clock under test.
- **X3, as F1 wrote it for a C3 X4 with a UC8179:** show a 1-pixel checkerboard and fine text 50 times each at 40, 20
  and 10 MHz, compare photos for stray pixels, and repeat at about 5 °C. UltraChip RAM cannot be read back (F2), so
  the evidence is photographs.
- **C3 X4 SSD1677 (S1677-03):** write a pseudo-random plane at 40 MHz, read it back bit-banged on the data pin below
  2.5 MHz (the read-mode limit, P 44/47; "27 Read RAM ... The 1st byte of data read is dummy data", P 29/47; "41 Read
  RAM Option", P 33/47) and compare. Repeat cold and at low battery. Zero mismatches over a few hundred planes would
  be real evidence for keeping 40 MHz; today there is none.
- **X4 Pro and X4 Classic SSD1677 units:** the review gives no separate test. The same read-back at 20 MHz, and a
  FAST timed at 10 and 20 MHz, would answer it.

## Gate

- X3 and UltraChip parts: decided, 20 MHz (2026-12-04). A 10 MHz run would show whether the write cycle on p. 59
  matters; a soak with no stray pixels at 20 MHz would close X-1.
- C3 X4: D2 keeps 40 MHz, and the read-back decides further. Mismatches at 40 MHz are the reason to go to 20.
- X4 Pro and X4 Classic: upstream's reason for 10 MHz known, and a clean read-back at 20 MHz on an SSD1677 unit.

## Expected gain

- X3, 40 against 20 MHz: none to take. 40 MHz gave no refresh on the bench, and a working 40 MHz would save about
  21 ms of a 652 ms page turn (two 52,272-byte planes: 41.8 ms of bus time at 20 MHz, 20.9 ms at 40 MHz).
- X4 Pro and X4 Classic SSD1677 units, 20 against 10 MHz: 38 ms per page turn. Computed from the 96,000 bytes of a
  FAST (76.8 ms at 10 MHz, 38.4 ms at 20 MHz), not measured (S1677-03).
- C3 X4: 40 MHz saves 19.2 ms per FAST against 20 MHz and 57.6 ms against 10 MHz, computed, at an error risk nobody
  has measured (S1677-03).
