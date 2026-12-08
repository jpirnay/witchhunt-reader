# SSD1677: RAM ping-pong for display mode 2

Part of [Panel controllers](../panel-controllers.md).

**Finding:** S1677-04 ([Solomon review](../../superpowers/specs/2026-12-03-display-datasheet-review-solomon.md)).
Board: the X4 first.

**Partly answered** (2026-12-08, the owner's X4, #1067). `0x2D` reads `00 10 40 00 00 00 40 00 00 00 00`: byte F
= `0x40`, so the OTP turns ping-pong on. With it on, three deferred FASTs that wrote no RED (the frame buffer lent)
were clean; with `0x37` written back with F = `00`, the same turns left the page before on the glass; with RED
written white before each one, the pages stacked even with ping-pong on. So the controller diffs against RED as it
stands and, with ping-pong on, copies the new frame into it after the update. Since then the X4 driver sets the bit at
`begin()` where the OTP leaves it off (`Ssd1677Driver::enableRamPingPong()`). Still open: the gain below, which needs
the driver to stop writing RED.

**Why it matters.** Each FAST uploads BW from `fb` and RED from `prev`, 96 KB. Without `prev` the driver rewrites
both planes after the refresh, another 96 KB. On an X4, a FAST downgraded for lack of a baseline took ~1755 ms
against ~476 ms ([secondary-buffer-management.md](../../secondary-buffer-management.md)). With ping-pong a FAST would
no longer depend on the host's secondary framebuffer, which is why a released secondary buffer costs a HALF today.

**What the sheet says.** Command `0x37`: "F[6]: RAM Ping-Pong for Display Mode 2, 1: RAM ping-pong enable, 0: RAM
ping-pong disable ... RAM ping-pong function is not support for Display Mode 1", and "A[7:0]~J[7:0] can be stored in
OTP" (P 32/47). `0x2D` reads the register back (P 30/47). The sheet names the feature without saying what it does.
That it keeps the previous image comes from other Solomon parts, from the reviewer's memory, not from this sheet. The
X4's FAST is mode 2 (`0xFC` has the `0x08` bit); HALF and FULL are mode 1.

**Where.** `libs/display/FreeInkDisplay/src/driver/Ssd1677Driver.cpp` at SDK `aa0074c6`: `:1005` and `:1020-1024`,
the FAST upload; `:1037-1042`, the rewrite of both planes when there is no `prev`.

**Harm to avoid.** `0x37` also carries the display-mode bit of each waveform set (bytes B to F). Written blind, it
could change which sets are mode 1 and which mode 2. Read `0x2D` first, then write back the same bytes with only F[6]
changed.

**Device test** (from S1677-04):

1. Read `0x2D` on an X4 (11 bytes). Done, above.
2. Run three FASTs that write BW only and never touch RED, with a moving block.
3. With ping-pong, the old block clears on each turn; without it, the second turn leaves the block behind. Shown
   with page turns rather than a block on 2026-12-08 (above); not yet on an X4 Pro or a Picco SSD1677 panel.

**Gate.** The block clears on every turn of step 3. Then a reading session with BW-only FASTs, checked for any trace
of the page before last, before the driver drops the RED upload.

**Expected gain** (S1677-04, computed): 48,000 bytes less per page turn, which is 9.6 ms at 40 MHz, 19.2 ms at 20 MHz
and 38.4 ms at 10 MHz; and no downgraded FAST after the secondary buffer was lent or released.
