# SSD1677: small items

Part of [Panel controllers](../panel-controllers.md).

**Finding:** S1677-07 ([Solomon review](../../superpowers/specs/2026-12-03-display-datasheet-review-solomon.md)). Its
comment corrections (`0x5A` as 90 °C, the SM comment, the `0x46`/`0x47` names) were made in the plan's Task 2. Its
temperature read (`0x1B`) belongs with S1677-02, and its gate count as a scan limit is on the topic page's "Not to
do".

Lines are in `Ssd1677Driver.cpp` at SDK `aa0074c6` unless stated. The driver and its header are in
`libs/display/FreeInkDisplay/src/driver/`, the bus in `libs/display/FreeInkDisplay/src/bus/`.

**Open.**

- **The init auto-fills both planes, then the first paint rewrites both** (`:544-550`, `:1001-1003`). The sheet
  lists the fill in its init flow (P 41/47). That is two BUSY waits at every boot and wake, for nothing. Their length
  is already in the log (`CMD_AUTO_WRITE_*`): read it before deciding.
- **The LUT and voltages go out one byte per SPI transaction** (`:1414-1427`, `bus/EpdBus.cpp:296-301`). The sheet has
  no CS rule against a burst (P 12/47). That is about 115 lock and CS cycles per gray pass, and `bus.data(ptr, 105)`
  would do it in one. `setRamArea()` (`:573-594`) adds 18 more per call. A few ms, by the reviewer's estimate.
- **Absolute gray complements each plane on the host** (`:1130-1145`). `0x21 = 0x88` inverts both planes on the chip
  ("1000 Inverse RAM content", per plane, P 27/47), so the chunked loop and its stack buffer would go. Small.
- **HV-ready and VCI detection are unused.** `0x14`, `0x15` (P 21/47, P 25/47) and the `0x2F` status bits (P 31/47)
  could tell whether the booster is up before the gray waveform (`grayPowerUpFirst`, `Ssd1677Driver.h:51-58`), which
  today trusts BUSY alone.

**Noted, no test needed.**

- `0x21` gets a second byte (`:483` in the Picco init, `:622`), where the sheet has one (P 27/47). Harmless so far.
- mirrorY sets TB (`:58`, `:537`), which the sheet marks reserved (P 22/47, P 36/47). No board of ours sets mirrorY
  (all `NO_FLIP`), so this is latent.

**Device test.** The review gives none beyond reading the auto-fill wait lines. For the burst writes and the
inversion, time a gray pass from the serial log before and after. For the HV-ready read, log the `0x2F` bits beside
the "Wait complete: gray power-on" line.

**Gate.** The auto-fill and the burst writes go when the log shows the waits or the time they cost and a boot and a
gray pass look the same as before. The inversion and the burst writes change how bytes reach the chip, not what it is
told: a host test of the bytes sent plus one gray image on a device. The HV-ready read is a diagnostic, and changes
nothing until it shows BUSY lying.

**Expected gain.** The two auto-fill waits per boot and wake (length in the log, not read yet); a few ms per gray pass
for the burst writes (estimate); the rest small.
