# SSD1677: RAM ping-pong for display mode 2

Part of [Panel controllers](../panel-controllers.md).

**Finding:** S1677-04 ([Solomon review](../../superpowers/specs/2026-12-03-display-datasheet-review-solomon.md)).
Board: the X4 first.

**Partly answered** (2026-12-08, the owner's X4, #1067). `0x2D` reads `00 10 40 00 00 00 40 00 00 00 00`: byte F
= `0x40`, so the OTP turns ping-pong on. With it on, three deferred FASTs that wrote no RED (the frame buffer lent)
were clean; with `0x37` written back with F = `00`, the same turns left the page before on the glass; with RED
written white before each one, the pages stacked even with ping-pong on. So the controller diffs against RED as it
stands and, with ping-pong on, swaps the planes after the update, so RED holds the new frame (the 2026-12-11 read-back). Since then the X4 driver sets the bit at
`begin()` where the OTP leaves it off (`Ssd1677Driver::enableRamPingPong()`). On the same X4, one `0x37` write with
F = `00` held through UI FASTs, HALFs, a gray pass and seven one-pass text turns (no FULL ran); with the bit cleared
that way, `enableRamPingPong()` set it again and the lent turns were clean. Still open: using it (next section).

**Answered on the owner's X4** (2026-12-11, `tools/camera-lab/x4_pingpong.py`, run of record
`~/.local/state/witchhunt-work/scratch-lend-2026-12-11/pingpong/run4`). Both planes read back against frames computed on
the host, and the glass photographed, in four arms: today's driver, trust (`EPD:TRUST:ON`: no RED write before or after
a FAST, the reader treating the X4 as the X3), the fault forced (ping-pong off and no RED writes), and ping-pong off
with the host writing RED.
- With trust, RED was the frame just shown after 16 of 16 full-frame FASTs and after every reader step (7-turn walks
  with Text Anti-Aliasing off, Fast and Two pass, Dark Mode, the reader bars, a build-through chapter crossing, a
  standing lend, the sleep screen and Home, 40 s idle at 10 MHz, three turns after a restart).
- The glass with trust is today's: a block's trail 5.1 % of its darkness against 4.9 %; the page before on a text page
  1.9 % against 2.0 % (Two pass 2.4 % both, a crossing 2.4 % both). The repeat runs agree to about 0.1 %.
- The forced fault failed as it must: RED matched after 0 of 16, the block trail 96 %, the page before 46 % with the
  older pages stacked under it. With ping-pong off and the host writing RED, the glass was clean and RED read one frame
  behind after 16 of 16.
- Ping-pong **swaps** the planes, it does not copy: after a FAST, BW holds the frame before (16 of 16), RED the new one.
  The same after a refresh through a custom LUT (0xCC, the one-pass text sequence). After HALF and FULL (mode 1, both
  planes written) the next FASTs were tracked as well.
- With the secondary buffer freed (`EPD:BUFFER:FREE`, +40 KB free): today every turn became a HALF (about 1,860 ms);
  with trust the turns stayed FAST (about 610 ms) and the glass as clean as with the buffer.
- Mode 2 drives white-to-white pixels not at all: a FAST to the frame RED holds left 89 % of a block on the glass
  (fault arm). Black-to-black is driven: a white trail on black faded to 1-23 %.
- The boot line on this unit: `SSD1677 display options 00 00 40 00 00 00 40 00 00 00 00: RAM ping-pong on in OTP`.

Not covered: other X4 units (each must read ping-pong on: the trust is a per-unit decision), a real deep-sleep wake
(a restart was run), temperature, and FULL refreshes in the reader. The one-pass text frame still needs the host's
secondary buffer (its mask is the frame shown ANDed with the new one), so AA keeps the second buffer: what trust buys is
the X3's freedom to lend or release it during builds without a HALF, and one 48 KB RED upload less per FAST.

**Next: rely on it, as the X3 relies on N2OCP.** With ping-pong on, the SSD1677 keeps its own baseline, as the X3's
UC8179c does with N2OCP (`docs/contributing/eink-controllers.md`), whose driver ignores `prev` and whose
`fastRefreshNeedsHostFrame()` is false. The X4 still works as if the controller did not:
- each FAST uploads `prev` into RED, 48 KB;
- a deferred FAST with no `prev` rewrites both planes at its finish (#1070; 614 ms against 570 ms on a lent page);
- `fastRefreshNeedsHostFrame()` is true, so a lent or released secondary buffer still costs the X4 what it costs no X3:
  the FAST downgraded to a HALF after a release (~1755 ms against ~476 ms), B's RED seed, the HALF after a popup, and
  the build-through gate (`BuildThroughGate`).

Where `enableRamPingPong()` reported the bit on (from the OTP or set), the driver could skip those writes and the HAL
could answer false like the X3's. The prize on the C3: the 48 KB secondary buffer no longer carries the panel's
baseline, so lending or releasing it costs nothing on the glass.

To check before relying on it:
- Mode-2 refreshes that use RED for something other than the old frame: the gray passes and their cleanup
  (`cleanupGrayscaleBuffers`), the one-pass text frame (`_textAaRestoreOwed`). Does ping-pong copy BW into RED after
  them too, and is that what the next FAST needs?
- The gray cleanup writes RED itself, from the host's secondary buffer, after any copy the controller made. Ping-pong
  cannot correct a wrong host copy there: a lend returned before the pass left the write buffer's older frame in it,
  and in a host simulation of the driver the next page stacked over it with ping-pong on (#1067, the page a chapter
  build left on screen).
- HALF and FULL are mode 1, which ping-pong does not cover (P 32/47). They write both planes today; that must stay.
- A FULL refresh, which the 12-08 check never ran, and a deep-sleep wake (the reset reloads the OTP; `begin()` sets the
  bit again).
- Panels where the read fails (`unreadable`) or the write does not hold: they keep today's path.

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
