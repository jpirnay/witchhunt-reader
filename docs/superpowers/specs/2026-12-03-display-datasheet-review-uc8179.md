# UC8179 / UC8279-family drivers vs the UC8179c datasheet

Fable review, 2026-12-03. Read-only: nothing built, flashed or run on a device. Saved by the main session from
the reviewer's hand-back (the reviewer could not write files). Main-session spot checks are marked **[verified]**.

- Sheet: `docs/vendor/UC8179.pdf` (UC8179c, IC version c_C, rev 0.6, 26 Nov 2019). Page numbers are the PDF's.
- SDK: `freeink-sdk/` at aa0074c6, the pin on master on 2026-12-03. `D/` stands for `libs/display/FreeInkDisplay/src/`.
- Firmware: this repository.
- UC8279 and UC8279C have no public sheet. Every point about them is marked **sibling-sheet inference**.

One UC8179 plane upload is 100 bytes x 600 rows = 60,000 bytes: 480 visible rows plus 120 padding rows
(`D/driver/Uc8179Driver.cpp:349-372`). At the 10 MHz that the X4 Pro and X4 Classic profiles set
(`libs/hardware/BoardConfig/include/BoardConfig.h:1181`, `:2287`, `:2437`), that is 48 ms of clocking before
per-row call overhead. All times here are computed from byte counts and clock rates, not measured.

Ranking:
1. **F1**: C3 X4 units with a UC8179 or UC8279 are clocked at 40 MHz. The sheet allows 10 MHz (AC table) or 20 MHz (feature list).
2. **F2**: N2OCP is already set (CDI 0x29), so the DTM1 upload after every refresh is redundant: about 48 ms per plane at 10 MHz.
3. **F3**: Custom-LUT frames never set VCOM_DC, source voltages or frame rate. The power-on VCOM_DC is -0.10 V.
4. **F4**: The booster stays up until deep sleep: up to 4 mA (sheet maximum) against about 26 µA.
5. **F5**: Forced temperature means no compensation, and the OTP has never been read.
6. **F6**: Nine doc and comment errors.
7. **F7-F10**: Reset timing, a swapped PWR byte pair, smaller points, and UC8279 sibling inferences.

## F1. C3 X4 units with a UC8179 or UC8279 are clocked at 40 MHz (risk) [verified]

- **Code.**
  - The firmware's `[c3]` flags define `-DFREEINK_X4_OVERCLOCK_SPI` (`platformio.ini:420`). The `default`, `gh_release`, `gh_release_rc` and `slim` envs inherit it.
  - That flag makes the X4 profile's `displaySpiHz` 40 MHz (`BoardConfig.h:1201-1213`).
  - The boot probe promotes the controller to UC8179 or UC8279 but changes only `displayController` and the variant (`libs/hardware/XteinkDetect/src/XteinkDetect.cpp:517-530`).
  - `Uc8179Driver::spiHz()` and `Uc8279X4Driver::spiHz()` return the profile value when it is non-zero (`D/driver/Uc8179Driver.cpp:139-142`, `D/driver/Uc8279X4Driver.cpp:249-252`).
- **Sheet.**
  - P. 59, 4-wire write timing: serial clock cycle (write) min 100 ns; SCL high and low pulse widths min 35 ns each. That is 10 MHz.
  - P. 3 says "Clock rate up to 20MHz". The sheet disagrees with itself, and neither figure allows 40 MHz.
  - The `platformio.ini` comment justifies 40 MHz against the SSD1677 only ("2x the SSD1677 datasheet max").
- **Harm.** Marginal SPI timing shows as wrong pixels or dropped LUT or plane bytes, and varies with unit and temperature. The overclock gains 12 ms per plane on this chip, against 48 ms.
- **Confidence.** Confirmed by reading both. No record found that a C3 X4 with a UC8179 has run at 40 MHz. For the UC8279 on the C3 X4, this is a sibling-sheet inference.
- **Fix shape.** When the probe promotes to an UltraChip part, set `displaySpiHz` to 10 MHz (or 20 MHz after a test).
- **Device test.**
  - On a C3 X4 with a UC8179, show a 1-pixel checkerboard and fine text 50 times each at 40, 20 and 10 MHz.
  - Compare photos for stray pixels.
  - Repeat at about 5 °C.

## F2. N2OCP is already on, so the DTM1 upload after each refresh is redundant (missed optimisation)

- **Sheet.**
  - P. 27: CDI byte 1 is `BDZ - BDV[1:0] N2OCP - DDX[1:0]`, so N2OCP is D3. The OTP default map on p. 50 lists the same bits.
  - Its definition: "N2OCP: Copy frame data from NEW data to OLD data enable control after display refresh with NEW/OLD in KW mode. 0: ... disabled (default) 1: ... enabled".
- **Code.**
  - `cdiActive = 0x29` and `cdiIdle = 0xA9` (`Uc8179Driver.cpp:122-123`). 0x29 decodes as BDV 10, **N2OCP 1**, DDX 01.
  - Every refresh path writes 0x29 before DRF: `:460-462`, `:594-596`, `:783-788`, `:891-893`, `:976-978`.
  - The driver never relies on the copy. It streams the frame into DTM1 again after the refresh:
    - B/W FAST, HALF and FULL: `displayFinish()`, `:523`.
    - Post-AA base transition: `transitionGrayscaleBaseFinish()`, `:300`.
    - One-pass text: `finishTextFrame()`, `:929-930`, writes DTM1 and DTM2 with the plane DTM2 already holds.
- **Gain, if the controller does what the sheet says.**
  - One 60,000-byte upload less per B/W page turn and per AA base transition, and two less per one-pass text frame. That is about 48 ms each at 10 MHz, 12 ms at 40 MHz.
  - These uploads come after the image is on the glass. The gain is earlier readiness for the next turn, a shorter hold of the SPI lock (shared with the SD card on the C3 X4), and less awake time.
  - A two-pass AA page turn sends six planes today (`:289`, `:300`, `:694`, `:723`, `:817`, `:818`). This removes one.
- **Not redundant.**
  - The FULL white seed (`:444`).
  - The HALF inverted seed (`:441`).
  - The two base restores after `displayGray()` (`:817-818`), where the copy would leave plane 1, not the B/W base.
- **Confidence.**
  - Confirmed by reading both: the bit is set, and the upload is repeated.
  - Plausible, not shown: that the copy happens on this glass, under PTIN, and with REG=1.
  - Precedent: the X3's driver already depends on N2OCP (`docs/contributing/eink-controllers.md:71-74`, #860).
- **Caveat.** `Uc8279X4Driver.cpp:12-16` records that a PON on the UC8279 reloads MTP defaults. If the UC8179 does the same, CDI written before PON (`:460` precedes `:480`) may not hold for the first refresh after the rails were down.
- **Device test** (controller RAM cannot be read back).
  - Build with the `:523` upload skipped.
  - Show page A, FAST to B, then FAST to C, with some pixels white in A, black in B and white in C.
  - If OLD still held A, those pixels select white-to-white on the B-to-C turn and stay black.
  - Run with `turnOff` false and true, and after a HALF.

## F3. Custom-LUT frames never set VCOM_DC, source voltages or frame rate (risk)

- **Code.**
  - `initController()` writes only PSR, TRES, GSST, PFS, BTST, 0xE1 and PWS (`Uc8179Driver.cpp:149-188`).
  - The REG=1 paths write no PWR (0x01) and no VDCS (0x82). Except for images, they write no PLL (0x30) either:
    - AA: `:776-806`.
    - XTF_PRE_BW_MID: `:580-611`.
    - One-pass text: `:876-899`.
    - Lab and 16-level frames: `:963-989`.
  - The comment at `:995-997` says so: "a reset returns what the frame changed to its power-on values, which every other frame assumes (this driver never sets them)".
- **Sheet.**
  - Power-on values: VDCS 00h = -0.10 V (p. 35); VDH/VDL 3Ah = ±14.0 V (p. 13-14); PLL 06h = 50 Hz (p. 24).
  - The OTP holds, per temperature range, "independant frame rate, voltage, XON settings" and a VCOM_DC byte (p. 51).
  - The OTP "command default setting" list (p. 50) does not include VDCS, PWR or PLL.
- **What the sheet leaves open.** It does not say whether values that an OTP refresh loaded stay in force for a later REG=1 refresh. One of two things is true:
  1. They persist. An AA frame then runs at the VCOM_DC, voltages and frame rate of whichever OTP range ran last: the 0x1E range after a FULL or HALF, the 0x5A range after a FAST. Gray tone would depend on history.
  2. They do not persist. Every REG=1 frame then runs at VCOM_DC -0.10 V. The OEM gray_full header in the same driver sets 0x26 = -2.00 V for this glass (`D/lut/UltraChipDirectGrayLuts.h:21`, written at `Uc8179Driver.cpp:220-221`).
- **The 16-level image meets both cases.**
  - Pass 1 follows an OTP FULL (`:1056`).
  - Pass 2 follows a reset and init (`:998-999`), with PWR set and VDCS not (`D/lut/Uc8179Gray16Luts.h:48`).
  - The levels were measured under this sequence, so the tones are as calibrated, but the two passes may run at different VCOM_DC.
- **Harm.** Unknown until tested. A wrong VCOM_DC puts a DC bias on every such frame.
- **Confidence.** Confirmed that the registers are not written, and what their defaults are. The consequence is plausible. Analog values are panel-specific, so this is a device experiment, not a change proposal.
- **Device test.**
  - In the gray lab, run `displayLabFrame()` with `setLabRegisters()` and the same tables four ways:
    - after a reset with no register record;
    - after a reset with `{0x82, 1, 0x26}`;
    - with no reset, straight after an OTP FULL;
    - with no reset, straight after an OTP FAST.
  - Equal levels in all four close the finding.
  - Also log the `8179_gray_split_DRF` wait after a FAST and after a FULL. Different durations mean the OTP frame rate carries into REG=1 frames. An explicit PLL write before each such frame fixes that.

## F4. The booster stays up from the first refresh until deep sleep (suboptimal, power)

- **Code.**
  - `Uc8179Driver` sends POF only in `deepSleep()` or when `turnOff` is set (`Uc8179Driver.cpp:528-532`).
  - It overrides neither `powerOffBetweenFrames()` nor `beginPowerOn()` (`D/driver/PanelDriver.h:57-60` are no-ops).
  - `Uc8279X4Driver` has `beginPowerOn()` (`Uc8279X4Driver.cpp:402-406`) but no `powerOffBetweenFrames()`.
  - The firmware's idle power-off covers only Murphy, the UC8253 X3 and the A4 (`lib/hal/HalCapabilities.h:261-263`).
  - `turnOff` is the Sunlight Fading Fix setting, off by default (`lib/GfxRenderer/GfxRenderer.cpp:2909`).
- **Sheet.**
  - P. 57, VDD 3.0 V, 25 °C, booster off: IVDD 8.2 µA + IVDDIO 2.5 µA + IVDDA 15.5 µA typical.
  - DC-DC operating current with no load: max 4.0 mA (no typical value given).
  - P. 15: POF keeps register data. P. 12 (SHD_N) says SRAM is kept too.
- **Harm.** Up to 4 mA for as long as a page is read, against about 26 µA with the rails down. The real figure needs a meter.
- **Fix shape.**
  - Add `powerOffBetweenFrames()` as in `Uc8253X3Driver.cpp:698-707`, plus `beginPowerOn()` so the next turn does not wait for PON.
  - With CCSET TSFIX=1, the waveform choice does not depend on PON's temperature reading (p. 15, p. 38), so an early PON is safe on the UC8179.
- **Confidence.** Confirmed by reading both.
- **Device test.**
  - Measure the panel supply current of an X4 Pro idling on a reader page, with and without a POF after the refresh.
  - Read the `8179_PON` wait from the serial log for the cost of the next turn.

## F5. No temperature compensation, and an unread OTP (risk, missed feature)

- **Code.** Every OTP refresh writes CCSET 0x02, then TSSET 0x1E (full) or 0x5A (fast) (`Uc8179Driver.cpp:463-466`; defaults at `:118-121`).
- **Sheet.**
  - P. 38: CCSET is `TSFIX` (D1) and `CCEN` (D0). "TSFIX ... 1: Temperature value is defined by TS_SET[7:0] registers".
  - P. 39: TSSET is "Force Temperature".
  - P. 48: the OTP picks one of up to 12 ranges by "less-than-or-equal-to" against boundaries TB0..TB10.
- **What that means.**
  - CCSET 0x02 switches off the sensor's result. TSSET 0x1E means 30 °C, and 0x5A means 90 °C.
  - The "frame-rate lever" is really the selection of another OTP range.
  - A FULL always runs the 30 °C waveform. Whether the OTP has colder ranges is unknown.
- **Unused.**
  - TSC (0x40, p. 25) reads the on-chip sensor.
  - ROTP (0xA2, p. 37) reads the whole OTP: boundaries, plus each range's frame rate, voltages, VCOM_DC and LUTs.
  - The probe already does half-duplex reads on these pins and names 0xA2 (`XteinkDetect.cpp:42-44`, `:78-91`).
- **Gain.** One read-only OTP dump per panel variant would:
  - answer F3, by giving the real VCOM_DC;
  - show what 0x5A selects;
  - show whether passing the measured temperature for FULL and HALF would give cold-weather waveforms.
- **Confidence.** Command semantics confirmed by reading both. The OTP contents are unknown. Changing forced temperatures is a labelled device experiment.
- **Device test.**
  - Dump OTP 0x000-0x17FF with 0xA2.
  - Read 0x40 at room temperature and after 30 minutes in a fridge.
  - Compare a FULL at 5 °C with TSSET 0x1E and with the measured value.

## F6. Doc and comment errors (doc error)

| Where | Says | Sheet or code |
|---|---|---|
| `docs/contributing/eink-controllers.md:78` (firmware); `D/driver/Uc8179Driver.h:24-26` | UC8179 "needs an explicit PLL, booster and VCOM bring-up" | `initController()` sends neither PLL nor VDCS (`Uc8179Driver.cpp:149-188`), and `Uc8179Driver.h:47` itself says "PLL ... stays panel-programmed". Only the booster is programmed. |
| `docs/contributing/eink-controllers.md:71` | "after every refresh DTM1 holds the displayed frame", for all UC81xx | On the UC8179c this holds only with N2OCP=1, which is "disabled (default)" (p. 27). |
| `Uc8179Driver.cpp:140`, `Uc8279X4Driver.cpp:250` | "rated to 20 MHz"; fallback 16 MHz | P. 59: write cycle min 100 ns, pulses min 35 ns. 16 MHz gives 31 ns pulses. The fallback is unused today but wrong as a default. |
| `Uc8179Driver.cpp:59`, `Uc8179Driver.h:52` | CCSET "cascade/output enable" | 0x02 sets TSFIX, not CCEN (p. 38). Without it, TSSET does nothing. |
| `Uc8179Driver.cpp:62`, `:120-121` | TSSET is "the frame-rate lever" | It is forced temperature: 30 °C and 90 °C (p. 39, p. 48). |
| `Uc8179Driver.cpp:471-476` | Re-sending PFS before a fast refresh shortens the waveform | PFS is only "Source to gate power off interval time", and registers persist (p. 15). If one of the two writes matters, it is 0xE1. |
| `Uc8179Driver.cpp:60`, `:179` | 0xE1 is "gate-scan selection" | 0xE1 is not in the command table. P. 11: "All other register addresses are invalid or reserved by UltraChip, and should NOT be used." Stock firmware sends it, so keep it, but call it undocumented. |
| `Uc8179Driver.h:44-45`, `.cpp:114` | PSR byte 1 (`psr1 = 0x0A`) | PSR has one data byte (p. 8, p. 12). P. 40: "the chip accepts only defined parameters, and ignores undefined ones". Harmless. |
| `XteinkDetect.cpp:42`, `:93-106`, `:517` | 0x70 returns "reserved 0x00, CHIP_VER, LUT_VER[23:0]"; byte 2 is "LUT_VER" | P. 32: seven bytes, PROD_REV[23:0], LUT_REV[23:0], then CHIP_REV "fixed at 00001100b". The observed `00 00 01 FF FF` reads as PROD_REV 000001h with an unprogrammed LUT_REV. The probe keys on PROD_REV[7:0]. The seventh byte, never read, would identify a UC8179c. |

Confidence: confirmed by reading both, except the reading of the observed REV bytes, which is plausible.

## F7. Reset costs 80 ms where the sheet asks for about 1 ms (suboptimal)

- **Code.**
  - `bus.reset(50)` holds 10 ms high, 10 ms low and 10 ms high, then waits 50 ms (`D/bus/EpdBus.cpp:222-230`).
  - It is called in `begin()` (`Uc8179Driver.cpp:254`), on entry to and exit from direct gray (`:203`, `:233`), and after each table frame with registers (`:998`). That is twice per 16-level image.
- **Sheet.** P. 6: "The minimal width of RST_N=low is 50us". P. 43: "After RST_N rising, the waiting time for internal initial processing, greater than 1mS, is necessary."
- **Gain.** About 75 ms per wake from deep sleep, and about 150 ms per 16-level image.
- **Confidence.** Confirmed by reading both. The probe notes say ID readback wanted a longer pulse (`XteinkDetect.cpp:139-141`), so test first.
- **Device test.** Use a 1 ms low pulse and a 2 ms settle over 100 wake cycles, and check the first paint each time.

## F8. Direct-gray PWR write has bytes 1 and 2 in the wrong order (risk, not reachable from this firmware)

- **Code.**
  - `configureDirectGrayscale()` sends `17 07 3F 3F 0D` to 0x01 (`Uc8179Driver.cpp:211-216`).
  - The 16-level pass in the same driver sends `07 17 3A 1E 03` (`D/lut/Uc8179Gray16Luts.h:48`).
- **Sheet.** P. 13:
  - Byte 1 is `BD_EN, VSR_EN, VS_EN, VG_EN` (default 07h).
  - Byte 2 is `VCOM_SLEW, VG_LVL[2:0]` (default 17h).
  - "VCOM_SLEW ... The value is fixed at '1'".
- **Effect.** The direct path sets BD_EN (border LDO on) and writes VCOM_SLEW = 0. It may be a faithful copy of the OEM loader.
- **Reach.** The firmware never calls `GrayscaleMode::Direct`: there is no match under `lib/` or `src/`.
- **Confidence.** Confirmed by reading both. Test only if Direct mode is ever used.

## F9. Smaller points

- **Padding rows and windowed upload** (plausible; the sheet is silent).
  - Each plane carries 120 white rows: 12,000 bytes, 20 % of the upload.
  - GxEPD2, the SDK's named secondary source for this chip's RAM lifecycle (`docs/display-driver-references.md:11`), writes only a window's bytes after PTL and PTIN.
  - This concerns upload size, not the settled refresh-time question.
  - Test: PTIN, PTL rows 0-479, send 48,000 bytes to DTM2, PTOUT, refresh, and look for a shifted image.
- **AUTO (0x17) for the sleep screen** (missed optimisation).
  - P. 18: "AUTO (0x17) + Code(0xA7) = (PON DRF POF DSLP)".
  - The MCU could enter deep sleep right after the command instead of waiting out the full refresh.
  - UC8179 only: the UC8279 needs a PSR write between PON and DRF (`Uc8279X4Driver.cpp:519-522`).
  - Small next to F4.
- **Border during custom-LUT frames** (cosmetic).
  - With DDX[0]=1, BDV=10 makes the border follow LUTKW (p. 27).
  - In REG=1 frames, register 0x22 is a gray selector. The 16-level pass 1 row is 6 frames toward black, then 4 toward white (`Uc8179Gray16Luts.h:54-55`).
  - `displayGray()` also never restores 0xA9 (`:783-788`).
  - Test: look at the border after a 16-level image. If it is tinted, write 0xA9 for those frames.
- **PT_SCAN and the settled window result** (new evidence, small).
  - Both drivers send PT_SCAN = 1 (`Uc8179Driver.cpp:585`, `Uc8279X4Driver.cpp:517`).
  - P. 36: "0: Gates scan only inside of the partial window. 1: Gates scan both inside and outside". So the measurement that found every gate scanned was taken in the mode that asks for exactly that.
  - The frame period comes from PLL over a fixed 620-line frame (p. 24), so PT_SCAN = 0 probably does not shorten a refresh.
  - UC8279: sibling-sheet inference.
- **200 Hz frames** (verify).
  - The 16-level passes set PLL 0x0F = 200 Hz (p. 24), which is 8.1 µs per line over 620 lines.
  - TCON's default non-overlap periods are 12 x 667 ns = 8.0 µs each (p. 30).
  - The levels work, so either the unit scales with the clock or the real rate is lower.
  - Test: at a true 200 Hz, the pass 1 wait is about 215 ms.
- **Diagnostics unused.**
  - FLG (0x71, p. 32) reports PTL mode, data complete, PON, POF and BUSY. LPD (0x51, p. 29) flags low VDD.
  - `waitBusy()` for these chips has no timeout (`D/bus/EpdBus.cpp:392-408`), so a stuck BUSY hangs with no log line.

## F10. UC8279 and UC8279C (all sibling-sheet inference)

- **CDI and DTM1.**
  - CDI is one byte, 0x97 or 0xD7 (`Uc8279X4Driver.cpp:231-233`; A4 `Uc8279cA4Driver.cpp:257`).
  - If it follows the UC8179c layout, D3 (N2OCP) is 0 in both, so the DTM1 upload after each refresh (`Uc8279X4Driver.cpp:573`, A4 `:213`) is needed today.
  - Experiment: 0x9F and 0xDF with the F2 test. Check the X3 reviewer's UC8279d result first.
- **0x11 after each plane.**
  - The one-pass text path sends 0x11 after each plane (`Uc8279X4Driver.cpp:770-772`).
  - On the UC8179c, 0x11 is a read command that starts a refresh once both planes are complete (p. 17). Do not copy it into the UC8179 driver.
- **A4 reset.**
  - `Uc8279cA4Driver.cpp:55` says "EpdBus's generic 2-ms low pulse is too short", but `EpdBus::reset()` now holds 10 ms (`EpdBus.cpp:224-225`).
  - The A4 reset costs 130 ms (`:57-62`) and runs on every return from gray to B/W (`:247-250`).
- **Idle power-off.** Neither driver has `powerOffBetweenFrames()`. The A4 uses `controllerIdle()` (`:656-661`).

## Checked and fine

- PSR 0x3F and 0x1F decode as REG, KW, UD, SHL, SHD_N, RST_N per p. 12.
- TRES `03 20 02 58` and the four-byte GSST (p. 31). PFS 0x20 = 3 frames (p. 15).
- BTST `25 25 3C 25`: four bytes, valid fields, PHC2EN = 0 (p. 16). PWS 0x22 = VCOM 2 lines, source 2 x 660 ns (p. 38).
- LUT format: 42 bytes = 7 groups of a level byte, four frame counts and a repeat (p. 19-21). The level codes match the comments.
- Plane selection with DDX = 01: (old, new) = 00 LUTKK, 01 LUTKW, 10 LUTWK, 11 LUTWW (p. 28), as `Uc8179Driver.cpp:73-74` states.
- PLL 0x05 = 40 Hz, 0x06 = 50 Hz, 0x0F = 200 Hz (p. 24).
- PTL: nine bytes, HRED low bits 111, end greater than start (p. 36).
- The EVS, LUTOPT and VDCS writes in the direct-gray loader match p. 29, p. 22 and p. 35. The six-byte gray_full header is the sheet's OTP range header (p. 51).
- BUSY: every RAM, LUT and register write waits for BUSY_N high. P. 46 lists DTM1, DTM2 and the LUTs as ignored during a refresh, so uploading the next frame during a waveform is not possible.
- DSLP with 0xA5, left by reset (p. 17), and POF before DSLP. Idle CDI 0xA9 puts the border Hi-Z (p. 27).
- Not available: Dual SPI needs the SDA1 pad (p. 7, p. 18), and the board profiles wire MOSI only. Cascade and KWOPT (KWR mode only, p. 23) do not apply.
- Per-refresh register writes (about 11 bytes) and LUT reloads (215 bytes) persist per the sheet and could be sent once. They cost well under 1 ms against 48 ms per plane, so they are not worth changing.
