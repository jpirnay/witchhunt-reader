# UltraChip X4 model: evidence notes

Model: `sim/models/UltraChipX4Model.h`. Boards: `sim/boards/X4UltraChip.h`. Runs: `sim/smoke_ucx4.cpp`
(`python run_sim.py --tag ucx4 --flavour c3,x4pro,x4c --test sim/smoke_ucx4.cpp`).

Drivers: `Uc8179Driver.cpp` and `Uc8279X4Driver.cpp` in `freeink-sdk/libs/display/FreeInkDisplay/src/driver/`,
selected by `BoardConfig::ACTIVE.displayController` (`FreeInkDisplay.cpp:204-222`).

Sheet: UltraChip UC8179c C0.6, `docs/vendor/UC8179.pdf`. "p. n" is the number at the foot of the sheet's page.
**There is no UC8279 sheet.** For the UC8279 the model uses the UC8179's command set as the family reference. Where
the UC8279 driver shows a difference (a one-byte CDI, another LUT register layout) the model follows what the driver
sends and what its comments record, and the difference is an assumption below.

## Boards

| id | Board, profile | env | PSRAM | Has run here |
|---|---|---|---|---|
| `x4-uc8179`, `x4-uc8279` | `XteinkX4`, `XTEINK_X4` (`BoardConfig.h:1210-1241`) | `default` | no | not known: the X4 at hand may or may not carry one of these chips |
| `x4pro-uc8179`, `x4pro-uc8279` | `XteinkX4Pro`, `XTEINK_X4_PRO` (`:2276-2389`) | `x4pro` | yes | UC8179: yes, in the gray lab (`Uc8179Driver.h:10-13`). UC8279: a field unit (`Uc8279X4Driver.h:17-19`) |
| `x4c-uc8179`, `x4c-uc8279` | `XteinkX4Classic`, `XTEINK_X4_CLASSIC` (`:2430-2486`) | `x4c` | yes | no: experimental |

All three profiles are 800x480 and name the SSD1677; the boot probe replaces the controller and, for the UC8279,
stores VER's LUT_VER byte in `displayControllerVariant` (`BoardConfig.h:1023-1025`, 0 in the profiles: `:1241`,
`:2389`, `:2486`). The UC8279 boards run variant 0x68 (the `kXtfAa68` bank, `Uc8279X4Driver.cpp:89-96`). A 0x02 or
0x03 unit sends the same sequence with `kXtfAa02`, whose tone pushes are 2 frames, not 3.

## Commands the model interprets

| Command | Meaning in the model | Driver | Sheet or device evidence |
|---|---|---|---|
| `0x00` PSR, byte 0 | bit 5 REG: 0 = OTP waveform, 1 = LUT registers. bit 4 KW/R: 1 = two-plane B/W. bit 3 UD: gate scan direction. bit 2 SHL (warned if 0) | UC8179: init `0x3F` (`:151`), `0x1F` before an OTP refresh (`:471`), `0x3F` for gray (`:610`, `:799`, `:899`). UC8279: init `0x37` (`:262`), `0x17` after PON (`:528`), `0x37` for gray (`:807`, `:847`, `:961`) | p. 12 |
| `0x61` TRES | lines of each RAM plane: 600 | `Uc8179Driver.cpp:157`, `Uc8279X4Driver.cpp:266` | p. 8 (command table); "addressed 800x600, 480 visible" `Uc8179Driver.h:65`, `Uc8279X4Driver.h:57` |
| `0x10` DTM1 | writes the OLD plane, lines in the order sent | `streamPlane`: `Uc8179Driver.cpp:353-376`, `Uc8279X4Driver.cpp:335-369`; `fillPlane` `:448`, `:465` | p. 17 "In KW mode, this command writes OLD data" |
| `0x13` DTM2 | writes the NEW plane | same | p. 17 |
| line of a host row | UD = 1: line 479 - y (UC8179 sends rows bottom first, then 120 lines of `0xFF`). UD = 0: line 120 + y (UC8279 sends 120 lines of `0xFF` first). Both are gate 479 - y | as above | p. 12 (UD); upright on a UC8279 unit, `Uc8279X4Driver.cpp:13-17`. The run confirms the mapping: a wrong one fails C1 on the first page |
| `0x12` DRF | the refresh; waveform from REG, planes, window, temperature | UC8179 `:492`, `:634`, `:828`, `:922`; UC8279 `:531`, `:781`, `:851`, `:980` | p. 17 |
| `0x21`-`0x24` | W2W, K2W, W2K, K2K tables. Pair (OLD, NEW): (1,1) `0x21`, (0,1) `0x22`, (1,0) `0x23`, (0,0) `0x24`; bit set = white | UC8179 `:625`, gray bank, `:907`; UC8279 `:768`, `:835`, `:975` | p. 20-23 (names, 7 groups of 6 bytes: level select, 4 frame counts, repeats; `01` VDH, `10` VDL); pair order `Uc8179Driver.cpp:69-77`, `Uc8279X4Driver.cpp:214-217` |
| `0x50` CDI | UC8179: byte 0 bit 3 N2OCP, NEW copied to OLD after a refresh. Sent `0x29` / `0xA9`, both with the bit set | `Uc8179Driver.cpp:464`, `:522`, `:617`, `:806`, `:914` | p. 27; `docs/contributing/eink-controllers.md:81-84` |
| `0x50` CDI, UC8279 | one byte (`0x97`, `0xD7`), no N2OCP: A-UCX4-4 | `Uc8279X4Driver.cpp:489`, `:771`, `:840`, `:968` | none: no sheet |
| `0xE0` CCSET | bit 1 TSFIX: the temperature is TSSET's | UC8179 `:467`, `:620`; UC8279 `:491`, `:970` | p. 38 |
| `0xE5` TSSET | forced temperature, selects the OTP range: `0x1E` (30 C) full, `0x5A` (90 C) fast | UC8179 `:469`, `:622`; UC8279 `:493`, `:972` | p. 39; which waveform a range holds: A-UCX4-1 |
| `0x91` PTIN, `0x92` PTOUT | partial mode on / off | UC8179 `:491`, `:603`, `:520`, `:640`; UC8279 `:516`, `:949`, `:578`, `:982` | p. 36 |
| `0x90` PTL | window: HRST, HRED, VRST, VRED; only pixels inside are refreshed in partial mode. The UC8179's B/W FAST sends PTIN with no PTL: the window is the last one set, the whole panel by default | UC8179 precondition only (`:603-609`); UC8279 `:517-526` (y + 120), `:950-959` | p. 36 (defaults 0..799, 0..599); line numbering: A-UCX4-7 |

Everything else (power, booster, PLL, voltages, `0xE1`, `0xE3`, `0x11`, `0x20` VCOM table, `0x25`) is ignored.

How a refresh is classified, from the stream only:

- REG = 0, TSFIX set, TSSET `0x5A`: differential (OLD vs NEW), limited to the window. If every pixel of the area has
  OLD != NEW (HALF loads OLD with the complement, `Uc8179Driver.cpp:445`, `Uc8279X4Driver.cpp:461`, `:470`) all are
  driven: recorded as clean.
- REG = 0, TSFIX set, TSSET `0x1E`: clean. Any other temperature: clean, counted in `unknownWaveforms`.
- REG = 1: each table is read by A-UCX4-2. K2W to white and W2K to black with W2W / K2K idle or holding: differential
  (the "pre-BW mid" transition after gray, 25 frames). All four to NEW: clean. Anything else: a gray waveform.

Tables as decoded in the runs (`act:tail frames`, 0 none, 1 black, 2 white, 3 tone dark, 4 tone light, 5 mixed):

| Bank | kk | kw | wk | ww |
|---|---|---|---|---|
| UC8179 `kGrayLuts` (`Uc8179Driver.cpp:83-89`) | 0 | 4:2 | 4:1 | 4:1 |
| UC8179 `kGrayPreBwMid` (`:102-108`) | 3:4 | 2:25 | 1:25 | 4:1 |
| UC8179 `kRestTextUc8179` (`:18-33`) | 1:12 | 0 | 5:2 | 2:16 |
| UC8279 `kXtfAa68` (`Uc8279X4Driver.cpp:60-66`) | 4:1 | 4:3 | 4:3 | 3:1 |
| UC8279 `kXtfPreBwMid` (`:73-80`) | 3:4 | 2:25 | 1:25 | 4:1 |
| UC8279 text bank (`kX4ProTextUc8279Zhx`) | 1:15 | 4:2 | 5:4 | 2:20 |

The rest-text row agrees with the driver's own description ("0x21 to white 16, 0x22 rest, 0x23 gray, 0x24 to black
12", `Uc8179Driver.cpp:16-17`).

## Assumptions

Devices at hand: X4, X3, Murphy, T5S3, Picco. An X4 Pro is not. Every check below needs a unit whose boot log names
the controller (`8179_...` or `8279x4_...` busy tags, `docs/contributing/eink-controllers.md:45-46`). If the X4 at hand
is an SSD1677 unit, none of these can be run on it.

- **A-UCX4-1** OTP at a forced 90 C drives only pixels with OLD != NEW; at 30 C it drives every pixel to NEW.
  Evidence: `Uc8179Driver.cpp:119-121` ("the OTP range it selects holds the short partial waveform (per RE)"),
  `:417-428` (with OLD = white, black-to-white never ran: heavy ghosting), `Uc8279X4Driver.h:17-19` (GC full, DU
  partial confirmed on a 0x02 unit). Check: UC8179 or UC8279 X4 / X4 Pro; lab frame (`displayLabFrame`-style) with
  OLD = NEW = white over a black page at TSSET `0x5A`: nothing may change; at `0x1E` the page clears.
- **A-UCX4-2** A table's last run of one polarity of 10 frames or more reaches black or white; a shorter one leaves a
  tone or holds. Level 1 (VDH) darkens, level 2 (VDL) whitens. Evidence: the sheet's level codes (p. 20); the tables
  above separate cleanly (full swings 12-25 frames, tones 1-4); the rest-text comment. Check: none short; a photo
  after each bank on an UltraChip unit.
- **A-UCX4-3** N2OCP copies the whole NEW plane to OLD after every DRF in KW mode. Evidence: p. 27 says "after display
  refresh" and no more; the X3 driver relies on it after FAST, HALF and one-pass (`eink-controllers.md:84-86`).
  Check: the X3 at hand carries a UC8179c: skip the DTM1 rewrite after a LUT-register (gray) refresh and after a
  windowed partial, then FAST: a ghost means no copy there. Result-neutral here: every run gives the same counts with
  N2OCP forced off or on, on both chips.
- **A-UCX4-4** The UC8279's one-byte CDI has no N2OCP. Evidence: none; `eink-controllers.md:83-84` says the same.
  Check: UC8279 unit; one FAST with `displayFinish()`'s DTM1 write skipped, then another FAST: a ghost of the first
  page means no copy. Result-neutral here (as A-UCX4-3).
- **A-UCX4-5** UC8279 tables are groups of 7 bytes: a count, four phases of `level << 6 | frames`, two counts; each
  group runs once. Evidence: `makeQualityBank()` builds exactly that (`Uc8279X4Driver.cpp:114-210`), and `kXtfPreBwMid`
  read this way gives the same 25 / 25 / 4 frames as the UC8179's `kGrayPreBwMid`. What bytes 0, 5 and 6 count is not
  known (always 1). Check: a UC8279 sheet; no device check is short.
- **A-UCX4-6** A short push to black on a pixel a gray waveform left on a tone returns it to black when it is at least
  as long as that waveform's longest tone push (K2K: 4 frames against 1-3). Evidence: the stock transition is built
  that way (`Uc8179Driver.cpp:98-108`, `Uc8279X4Driver.cpp:68-80`). Check: any UltraChip X4-family unit; gray pass,
  FAST, photo of the old text's edges. Without it the model reports C5 (gray left) after every gray pass, never C1/C2.
- **A-UCX4-7** PTL's line numbers count RAM lines in the order a plane is sent. Evidence: the UC8279 driver adds its
  120-line offset to y (`Uc8279X4Driver.cpp:507-515`) and its window was confirmed on hardware (`Uc8279X4Driver.h:18`).
  Check: UC8279 unit; `displayWindow` over a box near the top edge.

## Results (2026-12-09, SDK as pinned in the main checkout)

Counts are violations (pixels). "2" is the negative test, "2n" the same with `nullptr`, "3" the #1067 shape.

| Board | 1 ordinary | 2 cleanup(stale), next FAST | FAST after that | 2n | 3 lend, gray pass, FAST |
|---|---|---|---|---|---|
| `x4-uc8179` | clean | C2 1 (35,516), C1 1 (9,071), C5 1 | C2 1 (9,071), C1 1 (4,333) | clean | C2 1 (46,623), C1 1 (7,748); next FAST C2 1 (7,748), C1 1 (3,916) |
| `x4-uc8279` | clean | the same counts | the same | clean | the same counts |
| `x4pro-uc8179` | clean (incl. two single-push gray frames) | clean: `bw` skipped | clean | clean | not run: PSRAM arena |
| `x4pro-uc8279` | clean | C2 1 (35,516), C1 1 (9,071), C5 1 | C2 1 (9,071), C1 1 (4,333) | clean | not run |
| `x4c-uc8179` | clean | clean: `bw` skipped | clean | clean | not run |
| `x4c-uc8279` | clean | as `x4pro-uc8279` | the same | clean | not run |

- Run 1 on every board: zero C1-C5. Dark Mode on and off each cost one clean refresh (the 2 "promoted").
- Run 2: after `cleanupGrayscaleBuffers(stale)` the next FAST is the pre-BW-mid transition, which diffs against
  DTM1 = the stale page. The UC8179 without PSRAM writes DTM1 := DTM2 := bw (`Uc8179Driver.cpp:1124-1125`); with
  PSRAM its own restore ran and it returns before that (`:1121`). The UC8279 writes DTM1 := bw on every board
  (`Uc8279X4Driver.cpp:1011`), over the base it restored itself (`:876-877`), PSRAM or not.
- The wrong pixels do not heal on the following FASTs: each one corrects only the pixels its own page changes.
- Run 3: the lend scribbles the secondary, `cleanupGrayscaleWithPreviousBuffer()` hands it to the driver, and both
  chips take it as the baseline. The #1067 mechanism reaches a C3 X4 with either UltraChip controller.
- Run 4 (extra): FULL and a window are clean (the UC8179 has no window: a whole-panel FAST; the UC8279 refreshes the
  window only). The UC8279's on-panel text pass, driven by hand on the PSRAM boards, is clean and ignores `bw`
  (`Uc8279X4Driver.cpp:991-996`).

## What the model does not cover

- Tone levels: gray is one mask bit, not a level. Charge, DC balance, ghosting by wear, and whether a waveform is long
  enough at a temperature are outside it.
- The OTP contents (A-UCX4-1) and anything a UC8279 sheet would settle (A-UCX4-4, A-UCX4-5).
- Hardware reset and deep sleep: the recording bus keeps no reset in the write stream, so the model's registers do
  not return to their defaults when the driver resets (`Uc8179Driver.cpp:204`, `:237`, `:258`, `:1021`;
  `Uc8279X4Driver.cpp:305`). The drivers rewrite every register the model reads before the next refresh. RAM is taken
  as kept.
- Power state (PON / POF), the border (BDV, `0x25`), the VCOM table (`0x20`), voltages, PLL, `0xE1`, and `0x11` (the
  UC8279 text pass sends it after each plane, `Uc8279X4Driver.cpp:773-776`).
- Plane data sent in partial mode with a window smaller than the panel (never sent; the model warns).
- KWR mode, SHL = 0, DDX[0] = 0 (never sent).
- Four-tone images: the Direct and Absolute passes, the quality bank with `0x22` / `0x23` exchanged, the X4 Pro
  image packet, the UC8179's direct-gray reconfiguration, gray-16 images, lab frames. Not exercised.
- Whether the text passes compose the right planes (`X4ProTextAa`, `RestTextAa`): the model only applies the tables
  to what was sent. `composesOnePassText()` is false for both drivers, so the host-composed one-pass mask does not
  exist here; the UC8179's single-push gray frame exists on the X4 Pro only (`Uc8179Driver.cpp:866-868`).
- Dark Mode gray passes, single-buffer builds, the 0x02 / 0x03 UC8279 variant.
