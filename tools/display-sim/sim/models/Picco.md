# Onyx BOOX Picco: evidence for the panel models

Files: `sim/models/PiccoModel.h`, `sim/boards/Picco.h`, `sim/smoke_picco.cpp`. Flavour `picco`
(`-DFREEINK_DEVICE_PICCO=1 -DBOARD_HAS_PSRAM=1`), drivers `Ssd1677Driver` and `Ssd2677Driver`.

Line numbers are the SDK's at the pin the simulator builds (`freeink-sdk/libs/display/FreeInkDisplay/src/`).
Sheet pages are the sheets' own footers: `P n/47` is SSD1677 Rev 1.0, `P n/35` is SSD2677 Rev 1.0
(`build/sheets/ssd1677.txt`, `SSD2677.txt`).

## Boards

| id | panel, controller | driver | at hand |
|---|---|---|---|
| `picco-se0400nqw47` | SE0400NQW47, SSD2677 | `Ssd2677Driver` | **yes: the Picco here carries this panel** (`docs/contributing/board-support.md:267`) |
| `picco-yrd0426` | YRD0426, SSD1677 | `Ssd1677Driver`, YRD config | no |
| `picco-depg0397` | DEPG0397, SSD1677 | `Ssd1677Driver`, DEPG config | no |
| `picco-opm040b3` | OPM040B3, SSD1677 | `Ssd1677Driver`, OPM config | no |

All four: 800x480, no mirror (`BoardConfig.h:2102-2103`, `:2133` `NO_FLIP`; portrait is the app's rotation), pins
`:2108`, 20 MHz `:2109`, `keepsSecondaryBuffer = true`.

The probe (`piccoProbePanel()`, `driver/Ssd1677Driver.cpp:320-342`) reads the 10-byte user ID (0x2E, P 31/47) and,
when that names no SSD1677 panel, the chip revision (0x70 REV, `07 01 01`, P 23/35). The boards answer both through
`simRegisterRead`. The probe runs once a process (`static bool probed`, `:321-323`), and the SSD1677 singleton keeps
the config of the panel it saw (`:1638`, `:1658-1660`). So the first board prepared is probed by the driver's own
code and checked; later boards write `ACTIVE.displayControllerVariant` (all a later probe call returns, `:322`) and,
for an SSD1677 panel that was not the one probed, hand the driver a replica of `:301-373`. `SIM_PICCO_PROBE=yrd|depg|
opm|se` picks the probed panel; each replica was compared field by field with the driver's config in its own run
(all three equal), and the four runs give the same violation counts.

## SSD2677 (SE0400NQW47): what the model interprets

| Command | Meaning in the model | Driver | Evidence |
|---|---|---|---|
| 0x10 DTM, 96,000 bytes | One 2-bit code a pixel, 4 pixels a byte, first pixel in the top bits, high bit first. Rows in frame-buffer order. The last whole burst is what a refresh uses. | `Ssd2677Driver.cpp:94-103` (packPixels), `:310-335` (sendPacked), `:660-677`, `:812-843` | P 20/35: "2 bit per pixel", KPixel[1:0] selects one of four "Gray" outputs |
| 0x20, 535 bytes | The waveform: 7-byte header, six 88-byte tables; table 1 + code is the pixel's. A table is eight 11-byte groups: repeat count, two level bytes, eight phase lengths. Counts are 6 bits, active-low, on byte bits 4,7,6,1,0,3; a level byte is active-low with white drive on bits 5/3/1 and black on 2/0/6. | `lut/Ssd2677Luts.h:3-27`, `Ssd2677Driver.cpp:106-135` (`lutCount`, `ssd2677LutDose`) | **Not in the sheet** (its command table has no 0x20). The format is the stock firmware's, as the SDK decoded it. A-PICCO-5 |
| 0x12 DRF | Runs the uploaded waveform over the last burst. | `:396-431` | P 20/35: "refresh display according to SRAM data and LUT" |
| 0x00, 0x01, 0x06, 0x30, 0x50, 0x62, 0x65, 0x82, 0x83, 0xE0, 0xE7, 0xE9 (init), 0x04 PON, 0x02 POF, 0x07 DSLP | Ignored: nothing the glass shows depends on them here. | `:28-41`, `:342-377`, `:1378-1388` | P 15-24/35 |

How a refresh is classed, from the four tables alone (`PiccoSe0400Model::activate`):

- every code ends on its low bit's value (00 black, 01 white, 10 black, 11 white): **clean** to the low plane.
  `lut_picco_se0400_full`.
- 01 goes to white, 10 to black, 00 and 11 are idle or get a top-up of at most 2 frames toward the value they name:
  **differential**. `lut_picco_se0400_fast` (24 frames, top-up 1) and `_mode3` (10 frames).
- anything else paints **by code**: a table whose last run is 10 frames or more takes the pixel to black or white, a
  shorter mixed or one-way run leaves a tone. `_gray` (overlay), `_text`, `_text_rest`, `_image`.

The controller has no old plane: the high bit is the host's claim of where a pixel rests. C2 is therefore judged on
the pixels the claim leaves undriven (00, 11). A 01 or 10 sent to a pixel already at its target is counted in the
event's note ("redriven at rest N"), not as a wrong baseline: the driver sends those on purpose on UI redraws and
dark backgrounds (`:281-291`), 298,411 pixels on a Dark Mode FAST in the smoke run.

## SSD1677 (YRD0426, DEPG0397, OPM040B3): what the model interprets

`PiccoSsd1677Model` is `Ssd1677Model` (its header lists planes, window, 0x21, 0x22, 0x32, 0x37 with pages) with its
own reading of an activation.

| Command | Meaning in the model | Driver | Evidence |
|---|---|---|---|
| 0x24 / 0x26 after 0x44, 0x45 | B/W and RED planes through the window `setRamArea()` sets before every plane write. | `Ssd1677Driver.cpp:568-604`, `:1028-1062` | P 29/47, P 34/47 |
| 0x21 | 0x00 normal, 0x40 RED bypassed as 0. | `:629-630` | P 27/47 |
| 0x22 | bit 2 display, bit 3 mode 2, bit 4 load the OTP waveform. Without bit 4 the LUT register runs as last written. Picco values: FULL F7, HALF D7, UI FAST DC, reading FAST DF; minus 0x10 when a board table was uploaded, minus 0x03 when power is kept, minus 0xC0 when the rails are up. | `:662-687` | P 28/47 |
| 0x32, 105 bytes | 5 rows of 10 level bytes, 10 groups of 4 frame counts and a repeat, 5 frame-rate bytes. Row = RED * 2 + B/W. | `:1473-1494` (loadLut), `:1319-1334` (stock gray, 105 bytes) | P 15/47 (Table 6-5), P 17/47, P 31/47 |
| 0x20 | Activation. | `:684`, `:1333` | P 27/47 |
| 0x12 | Registers to POR. | `:478` | P 25/47 |
| 0x2E read | 10-byte user ID, answered by the board. | `:325` | P 31/47 |
| 0x01, 0x0C, 0x11, 0x18, 0x1A, 0x3C, 0x46, 0x4E, 0x4F, 0x03, 0x04, 0x2C | Ignored. | `:485-520` | |

How an activation is classed:

- OTP waveform, mode 1: **clean**. Mode 2: **differential** against RED (A-PICCO-1).
- uploaded table with the shape of a differential one (rows 1 and 2 push one way only, toward white and black; rows
  0 and 3 idle or top up by at most 2 frames): **differential**, whatever its frame count (A-PICCO-2). If RED is the
  complement of B/W on every pixel, every pixel is driven: **clean** (the DEPG dark-background FAST, `:1044-1056`).
- uploaded table whose rows in use all end on their B/W value (last run of 10 frames or more, frame rate 0x22):
  **clean**. `lut_picco_depg_full` under RED bypass.
- anything else paints by row. With frame-rate bytes other than 0x22 a driven row leaves a tone (A-PICCO-3).

## Assumptions

| # | Assumption | Evidence | Shortest check on a Picco |
|---|---|---|---|
| A-PICCO-1 | YRD/OPM OTP: mode 1 (0x22 = F7, D7) drives every pixel to its B/W bit; mode 2 (DF, reading FAST) drives only pixels whose RED and B/W bits differ. | The sheet prints no OTP contents. The driver's comment "YRD/OPM use external mode 3 for UI and OTP mode 2 for reading" (`:354`), stock's use of both. | YRD or OPM unit: lab frame with RED = B/W = a page other than the glass, 0x22 = DF: nothing may move. None at hand. |
| A-PICCO-2 | A table shaped like a differential one takes the differing pixels all the way to black or white whatever its frame count: `lut_picco_fast` is 2 frames at frame rate 0x18. | It is stock's UI waveform, copied byte for byte (`lut/Ssd1677Luts.h:196-212`). The sheet does not define the frame-rate bytes (P 17/47: "5 bytes for frame rate"). | YRD or OPM unit: UI FAST of a black box on white; photo shows full black. None at hand. |
| A-PICCO-3 | Frame counts rank only at frame rate 0x22 (the rate of every table A-SSD-3 was fitted on). At another rate a driven row of a table that is neither clean- nor differential-shaped leaves an unnamed tone: `lut_picco_yrd_opm_gray`, rate 0x8F. | Same gap in the sheet. The driver treats every pixel of the gray mask as needing a drive afterwards (`:954-961`). | YRD or OPM unit: gray pass, then photo of dark (both planes) and light (MSB only) AA pixels. None at hand. |
| A-PICCO-4 | RAM ping-pong is taken as off. Nothing reads the option register on a Picco (`:1506`). | The driver writes RED from `_piccoOld` before every FAST (`:1058-1062`), so the bit cannot matter; the model warns if a differential refresh ever runs on a RED plane not written since the last one. No warning in any run. | Not needed while the warning stays silent. |
| A-PICCO-5 | SSD2677 0x20 is the waveform upload with the layout of `Ssd2677Luts.h:3-27`, and table 1 + code drives a pixel. | Stock firmware tables; the reader's dose model (`ssd2677LutDose`) is built on the same decode, and the driver records the rest pass and the overlay timed on a Picco (`Ssd2677Driver.cpp:596-599`). Nobody here has checked a table's effect code by code. | **At hand.** Lab frame (`displayLabFrame`, `:857-866`): all pixels code 00 with `lut_picco_se0400_mode3` on a white glass: nothing moves; code 10: black. |
| A-PICCO-6 | SSD2677: a last run of 10 frames or more reaches black or white; shorter leaves a tone. Separates `_mode3` (10) from the overlay's 3 and 4. | The tables' own comments (`Ssd2677Luts.h`): mode 3 is stock's small-update B/W waveform, the overlay "lightens by 3 / 4 frames". | **At hand.** UI highlight move (mode 3) on the Picco: the old highlight is fully white. |
| A-PICCO-7 | SSD2677: a one-way run of at most 2 frames on code 00 or 11 (the 1-frame top-up of `_fast`) neither moves a pixel that rests elsewhere nor counts as a drive. | 1 frame against 24 for a transition. | **At hand.** Lab frame: code 00 with `_fast` on a white glass stays white (a faint tint at most). |
| A-PICCO-8 | The 0x83 window stock sets once at init (`00 00 03 1F 00 C8 02 A8 01`: columns 0..799, rows 200..680, partial mode on; P 24/35) maps a whole burst onto the whole glass in frame-buffer order. | Never sent again; the Picco shows upright pages. | None needed. |
| A-PICCO-9 | DEPG user ID: the model answers `CA FE 00 16 77 03 97 00 00 00`. Only the first five bytes are on record (`:284`, `:296`). | The classifier reads no more than those five. | Read 0x2E on a DEPG unit. None at hand. |

A-SSD-3 and A-SSD-4 of `Ssd1677Model.h` carry over to the three SSD1677 panels.

## Not covered

- 16 gray levels on the SE0400NQW47 (`displayGray16Image`, `displayGray8Canvas`, `beginGray16Text`: runtime-built
  tables and their own code streams, `Ssd2677Driver.cpp:873-1375`). The sleep cover takes this path on the Picco at
  hand. The model would paint them by code with A-PICCO-6, unchecked.
- The combined text base (`beginGrayscale(Overlay)` while reading, `:484-492`; DEPG's `_textAa`,
  `Ssd1677Driver.cpp:1165-1170`): the app reaches the overlay only through `copyGrayscale*` and `displayGrayBuffer`,
  and the single push through `displayGrayscaleFrame`, which the smoke runs. `displayGrayscaleWindow`,
  `displayRetainedGrayscaleOverlay` and `displayLabFrame` are not run.
- Tone values. A gray pixel is "on a tone"; which one is not modelled.
- Border (0x3C), temperature (0x1A, 0x18), voltages, power sequencing, BUSY timing, deep sleep and the reset pin.
- The stock init's 0x01 and 0x44/0x45 bytes on YRD/DEPG (`:488-493`): taken as sent; every plane write is preceded
  by `setRamArea()`.
- `_piccoOld` or `_old` failing to allocate (the drivers' fallbacks at `Ssd1677Driver.cpp:953`,
  `Ssd2677Driver.cpp:257`).

## What the smoke run shows (`sim/smoke_picco.cpp`, App::PreA0)

| Case | SE0400NQW47 | YRD0426 | DEPG0397 | OPM040B3 |
|---|---|---|---|---|
| 1a pages (HALF, FAST, async FAST, gray, FAST x2, Dark Mode on/off, FULL) | 0 | 0 | 0 | 0 |
| 1b reader (reader FAST, overlay gray x2, single push where offered) | 0 | 0 | 0 | 0 |
| 1c displayWindow, aborted gray passes | 0 | 0 | 0 | 0 |
| 1d absolute planes | 0 | 0 | 0 | 0 |
| 2a `cleanupGrayscaleBuffers(another page)` then two FASTs | 0 | C2 46,623 + C1 7,748, then C2 7,748 + C1 3,916 | same | same |
| 2b `cleanupGrayscaleBuffers(nullptr)` | 0, FAST stays differential | 0, next FAST promoted to HALF | same | same |
| 2c SE0400 model self-test (old plane overwritten by hand) | C2 21,601 + C1 21,601 | | | |
| 3 secondary lent, scribbled, returned, gray pass, FAST x2 | 0 | as 2a | as 2a | as 2a |

Case 3 on the SSD1677 panels is case 2a by another road: `returnSecondaryBuffer()` seeds the returned block from the
write buffer, which holds the frame of two refreshes ago (`FreeInkDisplay.cpp:690-691`), and
`cleanupGrayscaleWithPreviousBuffer()` hands that block to the driver as the frame on the glass (`:1516-1519`), which
copies it into `_piccoOld` and RED (`Ssd1677Driver.cpp:1455-1457`). The facade answers `displayedFrame() == nullptr`
throughout, so C4 stays silent. The SSD2677 driver ignores `bw` (`Ssd2677Driver.cpp:847-855`) and is not affected.
The app lends the PSRAM arena on this board, so it reaches case 3 only when the arena cannot be allocated.
