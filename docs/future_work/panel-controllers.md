# Panel controllers

The e-paper controllers held against their datasheets: the UltraChip UC8179c (the UC8179 units of the X4 family, and
the X3's chip), the UC8253c (Murphy M3), the Solomon SSD1677 (X4 family, Picco, Sticky) and SSD2677 (Picco SE0400,
newer Sticky units), and the UC8279 parts, which have no public sheet. Filed here are the device experiments left
open by the review of 2026-12-03, a device check left by the SDK resync of 2026-12-05, and what not to do. The
drivers live in the SDK (`freeink-sdk/libs/display/FreeInkDisplay/src/driver/`). The firmware decides only the idle
power-off (`lib/hal/HalCapabilities.h`) and the C3 X4's SPI flag (`platformio.ini`).

The open items are one file each in [panel-controllers/](panel-controllers/). A PR that closes an item deletes its
file, and a follow-up it finds goes into a new file. Neither touches this page or this topic's row in
[README.md](README.md), so PRs on different items never conflict over these docs.

Items checked on 2026-12-03 against SDK `aa0074c6` plus this branch's SDK commits up to `8ad9e60f` (comment
corrections and the seven-byte revision read), and firmware master `c4ab1c65a`. Line numbers are at SDK `aa0074c6`,
the specs' commit, unless an item says otherwise. If the code has moved, find it by the quoted text. SDK paths are
under `freeink-sdk/`.

## Where things are

- The review, in four parts:
  - [UC8179c](../superpowers/specs/2026-12-03-display-datasheet-review-uc8179.md): F1-F10, the UC8179 and UC8279
    drivers.
  - [X3 and Murphy](../superpowers/specs/2026-12-03-display-datasheet-review-x3-murphy.md): X-1 to X-8, M-1 to M-3.
  - [Solomon](../superpowers/specs/2026-12-03-display-datasheet-review-solomon.md): S1677-01 to -07, S2677-01 to
    -05, DOC-01 to -04.
  - [Upstream commits](../superpowers/specs/2026-12-03-display-datasheet-review-upstream-commits.md): Free-Ink's
    recent driver commits against the sheets, and CrossPoint #4608. It corrects F2 and adds the static-page drift
    check to every idle power-off test.
- The [plan](../superpowers/plans/2026-12-03-display-datasheet-followups.md) acts on them. Tasks 1-4 capped the
  UltraChip SPI clock at 20 MHz, corrected comments and docs and read seven revision bytes. Tasks 6-11 are the gains
  the sheets support, each gated by a device run; they are not filed here. A task whose run fails records its result
  in a new file here. Its Global Constraints say how to handle the devices (the X3's app1, the Picco's stock partition
  table). Where Tasks 6-11 stand on 2026-12-11 (the plan's own checkboxes were never ticked):
  - Task 9 (the Picco powers on early and does not wait for its power-off; freeink-sdk #15) and Task 10 (the Murphy's
    reset settle; freeink-sdk #13) are merged and in the pinned SDK.
  - Task 8 (idle power-off on the X4, X4 Pro and X4 Classic) has its SDK half (freeink-sdk #16). The firmware does
    not switch it on: `HalCapabilities::powersPanelOffWhenIdle()` names the Murphy and the X3 (the EEGO A4 has a rule of its own,
    `panelRestsPoweredOff()`).
  - Task 6 (the UC8179 without its repeated DTM1 uploads), Task 7 (the X3 without the uploads its chip already holds)
    and Task 11 (the X3's fixed waits) are not in the pinned SDK.
- The sheets, and why the X3's chip is a UC8179c: [vendor/README.md](../vendor/README.md). Which board carries which
  controller: [eink-controllers.md](../contributing/eink-controllers.md).
- Page numbers: UC8179c and UC8253c pages are the PDF's. SSD1677 and SSD2677 pages are the printed labels
  ("P 28/47"); in `ssd1677.pdf` the PDF page is the printed page minus one, in `SSD2677.pdf` the two are equal.

## Not to do

- **calendula-os #215 / PR #92's "shorter CDI interval".** Its `0x2F` sets DDX=11 ("without NEW/OLD"): the low
  nibble of the first CDI byte is N2OCP, reserved and DDX, and the interval is the second byte (UC8179c p. 27-28).
  Every pixel is then driven on each turn, which explains the DC stripes they saw. The real interval lever is worth
  under 1 ms (X-4).
- **Windowed refresh or partial scan, to shorten a refresh, before a measurement shows a saving.** The measurements
  requested in [display-and-refresh.md](display-and-refresh.md) ("Window-aware updates", "displayWindow() on UC8253
  and UC8179") stay the gate; the sheets predict they will find none. On the UC8179c the frame period comes from the PLL over
  a fixed 620-line frame (p. 24). Both UltraChip drivers send PT_SCAN=1, which scans every gate (p. 36), and PT_SCAN=0
  probably does not shorten a refresh (F9). The SSD1677 has no partial-scan command; its MUX ratio, at least 300
  lines, is its only scan limit (P 36/47; S1677-07 rates it "low expectation"). The SSD2677's partial window scans
  gates inside and outside it (P 24/35). The SSD1677 X4 and a UC8279 were measured: see "Windowed refresh" in
  [display-and-refresh.md](display-and-refresh.md).
- **Dual SPI.** It needs the SDA1 pad (UC8179c p. 7, p. 18). The board profiles wire MOSI only.
- **Caching the LUTs and registers the host sends** (calendula #221). They persist per the sheet, but the
  per-refresh register writes (about 11 bytes) and LUT reloads (215 bytes) cost well under 1 ms against 48 ms per
  plane at 10 MHz (UC8179c review, "Checked and fine"); on the X3, a few ms at most. The SSD2677's 535-byte LUT takes
  0.2 ms at 20 MHz. The SSD1677's OTP LUT load on each FAST is a separate, open question (S1677-02).
- **AUTO (`0x17`) for page turns.** Code `0xA5` runs PON, DRF and POF as one command (UC8179c p. 18; SSD2677
  P 20/35), so every turn would end with the rails down, and the next would wait for the power-up that early power-on
  hides today: 128 ms on the X3 (`lib/hal/HalCapabilities.h`, the comment on `panelIdlePowerOffAfterMs()`). What it
  saves is host wake-ups, two per turn on the Picco (S2677-01). The UC8279 needs a PSR write between PON and DRF
  (`Uc8279X4Driver.cpp:519-522`).
- **Dropping the X3's init fill** (`Uc8253X3Driver.cpp:175-178`). `skipInitialResync()` marks the planes synced
  without writing them (`_redRamSynced = true`, `:693-696`); the fill is what makes that true. X-3 noted that `:256`
  repeats it; that write is the white DTM1 that `_full` draws from, and the plan's Task 7 keeps both.

The reviews also list as not applicable: LUTOPT and KWOPT (KWR mode only, UC8179c p. 23), EVS, and the OTP and CRC
commands on the X3, whose OTP is blank.

## Do not copy the UC8279's `0x11` into the UC8179 driver

The UC8279 X4 driver's one-pass text path sends DSP (`0x11`) after each plane (`Uc8279X4Driver.cpp:770-772`). On the
UC8179c, DSP checks that the data is complete and, if it is, starts a refresh (p. 17). In `Uc8179Driver` it could
start a refresh the driver did not ask for (F10; the UC8279 part is a sibling-sheet inference). The X3 sends DSP after
its planes too; there it never starts a refresh, because TRES says 600 rows and only 528 are sent.
