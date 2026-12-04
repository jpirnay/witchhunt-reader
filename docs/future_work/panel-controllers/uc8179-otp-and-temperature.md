# UC8179: forced temperatures and the unread OTP

Part of [Panel controllers](../panel-controllers.md).

**Finding:** F5 ([UC8179c review](../../superpowers/specs/2026-12-03-display-datasheet-review-uc8179.md)). Boards:
the UC8179 units of the X4 family.

**Open.** Every OTP refresh writes CCSET `0x02`, then TSSET `0x1E` (FULL) or `0x5A` (FAST)
(`Uc8179Driver.cpp:463-466`; defaults at `:118-121`, SDK `aa0074c6`). CCSET `0x02` sets TSFIX: "Temperature value is
defined by TS_SET[7:0] registers" (p. 38). TSSET is "Force Temperature" (p. 39): `0x1E` is 30 °C and `0x5A` is 90 °C.
The OTP picks one of up to 12 ranges by "less-than-or-equal-to" against the boundaries TB0..TB10 (p. 48). So a FULL
always runs the 30 °C waveform, and nobody knows whether the OTP holds colder ranges.

**Why it matters.** A panel used in the cold still gets the 30 °C waveform. One read-only OTP dump per panel variant
would:

- answer F3, by giving the real VCOM_DC;
- show what `0x5A` selects;
- show whether passing the measured temperature for FULL and HALF would give cold-weather waveforms.

**What exists.** The boot probe already reads the first 48 MTP bytes with RMTP (`0xA2`) on the X4 family when the
status line is driven. It keeps them in `XteinkDisplayProbeDiag::mtp` and logs them as `[XTDET] MTP[0x000..0x02F]:`
(`libs/hardware/XteinkDetect/include/XteinkDetect.h:90-97` and the RMTP read in `src/XteinkDetect.cpp`, SDK
`8ad9e60f`). The struct's comment puts the temperature boundaries from `0x028` on. Boot Diagnostics shows only that
they were read (` mtp`). The X3 path samples no MTP; the X3's OTP is blank. TSC (`0x40`, p. 25) reads the on-chip
sensor; no driver uses it.

**Device test** (F5):

- Dump OTP `0x000`-`0x17FF` with `0xA2`.
- Read `0x40` at room temperature and after 30 minutes in a fridge.
- Compare a FULL at 5 °C with TSSET `0x1E` and with the measured value.

**Gate.** Changing a forced temperature changes which stored waveform runs, so this is a labelled device experiment
under the SDK's change policy. It becomes a change only if the dump shows colder ranges and the 5 °C comparison shows
a cleaner FULL with the measured value.

**Expected gain.** No speed. Cold-weather waveforms, if the OTP has them, and the facts F3 needs.
