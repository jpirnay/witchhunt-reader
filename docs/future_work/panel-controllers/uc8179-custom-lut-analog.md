# UC8179: custom-LUT frames on unset analog values

Part of [Panel controllers](../panel-controllers.md).

**Findings:** F3; from F9, the 200 Hz check and the border after `displayGray()`
([UC8179c review](../../superpowers/specs/2026-12-03-display-datasheet-review-uc8179.md)). Boards: the UC8179 units
of the X4 Pro, X4 and X4 Classic, which share `Uc8179Driver`.

**Open.** The REG=1 (custom LUT) frames never set VCOM_DC (`0x82`), the source voltages (`0x01`) or, except for
images, the frame rate (`0x30`). The sheet does not say whether values that an OTP refresh loaded stay in force for a
later REG=1 refresh. One of two things is true:

1. They persist. An AA frame then runs at the VCOM_DC, voltages and frame rate of whichever OTP range ran last: the
   `0x1E` range after a FULL or HALF, the `0x5A` range after a FAST. Gray tone would depend on history.
2. They do not. Every REG=1 frame then runs at the power-on VCOM_DC of −0.10 V, while the OEM gray header in the same
   driver sets `0x26` = −2.00 V for this glass (`lut/UltraChipDirectGrayLuts.h:21`, written at
   `Uc8179Driver.cpp:220-221`).

The 16-level image meets both cases. Pass 1 follows an OTP FULL (`:1056`); pass 2 follows a reset and init
(`:998-999`), with PWR set and VDCS not (`lut/Uc8179Gray16Luts.h:48`). Its levels were measured under this sequence,
so its tones are as calibrated, but its two passes may run at different VCOM_DC.

**Why it matters.** A wrong VCOM_DC puts a DC bias on every such frame. Analog values are panel-specific, so this is
a device experiment, not a change proposal. Evidence from the family, by sibling inference: Free-Ink moved the EEGO
A4's (UC8279C) VCOM_DC from `0x24` to `0x32` in four steps, each because the image fuzzed or grayed while idle
(8e057e39, ae5198d5, 8ae8191e, 249b934a; [upstream-commits review](../../superpowers/specs/2026-12-03-display-datasheet-review-upstream-commits.md)).

**Where.** `libs/display/FreeInkDisplay/src/driver/Uc8179Driver.cpp` at SDK `aa0074c6`; `lut/` is beside `driver/`.

- `initController()` writes only PSR, TRES, GSST, PFS, BTST, `0xE1` and PWS (`:149-188`).
- REG=1 paths that write no PWR, no VDCS and no PLL: AA (`:776-806`), XTF_PRE_BW_MID (`:580-611`), one-pass text
  (`:876-899`), lab and 16-level frames (`:963-989`).
- `:995-997`: "a reset returns what the frame changed to its power-on values, which every other frame assumes (this
  driver never sets them)".

**Sheet.** Power-on values: VDCS `00h` = −0.10 V (p. 35); VDH/VDL `3Ah` = ±14.0 V (p. 13-14); PLL `06h` = 50 Hz
(p. 24). The OTP holds, per temperature range, "independant frame rate, voltage, XON settings" and a VCOM_DC byte
(p. 51). Its "command default setting" list (p. 50) has no VDCS, PWR or PLL.

**Device test** (F3). In the gray lab, run `displayLabFrame()` with `setLabRegisters()` and the same tables four ways:

- after a reset with no register record;
- after a reset with `{0x82, 1, 0x26}`;
- with no reset, straight after an OTP FULL;
- with no reset, straight after an OTP FAST.

Equal levels in all four close the finding. Also log the `8179_gray_split_DRF` wait after a FAST and after a FULL.
Different durations mean the OTP frame rate carries into REG=1 frames; an explicit PLL write before each such frame
fixes that.

**200 Hz frames** (F9, verify). The 16-level passes set PLL `0x0F` = 200 Hz (p. 24): 8.1 µs per line over 620 lines.
TCON's default non-overlap periods are 12 × 667 ns = 8.0 µs each (p. 30). The levels work, so either the unit scales
with the clock or the real rate is lower. Test: at a true 200 Hz, the pass 1 wait is about 215 ms.

**The border after `displayGray()`** (F9, cosmetic). With DDX[0]=1, BDV=10 makes the border follow LUTKW (p. 27). In
REG=1 frames register `0x22` is a gray selector, and the 16-level pass 1 row is 6 frames toward black, then 4 toward
white (`lut/Uc8179Gray16Luts.h:54-55`). `displayGray()` never restores `0xA9` (`:783-788`). Test: look at the border
after a 16-level image; if it is tinted, write `0xA9` for those frames.

**Gate.** Unequal levels in the four-way run, or REG=1 waits that differ after a FAST and after a FULL. Then write
VDCS (and PLL) before each REG=1 frame, with the value this glass's OTP holds (F5's dump gives the real VCOM_DC),
never one copied from another panel (SDK change policy).

**Expected gain.** No speed. Gray tone that does not depend on what ran before, and no DC bias on custom-LUT frames,
if the test shows either today.
