# X3 (`Uc8253X3Driver`) and Murphy M3 (`Uc8253MurphyDriver`) vs the UltraChip sheets

Fable review, 2026-12-03. This is the reviewer's condensed hand-back, saved by the main session because the
reviewer's own report file was not written. Read-only: nothing built, flashed or run. Bit layouts were read
from `pdftotext -raw`, because no PDF renderer is installed on this machine.

Tags: [79] = UC8179c rev 0.6, [53] = UC8253c rev 0.61. Driver paths are under
`libs/display/FreeInkDisplay/src/driver/` in the SDK at aa0074c6 (`freeink-sdk/`, the pin on master on 2026-12-03). Main-session notes
are marked **[main]**.

## X3 identity: fits a UC8179c with blank OTP, and nothing contradicts it

- No byte the driver sends makes sense only on a UC8253c.
- PWR byte 2, `0x17`, is VGH/VGL ±20 V on [79] p.13 but ±13 V on [53] p.16.
- PLL `0x09` is 80 Hz on [79] p.24 and 50 Hz on [53] p.26. The measured slope is 12.6 ms per frame (FAST: 19 frames, 382 ms; one-pass: 24 frames, 445 ms), which means 80 Hz.
- The second PSR byte is ignored per [79] p.40: the chip "accepts only defined parameters". The confirmed UC8179 driver for the X4 Pro sends the same `3F 0A`, `E1 02` and CDI `29`/`A9` (`Uc8179Driver.cpp:112-125`). **[main] verified.**
- REV: VER `FF FF FF FF FF` matches [79]'s PROD_REV/LUT_REV read from blank OTP. It does not match [53]'s fixed CHIP_REV `0x09` in byte 2.
- Settling test without a teardown: read 7 bytes of `0x70`. A seventh byte of `0x0C` means UC8179c ([79] p.32).

## Ranked findings

### M-1. Murphy resets, re-inits and powers on before every refresh (missed optimisation, largest gain)

- **Code.**
  - Reset, init and PON before each refresh: `Uc8253MurphyDriver.cpp:221-223`, `302-304`, `357-359`.
  - `EpdBus::reset(200)` costs 230 ms (`EpdBus.cpp:222-230`).
- **Sheet.**
  - [53] p.44: "waiting time ... greater than 1mS"; the reset low pulse needs only 50 µs.
  - [53] p.18 and p.14: registers and SRAM are kept until VDD goes off.
- **Gain.**
  - 260 ms, already measured in the gray lab: a nudge went from 590 to 330 ms.
  - FAST takes 720 ms, of which the waveform is 23 frames at 50 Hz = 460 ms. Expected FAST: about 720 → 460 ms.
  - Cutting only the 200 ms settle gives about −200 ms.
- **Confidence.** Plausible for B/W page turns. Treat it as a labelled device experiment, because the reset cadence is vendor guidance.
- **[main] Caution.** The comment at `Uc8253MurphyDriver.cpp:215-220` gives a device-observed reason for the per-refresh reset: "The UC8253 retains LUT/RAM state between refreshes, and reusing it leaves pixels half-latched (the previous frame bleeds through / flashes without settling)."
  - Try the settle cut (keep the reset, settle 2 ms) first.
  - Drop the reset only if the half-latch symptom does not return.
- **Device test.** A t5-style lab run comparing warm and cold FAST over 20 pages.

### M-2. The Murphy's "DTM1/DTM2 trade roles" looks like the chip's old/new swap (plausible)

- [53] has no N2OCP bit (p.29), and the sheet is silent on how OLD gets the frame that was shown.
- The lab table, where only the (0,1) and (1,0) selectors swap, is exactly a NEW/OLD exchange.
- **If so:**
  - A warm FAST needs one plane upload and no `prev`.
  - The trade toggles on each refresh, rather than lasting "until the next reset". That was never tested past one warm refresh.
- **Gain.** 12,480 B, which is 25 ms at 4 MHz, plus the rotation loop. FAST would also work without the secondary buffer.
- **Device test.**
  1. Cold FAST of image A.
  2. Warm-write only image B to DTM1, then DRF.
  3. Then three warm refreshes in a row.

### X-1. X3 SPI runs at 20 MHz, twice the sibling sheet's limit, and three comments cite a datasheet figure that does not exist (risk + doc error)

- **Code.** `BoardConfig.h:1188-1196` ("the UC8253 datasheet maximum"), `:1313`, `Uc8179Driver.cpp:140`, and the comment on `Uc8279Driver`'s `spiHz()`.
- **Sheet.**
  - [79] p.59: TSCYCW min 100 ns (10 MHz), pulse width 35 ns, setup 30 ns. **[main] verified with `pdftotext -raw`.**
  - [53] p.62: min 170 ns (5.9 MHz).
- **Risk.**
  - At 20 MHz the half-cycle is 25 ns. It works on the bench, but there is no margin figure.
  - Since `12c7230c`, a corrupted DTM2 byte is copied into OLD.
- **Cost of compliance.** +21 ms per plane. Fix the comments now either way.
- **Device test.** A 2,000-turn checkerboard soak, cold and at low battery.
- Murphy at 4 MHz is within spec.

### X-2. X3 waits `delay(200)` after every non-FAST refresh (suboptimal)

- **Code.** `Uc8253X3Driver.cpp:341`. **[main] verified.**
- **Sheet.** [79] p.46: BUSY_N high means the refresh is done. The POF the delay may have covered is now waited for by `cmdNoWait`.
- **Gain.** 200 ms per cadence HALF and per full sync.
- **Caveat.** Experiment only: the delay may hide the "first diff after a full garbles" effect.

### X-3. X3 uploads planes the chip already holds, under N2OCP=1 (20.9 ms each; refines rec. 4 of the 2026-12-01 report)

- **New:**
  - `:471`: DTM1 after the `_aa_pre_bw_mid` differential. The chip already copied it, and the gray planes overwrite it next. This costs 21 ms on every anti-aliased page.
  - `:358`: DTM2 on each conditioning pass.
  - The init fill at `:175-178` is repeated at `:256`.
- **Known:** `:373/387/389`, 63 ms per full sync.

### X-4. calendula #215 / PR #92 "shorter CDI interval" actually changed DDX: do not port it

- On [79] p.27-28 the low nibble of the first CDI byte is N2OCP / reserved / DDX. The interval is byte 2.
- `0x2F` sets DDX=11 ("without NEW/OLD"), so every pixel is driven on each turn. That explains their DC stripes.
- The real interval lever is worth under 1 ms.
- **Open.**
  - The X3's fixed overhead of about 120-140 ms per refresh is not explained by [79]: two tail frames are 25 ms.
  - The Murphy has no such residue.
  - Pinning it down needs a logic analyser on BUSY and on a source line.

### M-3. PLL `0x09` is 50 Hz on the Murphy and 80 Hz on the X3; both chips go up to 200 Hz (unused, gray resolution)

- The OTP format stores a frame rate per temperature range ([53] p.53, [79] p.51), which supports choosing PLL by temperature.
- Murphy gray steps are 0, 13, 35 and 58 % per 20 ms frame.
- 100-200 Hz with scaled frame counts would place gray levels 2-4× more finely at the same B/W timing.
- Labelled device experiment: the lab's Test 2 ladder.

### X-5. Doc and naming errors

- `Uc8253X3Driver.cpp:364-368`: "no N2OCP bit" is true only of [53]. The driver's CDI is [79]'s, where bit 3 is N2OCP.
- `CMD_LV_SELECTION = 0xE1`: undefined in both sheets (LVSEL is `0xE4`). Sibling drivers call it "gate scan".
- `XteinkDetect.cpp:42, :92-93`: the VER layout ("reserved 0x00, CHIP_VER default 0x03") matches neither sheet.
- `XteinkDetect.cpp:~296`, "UC8253 has no 0xA2": [53] p.38 defines ROTP. The `FF` read is blank OTP.
- `eink-controllers.md`, "the controller keeps its own baseline": this is a CDI option, off by default on [79] and absent on [53].
- `docs/vendor/README.md`: the X3 section could gain CDI, PLL and REV rows and the REV test. **[main] partly done in PR #1019.**

### X-6. PWS `0xE3` is never set on the X3, while `Uc8179Driver.cpp:125` sets `0x22`

- [79] p.38: power saving on source and VCOM polarity swings, off by default.
- Gain unknown. Experiment with a current probe.

### X-7. Idle rails stay up for 120 s

- [79] p.57: up to 4 mA DC-DC current with no load, against 26 µA standby.
- The mechanism exists (calendula #247's proposal); only the timer is open.
- Read the `X3_PON` ms from a log, then try 10-20 s.

### X-8. Border (information)

- `0x29` drives the border with LUTKW (toward white) on every FAST. `0xA9` floats it. The Murphy's `0x97` does the same.
- BDV=01 would give a black border for Dark Mode, if the border is visible.

## Lower value

- **DSP `0x11` after the planes.**
  - By [79] p.17 it could start a refresh on complete data.
  - It never does on the X3, because TRES says 600 rows and only 528 are sent. Do not change TRES to 528 without retesting.
- **LUT caching (calendula #221).** Sound, but worth a few ms at most.
- **X3 `reset(50)`.** Takes 80 ms against the 1 ms the sheet asks for: about 70 ms per wake.
- **FLG `0x71`.** Could replace the hand-tracked `_isScreenOn`.
- **UC8279d** (sibling inference).
  - Single-byte CDI, in [53] style.
  - It re-uploads DTM1 on every refresh (21 ms). Run the M-2 one-plane test before removing that.

## Not worth using

- Dual SPI: needs an SDA1 pin the board lacks.
- AUTO.
- LUTOPT/KWOPT.
- CRC/OTP: the OTP is blank.
- PTL with PT_SCAN=0: the frame period is set by PLL.
- EVS.

## Checked and fine

- X3 CDI, PSR, PWR, PFS, BTST, TRES, GSST and PTL all parse on [79], with reserved bits zero.
- LUT lengths and termination on both drivers; the deep-sleep sequence and check code; PON/POF gating.
- Murphy PSR, TRES, PWR and CDI; the 56/42-byte LUT lengths; the 7-byte group comment; the selector mapping; 4 MHz SPI.
- Murphy frame arithmetic: 460 ms predicted, equal to measured.
- `12c7230c` matches calendula PR #397 and upstream #220, and on [79] it relies on a documented bit.

## Not done

- Host tests were not read.
- `Uc8279Driver` was only skimmed. The UC8279d sheet the SDK cites is not in `docs/vendor/`.
