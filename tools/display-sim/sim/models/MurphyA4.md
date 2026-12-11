# Murphy M3 (UC8253) and EEGO Reader A4 (UC8279C): model evidence

Model: `sim/models/MurphyA4Model.h` (`MurphyA4KwModel`, with `Uc8253MurphyModel` and `Uc8279cA4Model`).
Boards: `sim/boards/MurphyA4.h` (`murphy-uc8253`, `eego-a4-uc8279c`). Run: `sim/smoke_murphya4.cpp`.

Sources:

- Sheet: `docs/vendor/UC8253.pdf` (UC8253c rev 0.61). "p. n" is the page number at the foot of the sheet's page.
- No UC8279C sheet exists in the repo. The A4 is read with the UC8253 command set as the family reference
  (assumption A-A4-1). The other evidence for the A4 is its driver, whose tables and sequences come from the stock
  firmware (`Uc8279cA4Luts.h:3-7`), and `docs/contributing/eink-controllers.md`.
- Drivers: `freeink-sdk/libs/display/FreeInkDisplay/src/driver/Uc8253MurphyDriver.cpp`, `Uc8279cA4Driver.cpp`;
  tables `src/lut/Uc8253MurphyLuts.h`, `src/lut/Uc8279cA4Luts.h`. Paths below are relative to `src/`.
- Device evidence exists for the Murphy only. The A4 has never run here.

## Commands the model interprets

| Command | Meaning in the model | Sent by | Evidence |
|---|---|---|---|
| hardware reset | Registers to defaults (PSR 0x0F, CDI 0xD7, LUT registers empty), DTM roles untraded, RAM kept | Murphy: `EpdBus::reset()` at `Uc8253MurphyDriver.cpp:197`, `:226`, `:307`, `:362`. A4: a GPIO toggle in `hardwareReset()`, which the bus does not record | Defaults: PSR p. 14, CDI p. 29. RAM kept: A-MUR-3. The Murphy board pushes a marker write from `EpdBus::onReset`; for the A4 see A-A4-2 |
| `0x00` PSR | Byte 0 bit 5 REG: 1 = waveform from the LUT registers, 0 = OTP. Bit 4 KW/R = 1 is KW mode | Murphy `0xFF` (`initController`); A4 `{0x3F, 0x4A}` (`Uc8279cA4Driver.cpp`, `initController`) | p. 14. Both set REG = 1 and KW = 1 |
| `0x10` DTM1 | Whole-plane write of the "OLD" data | Murphy `writePlane` / `writeOldPlane` (`:116-126`, `:255-257`); A4 `writeFrame`, `fillControllerRam`, `writeGray3Page` | p. 20: "In KW mode, this command writes 'OLD' data" |
| `0x13` DTM2 | Whole-plane write of the "NEW" data | Murphy `:259`; A4 `writeFrame`, `sendGray3Plane` | p. 21 |
| `0x20`-`0x24` | LUTC, LUTWW, LUTKW, LUTWK, LUTKK: stored as written; 7-byte groups (group repeat, four phases of level[7:6] and frames[5:0], two state repeats) | Murphy `loadLut` (`:108-114`), lengths 56/42/56/42/42; A4 `loadFullLut`, `loadHalfFullLut`, `loadFastLut`, `loadGrayLut`, `loadGray3Lut`, `loadGray3LightenLut`, 49 or 42 bytes | p. 22-24. Levels 01 VSH darkens, 10 VSL whitens: `Uc8253MurphyLuts.h:13`; the A4's stock tables agree (its to-white record is `0xA4`, its to-black `0x64`: `Uc8279cA4Luts.h:36-39`) |
| `0x50` CDI | Bits 5:4 DDX choose the register of each {NEW, OLD} pair. DDX = 01: 11 -> `0x21`, 10 -> `0x22`, 01 -> `0x23`, 00 -> `0x24`. DDX = 00: the same with both bits inverted | Murphy `0x97`; A4 `0x97` (full), `0xD7` (fast), `0x00` (Gray3) | p. 29. Cross-check for the A4: with `0x00` the model's mapping gives exactly the code table the driver documents from stock (`Uc8279cA4Luts.h:71-74`: 00 hold, 10 black, 01 gray, 11 white-clear) |
| `0x12` DRF | Runs each pixel's register (see "The waveform rule") | Murphy `startRefresh` (`:133-150`); A4 `refresh`, `displayGray` | p. 20 |
| `0x90`/`0x91`/`0x92` | Not modelled: the model warns if one arrives | neither driver | none arrived in any run |
| others (`0x01`, `0x02`, `0x03`, `0x04`, `0x06`, `0x07`, `0x30`, `0x61`, `0x65`, `0x82`, `0xE1`) | Ignored: power, booster, PLL, resolution, VCOM, TCON, deep sleep | both | Nothing in the planes or on the glass depends on them in this model |

Plane layout on the wire:

- Murphy: the controller is 240 x 416 under a 416 x 240 frame. Controller row `cy` is host column `cy`; controller
  column `cx` is host row `239 - cx` (`Uc8253MurphyDriver.cpp:62`, `writeRotated`). A plane is 416 x 30 bytes.
- A4: rows go out bottom-up, followed by 48 padding rows (`Uc8279cA4Driver.cpp`, `writeFrame`; the controller is
  768 x 600, `CONTROLLER_HEIGHT`). The model keeps the first 552 rows and drops the padding.

## The waveform rule

The model decides clean, differential or gray from the four LUT registers as last written, never from which driver
function ran. Per register it merges the phases into runs of one polarity (0 V does not split a run), drops trailing
runs of one frame, and reads the last run: black if it darkens for 8 frames or more, white if it whitens for 12 or
more, else a tone (A-MUR-2). Then, by {OLD, NEW} pair:

- all four registers drive to the NEW value: a clean refresh;
- same-value pairs rest and changed pairs drive to NEW: a differential refresh, judged against the old plane;
- registers only rest or drive to NEW, but more than the changed pairs are driven: also judged as differential
  (the A4's stock DU table drives staying-black pixels again, `Uc8279cA4Luts.h:28-33`);
- any tone, or a register that drives against its NEW bit: a gray refresh; the planes are codes.

What the tables decode to (the trace prints this at every refresh):

| Bank | 00 | 01 | 10 | 11 (old,new) | Result |
|---|---|---|---|---|---|
| Murphy DEFAULT (HALF/FULL, and FAST without `prev`) | black | white | black | white | clean |
| Murphy FAST | rest | white | black | rest | differential |
| Murphy GRAY | rest | tone | tone | tone | gray |
| A4 full (`0x97`) | black | white | black | white | clean |
| A4 fast (`0xD7`) | black | white | black | rest | differential, black redriven |
| A4 Gray3 (`0x00`) | rest | tone | black | white | gray |

## Assumptions

Murphy (a device is available):

- **A-MUR-1** After a DRF, `0x10` and `0x13` trade roles until the next reset. Not in the sheet. Evidence: the
  driver's measurement (`Uc8253MurphyDriver.cpp:354-358`: 28 and 55 where the cold path gives 52 and 35) and
  `docs/contributing/eink-controllers.md:147-150`. Only the warm gray pass depends on it; every B/W refresh resets
  first. Check: AA text page, then compare light and dark gray with `tools/camera-lab` for the warm and cold path.
- **A-MUR-2** The run thresholds: VSH for 8 frames reaches black, VSL for 12 reaches white, a 1-frame run moves
  nothing. Evidence: the measured table in `Uc8253MurphyLuts.h:56` and `:90-91` (VSH black in about 8; VSL 12 frames = 94 %,
  16 = 98 %; 1 frame = 0 %). State repeats and group repeats above 4 are not expanded; no table here uses them.
  Check: none needed for the shipped tables, whose runs are 15, 20 or 1 to 8 frames mixed. A new table with a run
  of 8 to 11 VSL frames would need a camera-lab reading.
- **A-MUR-3** A hardware reset keeps both RAM planes. Nothing here depends on it: the driver rewrites both planes
  after every reset (`:253-259`, `:311-312`, `:367-368`). Check: not needed.
- **A-MUR-4** With REG = 1 the OTP waveform plays no part. The driver writes PSR `0xFF` after every reset. If a DRF
  ever arrives with REG = 0 the model warns and counts an unknown waveform; none did.

A4 (never run here; every item is unverified on hardware):

- **A-A4-1** The UC8279C decodes PSR, CDI/DDX, DTM1/DTM2 and the LUT registers as the UC8253 sheet says. Evidence:
  the stock sequences are self-consistent under that reading (the Gray3 code table above; the fast table's four
  records land on stay-white rest, to-white, to-black, stay-black). Check: first boot of an A4: a FAST page turn
  must leave unchanged white pixels untouched and no ghost of the last page.
- **A-A4-2** The controller is reset exactly when PSR is written. `hardwareReset()` toggles RST by GPIO, which the
  bus does not see; `initController()` always follows it and is the only place PSR is written. Check: code reading
  only (`Uc8279cA4Driver.cpp`, every `hardwareReset` call is followed by `initController`).
- **A-A4-3** A DRF does not trade the DTM roles. The driver writes DTM1 as the old plane after every refresh with no
  reset between page turns (`refresh(bus, fb)`), as stock does. If the roles traded as on the UC8253 (A-MUR-1),
  every second FAST would diff the wrong way. Check: two FAST page turns in a row on a device; the second must be
  as clean as the first.
- **A-A4-4** The thresholds of A-MUR-2 hold for this panel. The stock runs are 36 frames (fast), 22 to 24 (full)
  and 2 to 5 (gray), far from the thresholds; the Dark Mode patch drives staying-black pixels for exactly 8 frames
  (`A4_UC8279C_FAST_DARK_HELD_BLACK_FRAMES`), which the model reads as black. Check: Dark Mode page turns on a
  device, looking for lighter held-black pixels.
- **A-A4-5** CDI resets to `0xD7` (DDX = 01). Only the 4-gray absolute path refreshes without writing CDI after a
  reset (`displayGray`, non-overlay branch), and no scenario here reaches it.

## What the runs show (smoke_murphya4.cpp)

- Scenario 1 (HALF, FAST, FAST async, gray, FAST, FAST, Dark Mode on and off): no violation on either board.
- Scenario 2 (`cleanupGrayscaleBuffers` with a foreign page, or nullptr, after a gray pass): no violation. The
  Murphy does not override the call (`PanelDriver.h:421-424`); the A4 ignores `bw` (`Uc8279cA4Driver.cpp:641-649`).
  Both send nothing.
- Scenario 3 (the facade's secondary lent and scribbled): no violation. The facade hands the Murphy `prev = nullptr`
  once; the driver then loads the DEFAULT bank with DTM1 = DTM2 = the frame (`:235`, `:247`, `:257`): a clean
  refresh instead of the FAST asked for. The A4 never reads `prev`; its old plane is in the controller.
- displayWindow: neither driver overrides it, so it is a FAST `display()` (`PanelDriver.h:64-67`). On the Murphy the
  facade does not swap after it (`FreeInkDisplay.cpp:983-1003`), so the next FAST gets the frame from before the
  window as `prev`: C2 and C1. No app code calls `GfxRenderer::displayWindow` today, so this is latent.
- Checker self-test (a wrong old plane fed behind the driver's back): C2 and C1 fire on both boards, so a zero
  elsewhere is not the model being blind.

## Not covered

- Tone values. A gray pixel is "on a tone", not a level; the model cannot tell light from dark gray or a wrong shade.
- Ghosting, DC balance, temperature, VCOM, border (VBD), power sequencing, busy timing, deep sleep.
- The OTP waveforms of either controller (never used with REG = 1).
- Partial windows `0x90`-`0x92`, DDX[1] = 1, state repeats in LUT groups.
- Murphy: the one-pass text frame (`displayGrayFrameStart`) decodes through the same rule but no scenario here
  runs it; `ghostClearInterval` is 0 in the default config.
- A4: the 4-gray absolute pass, the two-gray "full tone" second refresh, `displayGrayscaleWindow`, the
  `setReaderRefresh` after-UI patch, the idle-hook path of `refresh()`, and `beginGrayscale()`'s stashed base
  (`_basePending`): `Sim::grayPassSequential` stages planes without it, so the driver tones over the last B/W frame.
