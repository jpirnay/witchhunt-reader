# Picco: gate-count bytes outside the SSD1677 sheet's range

Part of [Panel controllers](../panel-controllers.md).

**Finding:** S1677-05 ([Solomon review](../../superpowers/specs/2026-12-03-display-datasheet-review-solomon.md)).
Boards: Picco units with the YRD0426 or DEPG0397 panel (SSD1677). Stock parity; the bytes are confirmed out of range,
the effect is unknown.

**Open.** Whether the stock driver-output bytes make every frame longer. Paths are in
`libs/display/FreeInkDisplay/src/driver/Ssd1677Driver.cpp` at SDK `aa0074c6`.

- `0x01` gets `01 8F 02` (`:479-485`), with `0x45 = 01 8F 00 00` and `0x4F = 01 8F`. The sheet: "MUX Gate lines
  setting as (A[9:0] + 1)", with the high byte shown as `0 0 0 0 0 0 A9 A8` (P 22/47); MUX ratio 300 to 680 (P 36/47);
  Y address at most `2A7h` (P 39/47).
- Low byte `0x01`, high byte `0x8F` is A[9:0] = `0x301`: 770 gate lines on a 480-line glass and a 680-line chip,
  with three bits set that the sheet shows as 0. Read big-endian it would be `0x018F`, 400 lines, which cannot be what
  happens, because the bottom 80 rows do paint.
- The OPM list beside it (`:486-491`) sends `DF 01 02`, 479 the sheet's way.
- `setRamArea()` overwrites the Y window and counter bytes before any RAM write; the `0x01` value stays.
- `stockGateOutput` (`:526-536`) can never run, because `_cfg.piccoWaveforms` returns at `:511`.

**Why it matters** (inference). If the chip clamps to 680, it scans 200 lines that do not exist, and every frame of
every waveform is about 40 % longer than with 479.

**Device test** (S1677-05, a YRD or DEPG unit): time a FAST with the stock bytes and with `DF 01 02`. The Picco the
plan runs on is a retail SE0400 (SSD2677, its Task 9), so this needs another unit. Flash a Picco only the stock-table
way (the plan's Global Constraints).

**Gate.** If the time drops, the stock waveforms were tuned on the long frame: that makes it a waveform experiment
under the SDK's change policy, not a free win. If it does not drop, record that the chip ignores the excess and close
the item.

**Expected gain.** Unknown; up to about 40 % of each frame, if the chip scans 680 lines and the waveforms hold at
480.
