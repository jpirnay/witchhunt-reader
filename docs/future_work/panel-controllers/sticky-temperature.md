# Sticky: forced temperatures, the reset on each waveform change, the wait after it

Part of [Panel controllers](../panel-controllers.md).

**Findings:** S2677-02 and S2677-04 ([Solomon review](../../superpowers/specs/2026-12-03-display-datasheet-review-solomon.md)),
and the BUSY wait after a reset since Free-Ink b53dc345, which touches S2677-05
([upstream-commits review](../../superpowers/specs/2026-12-03-display-datasheet-review-upstream-commits.md)). Board:
the Sticky with an SSD2677 (newer units). It is experimental and none has run here
([experimental-boards.md](../experimental-boards.md)).

Paths are in `libs/display/FreeInkDisplay/src/driver/` at SDK `aa0074c6`.

**S2677-02: the "OTP waveform codes" are forced temperatures.** The driver writes `0xE0 = 0x12`, `0xE6 = code`,
then `0xA5` (`Ssd2677Driver.cpp:175-186`; the codes at `:59-66`). On the sheet, `0xE0` bit 1 is TSFIX, "1: Use command
0xE6 TS_SET [7:0] value" (P 25/35), and TS_SET forces the temperature, 1 °C per step (P 26/35). So stock's partial
codes `08/0F/19/23` are 8, 15, 25 and 35 °C, one per bucket; its full codes `E8/EB/EE/F1` are −24, −21, −18 and
−15 °C, and the gray code `0xFA` is −6 °C. The driver always uses the 21-30 °C bucket, because reading `0x40` was
judged impossible on the shared bus mid-run. But `stickyHasSsd2677()` already does a half-duplex read at boot and
restarts the bus (`Ssd1677Driver.cpp:249-272`), and TSC (`0x40`) reads the temperature in 1 °C steps (P 21/35). Harm
today: below 21 °C or above 30 °C the Sticky runs the room-temperature waveform, under-driven when cold and
over-driven when warm.

Test (S2677-02): read `0x40` at boot and log it; compare a FAST at 10 °C with code `0x19` and with `0x08`.

**S2677-04: a reset and init on every waveform change.** `latchOtpWaveform()` calls `initPanel()` when the code
changes (`Ssd2677Driver.cpp:175-177`): reset 20 ms + 10 ms, a BUSY wait, the init list, `_needsPowerOn = true`
(`:142-170`; also `:488`, `:724`). After a reset BUSY lasts "LUT_EN=0: ~50ms" (P 27-28/35), and the Sticky's PSR
`2F 0E` has LUT_EN = 0; then PON takes more than 80 ms. That is 160 ms or more before each frame that changes between
FAST, FULL and gray. TSFIX and TS_SET are plain registers, so a new forced temperature should not need a reset. The
sheet does not say whether the undocumented `0xA5` reloads the waveform without one.

Test (S2677-04): change the code with `E6` + `A5` only, then check that a FULL after a FAST still runs the full
waveform (the BUSY time tells them apart).

**The BUSY wait after a reset (b53dc345).** Since b53dc345, already in witchhunt, the Sticky's command waits use an
`ActiveLowReady` wait: a 1 ms settle, then wait while BUSY is low, without the 100 ms look for the busy edge. Refresh
waits keep that grace. The sheet marks BUSY_N "INVALID" until the OTP load ends after a reset (P 27-28/35, read by
column order), and the 100 ms loop was what covered that window (S2677-05). With S2677-04's reset on every waveform
change, this wait runs often. Test (the review says only "check on a Sticky"): log the first BUSY wait after each
reset, and look for one that ends well inside the ~50 ms OTP load.

**Gate.** S2677-02: a cleaner FAST at 10 °C with stock's bucket code; then read `0x40` at boot and pick the bucket.
A forced temperature picks another stored waveform, so this is a device experiment under the SDK's change policy.
S2677-04: the FULL after a FAST keeps its full BUSY time with `E6` + `A5` alone. b53dc345: a wait that returns inside
the OTP load means the post-reset waits need their grace back.

**Expected gain.** S2677-02: the right waveform below 21 °C and above 30 °C. S2677-04: 160 ms or more per change
between FAST, FULL and gray. b53dc345: none; it is a check.
