# Solomon Systech drivers vs datasheets: SSD1677 and SSD2677

Fable review, 2026-12-03. The main session saved this from the reviewer's hand-back, because the reviewer could
not write files. Read-only: nothing was edited, built or run on a device.

**Main-session checks:**
- The SSD1677 sheet's "Maximum 20MHz for write" (p. 5).
- `0x10` deep sleep: `0x01` on Picco panels and `0x03` elsewhere (`Ssd1677Driver.cpp:1442`). `eink-controllers.md` says `0x01` for all.
- The Picco gate bytes `01 8F 02` (`:480`), and FAST `0xFC` with HALF temperature `0x5A` (`:91-95`).
- DOC-03 (my README line). Fixed in PR #1019.

- SDK: `freeink-sdk/` at aa0074c6, the pin on master on 2026-12-03. Paths are relative to the SDK root unless they start with `fw:`, this
  repository.
- Sheets: `ssd1677.pdf` Rev 1.0 Nov 2018; `SSD2677.pdf` Rev 1.0 Mar 2024.
- Page references are the printed page ("P 28/47").
  - In `ssd1677.pdf` the PDF index is the printed page minus one from page 3 on (the file has 46 pages).
  - In `SSD2677.pdf` the two are equal.

**Limit of this review.** No `pdftoppm` on this machine, so no PDF page could be rendered; the reviewer worked
from text extraction (`pdftotext -layout`). Three items depend on a table or figure whose columns the extraction
detaches, and are marked "by column order":
- the SSD1677 SPI timing table (P 44/47);
- the SSD2677 SPI timing table (P 31/35);
- the SSD2677 reset figure (P 27-28/35).

Check those on the PDF before acting on them.

**How the `0x22` byte of the SSD1677 was read.**
- The sheet lists only twelve values (P 28/47), not the bits.
- The listed values fit one bit per stage:

  | Bit | Stage |
  |---|---|
  | 0x80 | clock on |
  | 0x40 | analog on |
  | 0x20 | load temperature |
  | 0x10 | load LUT from OTP |
  | 0x08 | display mode 2 |
  | 0x04 | display |
  | 0x02 | analog off |
  | 0x01 | clock off |

- 0x91, 0x99, 0xB1, 0xB9, 0xC7, 0xCF, 0xF7 and 0xFF all decode that way.
- The driver's 0xFC, 0xD7, 0xDC, 0xDF, 0x1C, 0x34, 0xD4, 0xCC, 0xE4 and 0xC4 are not in the sheet's list. Every
  statement below about what such a value does is that inference.

## Ranked summary

| # | ID | Title | Category | Boards | Expected effect |
|---|---|---|---|---|---|
| 1 | S1677-01 | Booster and clock stay on after every FAST; no idle power-off | missed optimisation (power) | X4 | 2.0 mA typ vs 25 µA typ (sheet) while a page is read |
| 2 | S1677-02 | FAST reloads temperature and OTP LUT on every page; the 0x1C shortcut runs on a stale 90 °C | missed optimisation, plus a bug in the opt-in path | X4, X4 Pro, X4C | up to the SDK's own ~85 ms per page turn |
| 3 | S2677-01 | No early power-on, and a blocking power-off, on reader pages | missed optimisation | Picco SE0400 | image up to ~80 ms earlier per page turn; ~230 ms less blocking |
| 4 | S1677-03 | X4 ships at 40 MHz, twice the sheet's write limit; X4 Pro and X4C run at 10 MHz, half of it | risk + suboptimal + doc error | X4, X4 Pro, X4C | 38 ms per page turn on the S3 boards; silent RAM bit errors on the X4 |
| 5 | S1677-04 | RAM ping-pong for display mode 2 is unused | missed optimisation (experiment) | X4 first | one 48 KB upload per page turn; FAST no longer needs the host's `prev` |
| 6 | S1677-05 | Picco YRD/DEPG gate count bytes are outside the sheet's range | risk | Picco YRD0426, DEPG0397 | unknown; possibly every frame 40 % longer than needed |
| 7 | S2677-02 | The Sticky's "OTP waveform codes" are forced temperatures | doc error + suboptimal | Sticky SSD2677 | wrong waveform bucket below 21 °C and above 30 °C |
| 8 | S1677-06 | The Picco sends deep-sleep value 0x01, which the sheet does not define; our doc says 0x01 for all | risk + doc error | Picco SSD1677 | maybe 25 µA instead of 1 µA in device sleep |
| 9 | S2677-03 | Commands and values the SSD2677 sheet reserves | risk (stock parity) | Picco SE0400, Sticky | none known; two init writes may be dead |
| 10 | S2677-04 | Hardware reset and init on every waveform change | suboptimal (experiment) | Sticky SSD2677 | ≥160 ms per FAST/FULL/gray change |
| 11 | S2677-05 | Reset timing and SPI setup/hold against the sheet | risk | Picco SE0400, Sticky | none seen |
| 12 | S1677-07 | Small items (0x1A byte count, reserved TB bit, per-byte SPI transactions, init auto-fill, ...) | suboptimal / doc | various | a few ms, or wording |
| 13 | DOC-01..04 | Doc and comment errors | doc error | | |

## SSD1677

### S1677-01: the X4 leaves booster and clock on after every FAST and never powers them down while awake

- **Category:** missed optimisation (power).
- **Confidence:** behaviour confirmed by reading both. The current figure is the sheet's no-load value and needs a measurement.
- **Driver:**
  - `Ssd1677Driver.cpp:94`: FAST = 0xFC.
  - `:710-711`: `sequencePowersOff = (seqOverride & 0x03) != 0`, so `_isScreenOn` stays true after 0xFC.
  - `:810-828`: `powerOffController()` exists (`0x22 = 0x03`, `0x20`).
- **Firmware:**
  - `fw:lib/hal/HalCapabilities.h:261-264`: `powersPanelOffWhenIdle()` lists only the Murphy, the X3 and the UC8279C.
  - `fw:src/main.cpp:611-627`: `powerOffPanelWhenIdle()` returns at once on every other board.
- **Sheet:**
  - P 43/47, DC characteristics: "Islp_VCI Sleep mode current ... DC/DC off, No clock ... RAM data access: 25 typ, 40 max uA"; "Iopr_VCI Operating Mode current VCI=3.0V: 2.0 mA".
  - P 28/47: 0xFF is the mode-2 sequence that ends in "Disable Analog, Disable OSC". 0xFC leaves both stages out.
- **What we do:** after a page turn, the X4's SSD1677 keeps its oscillator and DC/DC running until the next HALF or FULL (0xD7 and 0xF7 carry the two disable bits), or until device sleep. With the Sunlight Fading Fix off, that is the whole time a page is being read.
- **What the sheet offers:**
  - `0x22 = 0x03` + `0x20` drops to sleep mode with RAM kept.
  - The next 0xFC carries clock-on and analog-on itself.
  - `beginPowerOn()` (`:795-802`, already called by the reader through `fw:src/activities/reader/ReaderUtils.h:79`) hides the ramp behind the page render.
- **Gain:** about 2 mA at 3 V for every second awake between page turns (sheet typical, no panel load). Inference: the real figure with the booster loaded is probably higher. The code does not show what share of the X4's reading current that is.
- **Harm to check:** the first FAST after a power-off runs its waveform straight after the rails come up. The X3 pays 128 ms for its power-up (`HalCapabilities.h:266-272`), which is why it waits 120 s.
- **Test:**
  1. Measure current on the battery line with the X4 idle on a page, before and after `powerOffBetweenFrames()` through the serial API.
  2. Time `0x22 = 0xC0` + `0x20` to BUSY low from rails down. The "Wait complete: gray power-on" log line already prints it.
  3. If the saving is real, add the X4 to `powersPanelOffWhenIdle()` with the X3's 120 s, and look at the first page turn after it.

### S1677-02: FAST reloads temperature and OTP LUT on every page turn; the shelved 0x1C shortcut runs on a stale forced temperature

- **Category:** missed optimisation, and a bug in the opt-in path.
- **Confidence:** the sheet semantics are confirmed. The cause of the upstream ghosting is an inference. The gain is the SDK's own figure.
- **Driver:**
  - `Ssd1677Driver.cpp:91-95`: HALF temperature 0x5A, FULL 0xF7, FAST 0xFC, HALF 0xD7.
  - `:696-699` and `:756-758`: HALF writes `0x1A = 0x5A`.
  - `:753-754`: FULL = 0x34. `:769-770`: shortcut FAST = 0x1C.
  - `:385-404`: the shortcut, with its "~85 ms/refresh win" and its "ghosting / blotching reports on some panels".
  - `:623-626`: `restoreInternalTemperature` writes `0x18 = 0x80`.
- **Sheet:**
  - P 26/47: "1A Temperature Sensor Control (Write to temperature register) A[11:0] = 7FFh [POR]", two data bytes.
  - P 18/47: "value (DegC) = + (Temperature value) / 16".
  - P 19/47: "According to read temperature and display mode selection, search LUT in OTP from TR0 to TR33".
  - P 41/47 flow: step 4, "Load waveform LUT ... by Command 0x22, 0x20 or by MCU, Wait BUSY Low"; then step 5, "Drive display panel by Command 0x22, 0x20".
  - P 17/47: the loaded set is 112 bytes, including gate, source and VCOM levels.
- **Three points follow:**
  1. **0x5A is 90 °C.** `0x1A = 0x5A` is a forced 90 °C (0x5A0 / 16), so HALF is the OTP mode-1 waveform chosen for 90 °C. No doc of ours says so; the config comment calls it "temperature byte".
  2. **The shortcut never replaces the forced value.**
     - In the shortcut path, HALF is 0xD4 (no load-temperature stage) and FAST is 0x1C (LUT load, no temperature). Only FULL (0x34) senses again.
     - An X4 starts every wake with a HALF (`:956-963`). So every FAST after it picks the mode-2 waveform for 90 °C at room temperature, until some FULL runs.
     - A hot-range waveform is normally the shortest one. That would explain both the "saving" and the ghosting upstream reported, with no fault in 0x1C itself.
     - `restoreInternalTemperature` does not help: 0x18 selects the sensor, it does not read it.
  3. **The sheet loads the LUT once, then drives.** The default path redoes sensor read, OTP search and LUT load on every page (0xFC).
     - Between two FASTs with no HALF, FULL or gray pass in between, the LUT register already holds the mode-2 set. Per the sheet, 0xCC (or 0x0C on live rails) is enough.
     - 0xDC keeps the LUT load and drops only the sensor read.
     - Reload with 0xFC after a HALF, FULL or custom LUT (the driver tracks all three), and every N minutes for temperature drift.
- **Gain:** up to the ~85 ms per page turn the SDK quotes for 0x1C (`docs/deferred-refresh-migration.md:84-92`), on a FAST measured at 476-529 ms. How the 85 ms splits between the sensor read, the LUT load and a shorter stale waveform is unknown.
- **Test** (X4, serial log, no scope needed):
  1. After a FULL, time BUSY for FAST with 0xFC, 0xDC, 0xCC and 0x1C.
  2. Run a HALF, then time 0x1C again. If the post-HALF 0x1C is shorter than the post-FULL one, point 2 is proven.
  3. Then run a long reading session with "0xCC, plus 0xFC every 5 minutes and after any other waveform", and watch for ghosting.
  - This changes which stored waveform runs, not its timing, so under the SDK's change policy it is a device experiment only.

### S1677-03: SPI clock. The X4 ships at 40 MHz, twice the sheet's limit; X4 Pro and X4 Classic run at half of it

- **Category:** risk (X4), suboptimal (X4 Pro, X4C), doc error.
- **Confidence:** fSCL confirmed. Setup and hold read by column order.
- **Code:**
  - `libs/hardware/BoardConfig/include/BoardConfig.h:1181`: `XTEINK_DISPLAY_SPI_HZ = 10000000`.
  - `:1199-1205`: X4 at 10 MHz, or 40 MHz with `FREEINK_X4_OVERCLOCK_SPI`.
  - `:2287` and `:2437`: X4 Pro and X4C at 10 MHz.
  - `fw:platformio.ini:416-420`: the `[c3]` section sets `-DFREEINK_X4_OVERCLOCK_SPI`, so the shipped X4 runs at 40 MHz.
- **Sheet:**
  - P 5/47: "MCU interface: SPI serial peripheral, Maximum 20MHz for write".
  - P 44/47, write mode, by column order: tCSSU 20, tCSHLD 20, tCSHIGH 100, tSCLCYC 50, tSCLHIGH 25, tSCLLOW 25, tSISU 10, tSIHLD 40 ns. Read mode fSCL 2.5 MHz.
- **What we do vs the sheet:**
  - **X4 at 40 MHz:** cycle 25 ns (min 50); high and low 12.5 ns (min 25); data hold 12.5 ns (min 40). The controller cannot report a bad RAM byte, and the driver never reads RAM back. An error would show only as stray pixels, most likely when cold or at low battery.
  - **The comment is wrong:** `platformio.ini` says the flag raises the clock "from the in-spec 20 MHz", but the default it replaces has been 10 MHz since the upstream resync. Today the choice is 10 or 40 MHz; the sheet's own maximum, 20, cannot be selected.
  - **X4 Pro and X4C at 10 MHz:** the 96,000 bytes of a FAST take 76.8 ms, against 38.4 ms at 20 MHz. The value is shared with the UC8179/UC8279 batches; `Ssd1677Driver::spiHz()` (`Ssd1677Driver.cpp:439-441`) could return its own clock.
  - **Note on 20 MHz:** if tSIHLD is 40 ns, mode 0 with a symmetric clock meets it only up to 12.5 MHz (data changes on the falling edge, half a period after the rising one). Every open SSD1677 driver the reviewer knows runs at 20 MHz, so the row may be conservative. Still, "20 MHz is in spec" holds for fSCL only.
- **Gain or harm:**
  - 38 ms per page turn on SSD1677-batch X4 Pro and X4C units, at 20 MHz.
  - On the X4, 40 MHz saves 19.2 ms per FAST against 20 MHz and 57.6 ms against 10 MHz, at an unquantified error risk.
- **Test:**
  - The sheet has RAM read-back: P 29/47 "27 Read RAM ... The 1st byte of data read is dummy data", and P 33/47 "41 Read RAM Option".
  - Write a pseudo-random plane at 40 MHz, read it back bit-banged on the data pin below 2.5 MHz, and compare. `epdReadId3Wire()` at `Ssd1677Driver.cpp:185-237` is the pattern; it is compiled for Picco and Sticky only.
  - Repeat cold and at low battery.
  - Zero mismatches over a few hundred planes would be real evidence for keeping 40 MHz. Today there is none.

### S1677-04: RAM ping-pong for display mode 2 is unused

- **Category:** missed optimisation, device experiment.
- **Confidence:** plausible. The sheet names the feature without describing what it does.
- **Driver:**
  - `Ssd1677Driver.cpp:1005` and `:1020-1024`: each FAST uploads BW from `fb` and RED from `prev`, 96 KB.
  - `:1037-1042`: with no `prev`, the driver rewrites both planes after the refresh, another 96 KB.
- **Firmware:** `fw:docs/secondary-buffer-management.md:423`: on an X4, a FAST downgraded for lack of a baseline took ~1755 ms, against ~476 ms.
- **Sheet:**
  - P 32/47, command 0x37 "Write Register for Display Option": "F[6]: RAM Ping-Pong for Display Mode 2, 1: RAM ping-pong enable, 0: RAM ping-pong disable ... RAM ping-pong function is not support for Display Mode 1".
  - The same page: "A[7:0]~J[7:0] can be stored in OTP".
  - P 30/47: command 0x2D reads the register back.
- **What it could do:**
  - On other Solomon parts (from memory, not from this sheet), this bit makes the controller keep the previous image itself after a mode-2 update, so the host writes only the new frame.
  - The X4's FAST is mode 2 (0xFC has the 0x08 bit); HALF and FULL are mode 1.
  - If it works here, a FAST needs one plane upload and no longer depends on the host's secondary framebuffer. That dependence is why a released secondary buffer costs a HALF today.
  - The panel's OTP may already have the bit set; nobody has read it.
- **Gain if it works:** 48,000 bytes less per page turn (9.6 ms at 40 MHz, 19.2 ms at 20 MHz, 38.4 ms at 10 MHz), and no downgraded FAST after the secondary buffer was lent or released.
- **Harm:** 0x37 also carries the display-mode bit of each waveform set (bytes B to F). Writing it blind could change which sets are mode 1 and which mode 2. Read 0x2D first, then write back the same bytes with only F[6] changed.
- **Test:**
  1. Read 0x2D on an X4 (11 bytes).
  2. Run three FASTs that write BW only and never touch RED, with a moving block.
  3. With ping-pong, the old block clears on each turn; without it, the second turn leaves the block behind.

### S1677-05: Picco YRD0426/DEPG0397 driver-output bytes are outside the sheet's range

- **Category:** risk (stock parity).
- **Confidence:** confirmed that the bytes are out of range. The effect is unknown.
- **Driver:**
  - `Ssd1677Driver.cpp:479-485`: `{0x01, 3, {0x01, 0x8F, 0x02}}`, plus `0x45 = 01 8F 00 00` and `0x4F = 01 8F`.
  - The OPM list beside it (`:486-491`) sends `DF 01 02`.
- **Sheet:**
  - P 22/47: "01 Driver Output control ... A7..A0 / 0 0 0 0 0 0 A9 A8 ... MUX Gate lines setting as (A[9:0] + 1)".
  - P 36/47: "Multiplex ratio (MUX ratio) from 300 MUX to 680MUX".
  - P 39/47: Y address at most 2A7h.
- **What we do:**
  - Low byte 0x01, high byte 0x8F. Per the sheet, that is A[9:0] = 0x301: 770 gate lines, on a 480-line glass and a 680-line chip, with three bits set that the sheet shows as 0.
  - Read big-endian it would be 0x018F, or 400 lines. That cannot be what happens, because the bottom 80 rows do paint.
  - The OPM list encodes 479 the sheet's way.
  - The Y window and counter bytes have the same shape, but `setRamArea()` overwrites them before any RAM write. The `0x01` value stays.
- **Possible harm (inference):** if the chip clamps to 680, it scans 200 lines that do not exist, and every frame of every waveform is about 40 % longer than with 479.
- **Also:** `:526-536` (`stockGateOutput`) can never run, because `_cfg.piccoWaveforms` returns at `:511`.
- **Test** (YRD or DEPG unit): time a FAST with the stock bytes and with `DF 01 02`.
  - If the time drops, the stock waveforms were tuned on the long frame. That makes this a waveform experiment under the SDK's change policy, not a free win.
  - If it does not drop, record that the chip ignores the excess.

### S1677-06: Picco deep sleep sends 0x01; the sheet defines only 0x03

- **Category:** risk.
- **Confidence:** confirmed that the value is undefined. The effect is unknown.
- **Driver:** `Ssd1677Driver.cpp:1441-1442`: `bus.data(_cfg.piccoWaveforms ? 0x01 : 0x03)`.
- **Sheet:**
  - P 24/47: "10 Deep Sleep mode ... A[1:0]: 00 Normal Mode [POR], 11 Enter Deep Sleep Mode. After this command initiated, the chip will enter Deep Sleep Mode, BUSY pad will keep output high."
  - P 43/47: sleep mode 25 µA typ; deep sleep 1 µA typ, and "Cannot retain RAM data".
- **What we do:**
  - The X4, X4 Pro, X4C and Sticky send 0x03, as the sheet says.
  - Picco panels send 0x01. On other Solomon parts that is a RAM-retaining sleep; this sheet does not list it.
  - The Picco has no panel power-enable pin (`BoardConfig.h:2100`), so the controller stays on its supply through device sleep.
- **Harm if 0x01 is ignored:** about 24 µA more in device sleep (25 µA sleep mode, against 1 µA).
- **Test:**
  - After `deepSleep()` on a Picco SSD1677 unit, read the BUSY pin. The sheet says it stays high in deep sleep; low means the chip did not enter it.
  - Or compare sleep current with 0x01 and with 0x03.

### S1677-07: small items

| Item | Driver | Sheet | Note |
|---|---|---|---|
| `0x1A` gets one byte | `Ssd1677Driver.cpp:697-698`, `:756-757` | P 26/47: two bytes, A[11:4] then A[3:0] | It works (HALF differs visibly); the low nibble keeps its last value. Document 0x5A as 90 °C. |
| `0x21` gets a second byte | `:483` (Picco init), `:622` | P 27/47: one byte, A[7:0] | The extra byte is outside the sheet; harmless so far. |
| mirrorY sets TB | `:58`, `:537` | P 22/47 "TB = 1, Reserved"; P 36/47 "Option TB = 1 is reserved" | No board of ours sets mirrorY (all `NO_FLIP`). Latent. |
| Comment "SM=1 interlaced" | `:57` | P 36/47: "When SM is set to 0, left and right interlaced is performed" | The comment is the wrong way round. The value 0x02 is stock. |
| Names of 0x46/0x47 | `:43-44` (0x46 = BW, 0x47 = RED) | P 34-35/47 call 0x46 "Auto Write RED RAM" and 0x47 "Auto Write B/W RAM"; the flow on P 41/47 says the opposite | The sheet contradicts itself. Both get 0xF7 here, so there is no effect. Do not rely on the names. |
| Init auto-fills both planes, then the first paint rewrites both | `:544-550`, `:1001-1003` | P 41/47 lists the fill in the init flow | Two BUSY waits at every boot and wake, for nothing. Their length is already in the log ("CMD_AUTO_WRITE_*"); read it before deciding. |
| LUT and voltages go out one byte per SPI transaction | `:1414-1427`, `bus/EpdBus.cpp:296-301` | No CS rule against a burst (P 12/47) | About 115 lock/CS cycles per gray pass; `bus.data(ptr, 105)` does it in one. A few ms (estimate). `setRamArea()` (`:573-594`) adds 18 more per call. |
| Absolute gray complements each plane on the host | `:1130-1145` | P 27/47: 0x21 "1000 Inverse RAM content", per plane | `0x21 = 0x88` inverts both planes on the chip, so the chunked loop and its stack buffer go away. Small. |
| HV-ready and VCI detection unused | none | P 21/47, P 25/47 (0x14, 0x15); P 31/47 (0x2F status bits) | A read-back diagnostic for "is the booster up before the gray waveform" (`grayPowerUpFirst`, `Ssd1677Driver.h:51-58`), which today trusts BUSY alone. |
| Temperature read unused | none | P 26/47 (0x1B) | The firmware has no panel temperature. Needed only if S1677-02 point 3 wants a drift check. |
| Gate count as a scan limit | `:534-535` | P 36/47: MUX 300 to 680 | New evidence on the settled window question: the sheet has no partial-scan command, and the MUX ratio is its only control over how many lines are scanned (from G0, at least 300). Not tried in the measurement on record. Low expectation; experiment only. |

## SSD2677

**What the sheet describes:**
- A colour (Spectra 3100) part: one RAM of 2 bits per pixel (P 11/35, P 20/35), and four "Gray" outputs chosen by the pixel code.
- OTP waveforms, and no documented LUT register.

**What the driver does instead:**
- It uses the 2-bit code as (previous, target), and gets a differential B/W refresh from four transition tables.
- That use is not in the sheet.

**What does apply as written:** PSR, PWR, BTST, PON/POF/POFS, DSLP, DTM, DRF, AUTO, PLL, CDI, TRES, GSST, PTLW, REV, TSC, CCSET, TS_SET, and the on/off sequences.

**A consistency check that came out well:** `0x30 = 0x04` on the Picco is 75 Hz (P 20/35). The driver's measured 13.6 ms per frame (layout comment in `lut/Ssd2677Luts.h`) is 73.5 Hz.

### S2677-01: Picco SE0400 reader pages: no early power-on, and the power-off is waited out

- **Category:** missed optimisation.
- **Confidence:** confirmed by reading both. The gain needs the log.
- **Driver:**
  - `Ssd2677Driver.cpp:348-355`: `powerOn()` sends PON and waits for BUSY.
  - `:388-401`: `startRefresh()` loads the LUT, waits for PON, then DRF.
  - `:403-408`: `finishRefresh()`, then `powerOff()` with a BUSY wait (`:340-346`).
  - `:579-581`: the rest pass sends PON before the upload ("stock reader pages power off").
  - `Ssd2677Driver.h` has no `beginPowerOn()`; the base class's is a no-op (`PanelDriver.h:60`). Yet the firmware calls it on every page turn (`fw:src/activities/reader/EpubReaderActivity.cpp:4593`, `:4621`, `:4658`).
  - Measured figures: "308 ms + 13.6 ms per frame on a Picco" (layout comment, `lut/Ssd2677Luts.h`), and "the rails to discharge (~230 ms)" (`Ssd2677Driver.cpp:1288`).
- **Sheet:**
  - P 19/35: "PON Include booster on, VSH1/VSH2/VSL regulator on. With default BTST, timing is >80ms".
  - P 28/35, off sequence: one frame, 20 ms, T_VDS_OFF, T_VDPG_OFF, 80 ms.
  - P 18/35: "register and SRAM data will keep until VDD off".
  - P 14/35, note (1): "The driver IC will not response to all read & write commands during BUSY_N=0".
  - P 30/35: operating current 1 mA typ; sleep 20 µA typ.
- **What we do:**
  - A reader page powers the rails up only after the page is rendered. That takes 80 ms or more by the sheet, and about 78 ms (308 − 230) by the driver's own two measurements.
  - After the waveform, it powers them down again and waits ~230 ms for BUSY.
  - That pair is the 308 ms fixed part of every refresh.
- **What the sheet allows:**
  1. PON can start when the key is pressed, as the SSD1677 driver does (`Ssd1677Driver.cpp:795-802`). The chip keeps RAM and registers, nothing has to be sent while it ramps, and the render overlaps the ramp. Stock's own AA path powers on before the upload, so PON followed by DTM is a known-good order.
  2. POF needs no host wait. The gray16 path already fires it and lets the next bus access settle (`:1287-1295`).
  3. AUTO (0x17 = 0xA5, P 20/35: "PON > DRF > POF") does the whole turn-off refresh as one command, with one BUSY edge. Small: it saves two host wake-ups.
- **Gain:**
  - The image starts min(render time, PON time) earlier on each page turn: up to ~80 ms.
  - About 230 ms less blocking in `displayFinish()` per page. That matters to the pre-render and to held-key paging, not to a single turn.
- **Not proposed:** shortening the BTST soft-start phases (A = 0x0F is 40 ms + 40 ms; the sheet allows 10 ms steps, P 19/35), or 85 Hz in 0x30. Both are analog or waveform timing, so device experiments only.
- **Test** (retail Picco, SE0400):
  1. Read the " SSD2677 power on" and " SSD2677 power off" wait lines for the real PON and POF times.
  2. Add `beginPowerOn()` (PON through `cmdNoWait`).
  3. Compare key-to-image time over 20 page turns.

### S2677-02: the Sticky's "OTP waveform codes" are forced temperatures

- **Category:** doc error, and suboptimal.
- **Confidence:** the semantics are confirmed by reading both.
- **Driver:**
  - `Ssd2677Driver.cpp:59-66`: "Stock's OTP waveform codes (0xE6) for 21..30 C: full 0xEE, partial 0x19 ... picks E8/EB/EE/F1 and 08/0F/19/23 by <11/11-20/21-30/>=31 C", gray 0xFA or 0xF1.
  - `:175-186`: `0xE0 = 0x12`, `0xE6 = code`, `0xA5`.
- **Sheet:**
  - P 25/35: "E0 CCSET ... A[1] ~ TSFIX, 1: Use command 0xE6 TS_SET [7:0] value".
  - P 26/35: "E6 TS_SET Manual input temperature value. This command is to force the TS value ... 8-bit binary value and it is 1degC per step ... E7h -25 ... 19h 25".
  - P 21/35: "40 TSC ... the temperature value can be read in 1degC step".
- **What it means:**
  - The codes are temperatures. 0x19 is 25 °C, and stock's 08/0F/19/23 are 8, 15, 25 and 35 °C: one representative temperature per bucket.
  - 0xEE is −18 °C; E8/EB/EE/F1 are −24, −21, −18 and −15 °C; 0xFA is −6 °C.
  - Inference from these values: the panel's OTP keeps the partial waveforms in the positive range and the full and gray ones in the negative range. The host picks one by lying about the temperature.
  - `0xE0 = 0x12` sets TSFIX plus bit 4, which the sheet shows as 0. Command 0xA5 is not in the sheet.
- **What we do:** always use the 21-30 °C bucket, because reading 0x40 was judged impossible on the shared bus mid-run. But `stickyHasSsd2677()` already does a half-duplex read at boot and restarts the bus (`Ssd1677Driver.cpp:249-272`). One read of 0x40 there, per boot and wake, would give stock's bucket.
- **Harm today:** a Sticky below 21 °C or above 30 °C runs the room-temperature waveform: under-driven when cold, over-driven when warm.
- **Test** (Sticky SSD2677 unit; experimental board, none has run here):
  1. Read 0x40 at boot and log it.
  2. Compare a FAST at 10 °C with code 0x19 and with 0x08.

### S2677-03: commands and values the sheet reserves

- **Category:** risk; all stock parity.
- **Confidence:** confirmed by reading both.
- **Sheet:** P 14/35: "The bit which has been written as "0" or "1" in Table 7-1 must be followed. Otherwise, device malfunction may occur", and "(3) Commands or parameters not shown on above table are for "Reserve" usage".
- **Not in the sheet:**
  - 0x20, the 535-byte LUT (`Ssd2677Driver.cpp:83`, `:383`, `:389`).
  - 0x62, 0xE7 and 0xE9 (`:33-41`, `:49-57`).
  - 0xA5 (`:182`).
- **Out of range or reserved:**
  - BTST byte D = 0xC1 on both boards (`:32`, `:49`): VGHSSC_DRV = 100b, which P 19/35 lists as "(reserved)". The POR value is 0xA3.
  - `0xE0 = 0x10` and `0x12` (`:37`, `:53`, `:178-179`): bit 4 is shown as 0 (P 25/35).
  - Picco PTLW (`:30`): VRED = 0x2A8 = 680. P 24/35 gives a POR of 2A7h (679).
  - Sticky TRES (`:52`): VRES = 680 with G_start 0. P 22/35 says "G_start+VRES< 680".
- **One semantic point: two Picco init writes may be dead.**
  - The Picco's PSR is `27 09` (`:29`), so LUT_EN = 0.
  - P 16/35: "0: During reset, auto load LUT from OTP if it is valid. When PON/DRF, analog setting will follow the content of OTP ... 1: ... analog setting will follow the content of MCU".
  - Read literally, the chip ignores the Picco's `0x01` voltages (`:31`) and `0x82` VCOM (`:39`, whose OTP_VCM bit is also 0, P 24/35) in favour of the OTP.
  - Do not tune those values expecting an effect until this is checked.
- **Test:** none needed for parity. To settle the dead-write question, change VSPL in `0x01` by a few volts on a bench Picco and look for any change in a gray pass.

### S2677-04: the Sticky resets and re-initialises the controller on every waveform change

- **Category:** suboptimal; device experiment.
- **Confidence:** plausible.
- **Driver:**
  - `Ssd2677Driver.cpp:175-177`: `latchOtpWaveform()` calls `initPanel()` when the code changes.
  - `:142-170`: reset 20 ms + 10 ms, BUSY wait, init list, `_needsPowerOn = true`.
  - Also `:488` and `:724`.
- **Sheet:** P 27-28/35: after reset, BUSY lasts "LUT_EN=0: ~50ms, LUT_EN=1: <1ms"; then PON takes ">80ms".
- **What we do:** each change between FAST, FULL and gray costs 30 ms of reset, about 50 ms of OTP load (the Sticky's PSR `2F 0E` has LUT_EN = 0), and a fresh PON: 160 ms or more before the frame.
- **What the sheet suggests:** TSFIX and TS_SET are plain registers, so a new forced temperature should not need a reset. The sheet does not say whether the undocumented 0xA5 reloads the waveform without one.
- **Test:** on a Sticky SSD2677, change the code with `E6` + `A5` only, then check that a FULL after a FAST still runs the full waveform (the BUSY time tells them apart).

### S2677-05: reset timing and SPI data timing

- **Category:** risk.
- **Confidence:** plausible; the figure and table were read by column order.
- **Reset:**
  - **Driver:**
    - The Picco uses `bus.reset()` (`Ssd2677Driver.cpp:152`, `bus/EpdBus.cpp:222-227`): 10 ms low, 10 ms high, then a BUSY wait.
    - The Sticky uses 20 ms low and 10 ms high (`:146-150`).
    - The panel probe uses 10 ms low and a 40 ms settle for the Picco, and calls those stock values (`Ssd1677Driver.cpp:183-184`, `:319`).
  - **Sheet:** P 27-28/35. The RST_N trace carries "20ms (min.)", and BUSY_N is drawn "INVALID" until the OTP load ends.
  - **Reading:**
    - If the 20 ms is the low pulse, the Picco's 10 ms is too short.
    - Either way, the driver's first BUSY wait falls in the window the sheet marks invalid. The ActiveLow wait's 100 ms look-for-assertion loop (`bus/EpdBus.cpp:369-378`) is what covers it.
- **SPI:**
  - Both boards run at 20 MHz (`BoardConfig.h:2105`, `:2495`).
  - P 5/35: "Maximum SPI write speed 20MHz".
  - P 31/35, by column order: tSCYCW 50, tSHW 25, tSLW 25, tSDS 30, tSDH 30, tDCS 40, tDCH 40 ns; read cycle 400 ns.
  - Setup and hold of 30 ns each do not fit a symmetric 50 ns clock (25 ns each side). On paper they are met only up to 16.7 MHz. Stock runs at 20 MHz too.
  - The bit-banged reads at about 100 kHz are far inside the 2.5 MHz read limit.
- **Test:** none proposed unless stray pixels or failed inits show up. For the reset, compare the Picco's init success over 100 wakes at 10/10 ms and at 20/40 ms, but only if a failed wake is ever seen.

## Doc and comment errors

- **DOC-01:** `fw:docs/contributing/eink-controllers.md:106` says "SSD1677: deep sleep (`0x10` + `0x01`)".
  - The sheet defines only A[1:0] = 11 (P 24/47).
  - The X4, X4 Pro, X4C and Sticky send 0x03 (`Ssd1677Driver.cpp:1442`). Only the Picco sends 0x01 (S1677-06).
  - The SDK comment at `:1438` speaks of "deep sleep mode 2 (0x03)", but this sheet has one deep sleep mode, not two.
  - **[main] Fixed in PR #1019.**
- **DOC-02:** `fw:platformio.ini:416-419` says "overclock the X4 display SPI from the in-spec 20 MHz to 40 MHz".
  - The default is 10 MHz (`BoardConfig.h:1204`).
  - The comment also reads as if the flag were optional, but it is set.
- **DOC-03:** `fw:docs/vendor/README.md:85-86` says "`0x00` PSR, `0x61` TRES and the `0x10`/`0x13` data commands are UltraChip's command set, not Solomon Systech's".
  - The SSD2677 sheet in the same folder is a Solomon part with PSR 0x00, TRES 0x61 and DTM 0x10 (P 13/35).
  - The conclusion stands (the X3's chip is not an SSD1677); the reason should be "not the SSD1677's command set".
  - For the record, the SSD2677 does not match the X3 either: its PWR has 6 bytes, 0x90 is OTP program mode, its window command is 0x83, and it has no 0x13.
  - **[main] Fixed in PR #1019.**
- **DOC-04:** `Ssd2677Driver.cpp:59-66` and `:172-174` say "OTP waveform codes", but they are forced temperatures (S2677-02). `Ssd1677Driver.h:26`, "temperature byte written for HALF refresh", should say 90 °C (S1677-02).

## Checked and fine

**SSD1677:**
- **Reset and init order,** against the flow on P 41/47:
  - Hardware reset, 0x12, 10 ms, then a BUSY wait (`Ssd1677Driver.cpp:469-474`).
  - Booster 0x0C `AE C7 C3 C0 80` is the sheet's level 2 (P 24/47).
  - `0x18 = 0x80` selects the internal sensor (P 26/47).
  - Auto-fill value 0xF7 is "first value 1, 680 high, 960 wide" (P 34/47).
- **Bypass:** `0x21 = 0x40` is "bypass RED as 0" (P 27/47). With RED at 0, the B/W table on P 15/47 gives LUT0 and LUT1, which is what HALF and FULL need.
- **Gray row order:** RED * 2 + BW selects LUT0 to LUT3 (P 15/47), and the driver's comments agree. LUT4 is VCOM.
- **LUT upload:**
  - 105 bytes to 0x32, then 0x03, 0x04 (3 bytes) and 0x2C. That matches bytes 105 to 109 of a waveform set (P 17/47).
  - Every 110- and 112-byte table in `Ssd1677Luts.h` carries VGH, VSH1, VSH2, VSL and VCOM codes that are in the sheet's tables (P 22-23/47, P 30/47).
  - The two tables with VCOM 0x04 (not listed in the sheet) are not referenced by any config.
  - The 105-byte tables never reach `setCustomLut()`.
- **After a custom LUT,** the next OTP refresh restores voltages and VCOM, because the OTP set includes them (P 17/47).
- **Addressing:** data entry 0x01 or 0x00 with AM = 0; window and counters little-endian, 10 bits (P 25/47, P 39-40/47). A start above the end with a decrementing counter is how P 38/47 draws it.
- **Border values** 0x80 (VCOM), 0xC0 (HiZ, the POR value), 0x01 and 0x03 (follow LUT1, LUT3) match P 33/47, and so do the config comments about them.
- **BUSY** is active high, and no command is sent while it is high. The blocking paths wait; the deferred ones go through `EpdBus::settle()` or `displayFinish()`.
- **Deep sleep:** 0x03, with exit by hardware reset only (P 24/47). `begin()` resets.
- **Panel-ID reads** (0x2E, 10 bytes, P 31/47) use the half-duplex read of P 13/47 at about 100 kHz.
- **Deep sleep loses RAM:** already in our docs, and agrees with P 43/47.

**SSD2677:**
- DTM 0x10 at two bits per pixel, MSB first: 96,000 bytes for 800 x 480 (P 20/35).
- POF keeps RAM and registers (P 18/35). DSLP is `07 A5` after POF, with exit by hardware reset (P 20/35); `begin()` resets.
- POFS is left at its POR value, already the shortest (20 ms + 20 ms, P 18/35).
- CDI `0x77`: DDX = 1; the border follows the table of code 11; blanking 20 ms (P 21/35).
- PWR `07 F0 22 20 78 22`: internal supplies, ±20 V gates, source levels inside the tables (P 17-18/35).
- REV 0x70 answers `07 01 01` (P 23/35), which is what both probes test for.
- PTLW: "Gate scan both inside and outside of the partial window" (P 24/35). By its own sheet, the settled finding that a window does not shorten a refresh holds for this chip.
- No ping-pong and no second plane exist on this part, so the driver's own `_old` plane is the only way.
- The LUT is re-sent on every refresh (535 bytes, 0.2 ms at 20 MHz). Not worth caching.

**Not covered:**
- `Ssd2677Gray16Luts.h`, and the gray16 code paths beyond their bus commands.
- The Metalio, OnePage, Waveshare and Paper Mono users of the SSD1677 driver.
- The host tests (read only for the Picco init bytes).
