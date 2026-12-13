# The X4's RAM ping-pong: the controller keeps the frame on the glass

The record of why an Xteink X4 whose SSD1677 has RAM ping-pong on is now driven like the X3: the controller keeps the
frame on the glass in its own previous-frame plane, so a fast refresh needs no copy of that frame from the host, and
lending or releasing the second framebuffer costs nothing on the glass. It covers the question, the camera test that
answered it, what changed in the SDK and the app, what it buys, what it does not, and what is still open.

SDK: `perf/ssd1677-ping-pong-baseline` (freeink-sdk `7894a074`, `7af9c184`). App: `perf/x4-ping-pong-baseline`. Code
is named by function; where a line is given it is from those trees.

## Summary

- **Question.** With RAM ping-pong on, does the X4's SSD1677 keep its previous-frame plane (RED) at the frame on the
  glass by itself, so the host can stop writing it and treat the X4's second framebuffer as the X3 treats its own?
- **Answer, on one X4 (2026-12-11):** yes. With the host's RED writes off, RED read back as the frame just shown
  after 16 of 16 full-frame fast refreshes and after every reader path tried, and the photographed glass was as clean
  as with the writes. A control that disabled ping-pong and the writes failed, as it had to.
- **What changed.** The SSD1677 driver says so in every build (`PanelDriver::FastBaseline::OldPlaneKept`) while
  ping-pong reads back on, the facade stops handing it a host frame where it knows the plane is current, and
  `fastRefreshNeedsHostFrame()` answers false on such an X4. The reader already plans around that answer, so it now
  takes the X3's paths on the X4: builds lend the buffer instead of keeping it, no RED seeds, no forced HALF after a
  popup, and the controller's plane is the baseline whether the buffer is at hand, lent or released.
- **What it buys.** Every chapter build gets the 48 KB block as its arena. One 48,000-byte plane write less per fast
  refresh with the buffer, two less after one without it: with the buffer released a turn took 614 ms against 633.5 ms
  with the host's writes (medians of ten, the production build on the camera stand). A whole class of ghosts (a fast
  refresh diffed against a stale RED, #1067) cannot happen while the plane is current.
- **What it does not buy.** A released buffer's turns were already fast refreshes before this change. The step from a
  HALF of about 1,860 ms to a fast refresh of about 630 ms came with the baseline resolver (refactor step S5, SDK #30),
  which A3a (#1110) pins; release 2.57 does not have it. The first camera run measured that step because its SDK
  predated the resolver; the production run below separates the two.
- **What it does not.** It does not free the second buffer for good: text anti-aliasing, the pre-rendered next page and
  every overlay still use it. It changes nothing on the X3, the S3 boards, the UltraChip X4s, the Picco, or an X4 whose
  read-back fails or reads ping-pong off.

## Background: where a fast refresh finds the frame before

The SSD1677 holds two planes: B/W, the new frame, and RED, the previous one. The X4's fast refresh (`0x22 = 0xFC`, the
OTP waveform of display mode 2) drives the pixels where the two differ; HALF (`0xD7`) and FULL (`0xF7`) are mode 1,
drive every pixel and write both planes from the frame. So for a fast refresh RED has to be the frame on the glass, and
until now the host made sure of it: before every fast refresh the driver loaded RED from `prev`, the secondary
framebuffer, which holds the frame on the glass after `displayBuffer()`'s swap.

That made the secondary buffer part of the panel's state on the X4:

- **Released** (a build, a cover decode, the sleep screen, a failed realloc), a fast refresh had no `prev`. Release
  2.57 turned it into a HALF unless the host had seeded RED from the secondary first and opted in
  (`syncRedRamFromFrameBuffer()`, `setSingleBufferFastDiff()`). Since the baseline resolver (refactor step S5, in A3a's
  SDK pin) it diffs against RED while the facade knows RED current, and is a HALF only where it does not. Either way,
  after such a fast refresh the driver rewrote both planes, 96 KB, to keep them matched.
- **Lent** (Background-B's build arena, the glyph and image scratch), the same, plus a RED seed at every lend site that
  wanted fast refreshes meanwhile (`BuildThroughGate`, `IndexingPopupGate`), a forced HALF after each popup, and the
  #1067 class of bug where a seed or a returned buffer was not the frame on the glass.
- **The reader kept it resident** during a chapter build when the heap allowed (`heapAllowsInPlaceBuild`), giving the
  build less headroom, to keep the baseline and the anti-aliasing live.

The X3 has none of this. Its UC8179c keeps the old frame in its own DTM1 (N2OCP), its driver ignores `prev`, and
`fastRefreshNeedsHostFrame()` is false: its builds always run with the buffer lent, its fast refreshes need no seed,
and it takes no HALF after a popup.

RAM ping-pong is bit 6 of byte F of `0x37` ("RAM Ping-Pong for Display Mode 2", SSD1677 sheet P 32/47; the sheet
names it and says nothing of what it does). The X4 we tested reads `0x2D` as `00 00 40 00 00 00 40 00 00 00 00`: on in
OTP. Since #1075 `Ssd1677Driver::enableRamPingPong()` sets it at `begin()` where the OTP leaves it off, and the driver
keeps the read-back (`oldPlaneFollowsRefresh()`).

Earlier evidence (2026-12-08, the same X4): three deferred fast refreshes that wrote no RED were clean with ping-pong
on and left the page before with it off. The display-buffer refactor (`docs/future_work/display-buffer-refactor.md`,
step PP) asked for the full answer before the driver could stop writing RED (its step S7).

## The camera test

Two runs, on the same X4:

- **First run (2026-12-11), the diagnostics experiment:** branch `test/x4-pingpong-suite` (app; pushed, no PR) with SDK
  `test/x4-pingpong-suite` (`52116209`), which sits on release 2.57's SDK pin and so has no baseline resolver.
- **Production run (2026-12-12):** branch `test/x4-pingpong-production` (app; pushed, no PR, `d9423b574`), the
  production change below with the suite's serial commands on top, on its SDK `7af9c184` (A3a's pin plus the trust).

The script is `tools/camera-lab/x4_pingpong.py`, the photo measure `tools/camera-lab/glass.py`. The X4 lay under the
20 MP lab camera (`tools/camera-lab/`), driven over USB by the serial test API.

### Arms

The same steps ran four times, each with one setting of the driver:

| Arm | Ping-pong | Host writes RED | Expect |
|---|---|---|---|
| today | on (OTP) | yes, as shipped | clean |
| trust | on (OTP) | no: no RED before a fast refresh, no resync after it, `fastRefreshNeedsHostFrame()` false | the question |
| fault | off (`0x37` cleared) | no | pages stack: proves the measures can see the failure |
| hostwrites | off | yes | clean: the host's writes alone keep the glass |

In the first run the trust arm ran the diagnostics experiment, which skipped every RED write. The production change
below writes RED from the secondary once where the facade does not know the plane current, so it writes at least what
the experiment wrote, never less. In the production run the arms are the shipped code with the trust switched at run
time (`EPD:TRUST:OFF|ON`): today is A3a's path (the resolver, the host's RED writes, `fastRefreshNeedsHostFrame()`
true), trust is what a kept-plane build boots with, and the fault arm leaves the plane to the controller with ping-pong
off through the diagnostics call `setTrustEvenIfOff()`.

### Measures

- **Planes.** After each step both controller planes were read back over the X4's bit-banged SDA
  (`readControllerPlane()`, about a second each) and compared byte by byte with frames computed on the PC: RED against
  the frame just shown and the one before, B/W likewise.
- **Glass.** Photos of a white and a black panel give each pixel's range; each photo is placed on its screenshot (the
  panel found by its marks, then a fitted shift field), turned into darkness (0 white, 1 black), and the ghost is a
  per-tile least-squares fit of the older pages' ink at pixels at least 4 px from the current page's ink. The numbers
  below are fractions of full black. Repeat runs agreed to about 0.001.

### Steps

- **blocks:** 16 full-frame fast refreshes moving a black block over white, then white over black, with HALF and FULL
  between them; a custom-LUT (`0xCC`) refresh; a fast refresh back to the frame RED holds.
- **text:** a 7-turn walk through a book with anti-aliasing off, Fast (one-pass), Two pass, and in Dark Mode.
- **paths:** the reader bars; a jump into a chapter not laid out yet and reading on while it builds; a standing lend;
  the sleep screen, then Home.
- **freed:** the secondary buffer released, ten turns, then reallocated.
- **idle** (trust only): 40 s without input, then a turn.
- **session:** a reading session with three chapter crossings with Text AA on Fast.
- **reboot** (trust only): restart, then three turns.

First run: run 4 (2026-12-11 20:18) is the run of record. Run 2 ran with the panel left inverted by run 1's cleanup
and is void; runs 1 and 3 stopped on script faults fixed since; where their steps ran, they agree with run 4.
Production run: one run, 2026-12-12 10:33 to 11:01, all four arms. Neither report is in git.

## Results

### Production build (2026-12-12)

**Verdict: confirmed.** Every check held and both controls failed as they must.

**The planes.** Trust: RED was the frame just shown after 16 of 16 block refreshes, after the text walks in all four
modes, the bars, the crossing, the idle turn, and three turns after the restart. Fault: after 0 of 16. Hostwrites: RED
held the frame before after 16 of 16. The planes swapped after the custom-LUT refresh in both today and trust.

**The glass, today against trust** (the page before, or the block's trail, as a fraction of black):

| Step | today | trust |
|---|---|---|
| block trail, black over white | 0.038 | 0.040 |
| block trail, white over black | 0.002 | 0.002 |
| a fast refresh back to the white frame | 0.022 | 0.024 |
| text, anti-aliasing off | 0.017 | 0.017 |
| text, Fast (one-pass) | -0.011 | -0.014 |
| text, Two pass | 0.020 | 0.021 |
| text, Dark Mode | -0.004 | -0.002 |
| chapter crossing during a build | 0.019 | 0.020 |
| reader bars | 0.015 | 0.015 |
| standing lend | -0.002 | -0.002 |
| sleep screen under Home | -0.004 | -0.006 |
| idle, then a turn | (not run) | -0.007 |

**The controls.** Fault: the block's trail reached 0.95 of the block, the page before showed at 0.460 with the older
pages under it (0.249, 0.266, 0.135, 0.102, 0.065), and a fast refresh back to white left 0.89 of the block.
Hostwrites: trail 0.041, page before 0.019, a fast refresh back to white 0.042. That last step read about twice the
first run's in every arm (0.01, 0.01, 0.02 then), with the same order between arms.

**Freed buffer** (the secondary released, ten turns): every turn a fast refresh in both arms.

| | today (A3a's path) | trust |
|---|---|---|
| turn, ms | 632 to 668, median 633.5 | 602 to 643, median 614 |
| free heap / largest block, released | 120,088 / 114,676 | 119,936 / 114,676 |
| largest block after the realloc | 65,524 | 65,524 |
| the page before after the turns | 0.016 | 0.017 |

The 20 ms between the arms matches the 96 KB the driver rewrites after each such turn with the host's writes (19.2 ms
at 40 MHz).
The first run's fragmentation after the realloc (38,900 bytes) did not come back.

**Session** (three crossings, Fast anti-aliasing): identical in both arms. 3 builds with the buffer lent, none
resident, 4 lends to Background-B, 3 build-throughs, no HALF for want of a baseline, 19 one-pass turns, median turn 645
and 644 ms, largest block during the session 59 to 65 KB.

**Restart.** Ping-pong and the trust read on after the restart, the boot line said `FAST baseline: the controller's own`
(that build still added `(RAM ping-pong on)`), and RED was the frame shown after 3 of 3 turns.

**The device log** held no crash and no display error; its one reset is the restart step. The heap's low-water mark was
30,244 bytes in today's session and 30,212 in trust's.

### First run (2026-12-11, diagnostics)

**Verdict: confirmed, on one unit.** Every check held and both controls failed as they must.

**The planes.**
- Trust: RED was the frame just shown after 16 of 16 block refreshes and after every reader step read back: the text
  walks in all four modes, the bars, the build-through crossing, the idle turn, and three turns after the restart.
- Fault: RED matched after 0 of 16.
- Hostwrites: RED held the frame before after 16 of 16, as the host had written it.
- **Ping-pong swaps the planes; it does not copy.** In the today and trust arms B/W held the frame before after 16 of
  16 fast refreshes, and the custom-LUT `0xCC` refresh swapped them too. The SDK's replay and the display simulator
  modelled a copy; both now swap.

**The glass, today against trust** (the page before, or the block's trail, as a fraction of black):

| Step | today | trust |
|---|---|---|
| block trail, black over white | 0.049 | 0.051 |
| block trail, white over black | 0.002 | 0.002 |
| text, anti-aliasing off | 0.020 | 0.0195 |
| text, Fast (one-pass) | -0.016 | -0.018 |
| text, Two pass | 0.024 | 0.024 |
| text, Dark Mode | 0.000 | 0.000 |
| chapter crossing during a build | 0.024 | 0.024 |
| reader bars | 0.037 | 0.038 |
| standing lend | 0.002 | -0.001 |
| sleep screen under Home | -0.006 | -0.007 |
| idle, then a turn | (not run) | -0.006 |

**The controls.** Fault: the block's trail reached 0.96 of the block, the page before showed at 0.462 with the older
pages layered under it (0.256, 0.285, 0.14, 0.11, 0.07), and a fast refresh back to the frame RED held left 0.89 of the
block. Hostwrites: trail 0.051, page before 0.021.

**Freed buffer** (the secondary released, ten turns):
- Today: free heap 77,704 to 118,164 bytes, largest block 65,524 to 110,580. Every turn took 1,844 to 1,883 ms: the
  facade ran each fast refresh as a HALF (the log still says FAST), with the HALF's clean glass. That SDK had no
  baseline resolver; with it (A3a's pin) these turns are fast refreshes, as the production run shows.
- Trust: the turns took 598 to 636 ms, as fast refreshes, and left what any fast refresh leaves (0.022, 0.019).
- After the realloc in the trust arm the largest block was 38,900 bytes: one release and realloc fragmented the heap.
  The trust arm's session ran after it, which is why its largest blocks (35 to 45 KB) sit below today's (59 to 65 KB).
  Lending, which the reader's builds do, cannot do this. The production run's realloc left 65,524 bytes in both arms.

**Session** (three crossings, Fast anti-aliasing): identical in both arms. 3 builds with the buffer lent, none
resident, 4 lends to Background-B, 3 build-throughs, no HALF for want of a baseline, 18 one-pass turns, median turn
643 ms. One-pass turns write RED from the host's mask anyway, so the saved RED upload does not show there.

**Other findings.**
- Mode 2 does not drive white over white: a fast refresh with RED = B/W = a frame without the block left the block at
  0.89 (fault arm). Black over black is another matter: in the fault arm the white block's trail over black stayed at
  0.01 to 0.23, against 0.31 to 0.96 for the black block's over white, so mode 2 drives some of those pixels. The
  simulator keeps the stricter rule (assumption A-SSD-1), which can only call more ghosts.
- The boot log line reads `SSD1677 display options 00 00 40 00 00 00 40 00 00 00 00: RAM ping-pong on in OTP`, so
  `sdaReadable` lets the read through on the X4.
- `SET:darkMode` over serial reaches the panel only with the next screen drawn: a script that goes Home before setting
  it back leaves Home inverted.

## What changed

### SDK (`perf/ssd1677-ping-pong-baseline`)

- **`FastBaseline::OldPlaneKept`** (`PanelDriver.h`): as `OldPlane`, and the controller keeps the plane at the frame on
  the glass after every fast refresh. The SSD1677 says it while `keepsOldPlane()`: ping-pong reads back on and the host
  has not turned the trust off (`setTrustRamPingPong()`, on by default). Otherwise it says `OldPlane` as before; the
  Picco's waveforms stay `Unstated`.
- **The facade decides, the driver follows** (`FreeInkDisplay::resolveBaseline()`). For a fast refresh on a kept plane:

  | The facade knows | `prev` | The driver |
  |---|---|---|
  | the plane is current | none, even with the secondary at hand | writes B/W only; syncs nothing after |
  | the plane is not current, the secondary holds the glass | the secondary | loads RED from it, once; the controller keeps it from then on |
  | neither | | runs a HALF |

  `oldPlaneCurrent()` is the existing tracking (refactor step S2): set by a HALF or FULL, by a fast refresh with no
  host frame, by a seed, by a gray cleanup from the displayed frame; cleared by every other RAM write (gray passes, the
  one-pass frame, maintenance, inversion, an aborted post-refresh, deep sleep).
- **The driver** loads RED whenever it is handed `prev`, and after a fast refresh on a kept plane writes nothing (the
  diagnostics experiment skipped `prev`; production lets the facade choose).
- **`fastRefreshNeedsHostFrame()`** is false on an X4 whose driver says `OldPlaneKept`, in every build.
- **Window refresh.** After the swap B/W holds the frame before the one on the glass, so a window written into B/W
  alone would drive the rest of the panel back to that frame. On a kept plane the driver sends the whole frame, and the
  facade hands it no host frame while the plane is current, so the secondary (which a window does not vouch for, audit
  F12) is never read. No app code calls a window refresh today.
- **Diagnostics** keep the fault for the camera test: `setTrustEvenIfOff()` leaves the plane to the controller while
  ping-pong reads off.
- **Tests** (`test_pro.cpp`, `testTrustRamPingPong`, in every build variant): one plane write per fast refresh with and
  without the secondary; the baseline holds through release, lend, a gray pass and its cleanup on a swapping panel and
  breaks on one that does not; a plane the facade does not know current is loaded once; the window sends the whole
  frame; switched off, the host frame is back. Breaking the window rule or the resolver's kept branch fails a case.

### App (`perf/x4-ping-pong-baseline`)

The reader asks `fastRefreshNeedsHostFrame()` wherever the X3 and the X4 used to differ, and every one of those
branches protects the X4's baseline, not the look of a refresh. So the pin flips them without a code change:

| Where | X4 before | X4 with ping-pong on, now |
|---|---|---|
| `chooseSectionBuildMode()` | resident when `heapAllowsInPlaceBuild()`, else lent | always lent (`IncrementalReleased`, which borrows) |
| `compileSectionCache()` | in place when the floors fit | lends the buffer as the build arena |
| build-through near a chapter's end (`BuildThroughGate`) | only after a RED seed, with the secondary holding the glass | no seed needed |
| `beginBuildThrough()` | `setSingleBufferFastDiff(true)` | nothing |
| first page after the hyphenation, font-room or indexing popup | forced HALF | fast, as on the X3 |
| a jump's dramatic-transition HALF | on the first content page | on the popup, as on the X3 |
| the indexing popup shipped async | RED seeded after it | nothing |
| `HalDisplay::syncRedRamFromFrameBuffer()` | seeds RED | returns at once |
| a fast refresh with the secondary | 96 KB (B/W and RED) | 48 KB (B/W) |
| a fast refresh without it, RED known current | 48 KB plus 96 KB of resync (a HALF on 2.57, without the resolver) | 48 KB |

The HALF after the indexing popup was the one branch that could have been about ghosting rather than the baseline.
The crossing step covers it: the page before showed at 0.024 in both arms. The hyphenation and font-room popups were
not filmed.

Also in the app:
- One boot log line, `FAST baseline: the host's frame | the controller's own`, so a field log says which path a unit
  ran. On an X4 the SSD1677's own line before it says why (`RAM ping-pong on in OTP`, set, or unreadable).
- The display simulator's SSD1677 model swaps the planes (assumption A-SSD-2).
- Comments that said "X3 versus X4" now say "a controller that keeps its own baseline versus one whose RED the host
  loads".

## What it buys, and what it does not

**Memory.** During a chapter build the X4 no longer keeps its 48 KB block out of the build's reach: every build gets
it as its arena, as on the X3, instead of running in the general heap beside a resident buffer. Where the buffer really
is released (a build escalated after a failure, the sleep screen, network trim, Serial Transfer, a realloc that failed)
the X4's fast refreshes stay fast, as they already do with A3a's resolver, and skip the resync after each. In the
camera session (Text AA on Fast) the builds lent already (the floors for a resident build were not met), so that
session changes only in the work around them.

**Refresh.** No forced HALF after popups, no seed before a lend. SPI per fast refresh: 9.6 ms less with the secondary
(48,000 bytes at 40 MHz), 19.2 ms less without it; measured with the buffer released, 614 ms against 633.5 ms per turn.
With one-pass text the turn writes RED from the mask anyway. A released buffer's turns are fast refreshes on A3a
already (about 630 ms, against a HALF of about 1,860 ms with release 2.57's SDK); that gain is the resolver's, not this
change's.

**Robustness.** While the plane is current the glass owes nothing to the secondary buffer: a stale secondary, a lend
returned without a word, a seed from the wrong frame can no longer reach RED through a fast refresh. Of the refactor's
ghosting cases, L3 cannot happen on a kept-plane X4 (nothing seeds RED, and the facade does not read the secondary while
the plane is current) and L4 needs ping-pong off. L1's shape, a resident build, no longer arises because builds lend as
on the X3; what closes L1 in the SDK is S4, whose gray cleanup writes RED from the secondary only while that is tracked
as the frame on the glass. Where the plane is not current the facade loads it from the secondary under the same
tracking, or runs a HALF.

**Not freed for good.** The second buffer is still needed for:
- the one-pass text anti-aliasing, whose mask is the frame on the glass ANDed with the new one
  (`beginOnePassMask()`), and the two-pass cleanup;
- the next page pre-rendered while the current one is read;
- overlays drawn over what is shown (popups, the light drawer, screenshots), until refactor steps S6 and A7 let them
  redraw instead.

Reading the frame back from the controller instead would take about a second over the X4's bit-banged SDA.

**A cost.** On a kept-plane X4 a page drawn while a build runs goes out in black and white until the build has
returned its block, as on the X3; before, a resident build kept anti-aliasing live on those pages when the heap
allowed.

## The check after every reset (2026-12-13, #1115)

- **Host suites:** the X4 rig stands in for a passed check (a host cannot read the controller); the baseline test now
  asserts that a driver whose ping-pong reads on keeps the host's plane until the check passes, and after a failed one.
- **Display simulator:** the SSD1677 model answers RAM reads, and a fifth X4 board, `pp-noswap`, reads on and never
  swaps. On the pinned SDK it failed 15 of 17 hand cases and 199 of 200 walks (C2 baseline, the boot screen under every
  page); with the check, 0 of 17 and the walks of `pp-off` in every app variant, dual and single buffer. Of 243 rows,
  the others are unchanged but `pre-A0` on `pp-otp` and `pp-set` (27 to 28 walks, C3 overlay base, the variant before
  the refactor).
- **On the X4** (ping-pong on in OTP), the production build: the check passed at the first FAST after boot (four rows,
  that FAST 604 ms), then Home's fast refreshes took 520 to 523 ms. A lab build that clears ping-pong in the controller
  and tells the driver it is on: the check failed at the same FAST (577 ms), and Home's fast refreshes took 533 to
  547 ms, the host writing RED. Cost: 16 B RAM, 1,320 B flash on the C3.
- **On the glass** (camera on the same X4, right after a flash and boot: six Home moves, Settings, four tab changes and
  four list moves; counted are pixels the frame keeps white, with every neighbour, that the glass shows darker than
  half way to black): master with the lab patch reproduces #1115. From the second fast refresh on, Home's tiles stay
  black (up to 33,041 such pixels a frame) and Settings shows the rows of earlier tabs and earlier selections (up to
  29,822). The check with the same patch: at most 197 on Home and 9 in Settings. The check on the panel as it is, two
  runs: no residue; the pixels flagged there come in dark and light pairs on opposite edges of the same glyphs, the
  camera's frames one pixel apart.

## Risks and how they are met

- **One unit.** Only one X4 was filmed; the #1067 reporter's X4 also reads ping-pong on in OTP. Each unit
  decides at boot: the trust applies only where `0x2D` reads back with the bit on (from the OTP, or set by
  `enableRamPingPong()` and read back). An unreadable register or a write that does not hold keeps the old path.
- **A panel that reads on and does not swap** ghosts like the fault arm. #1115's X4, on the first kept-plane build
  (`2.57-dev+560fd5e`), showed it: after the boot screen every fast refresh diffed against it, so selected Home tiles
  went black with the boot screen's text in them and Settings tabs piled up. Since then the driver checks each unit
  after every reset (`Ssd1677Driver::armPingPongCheck()`, `finishPingPongCheck()`): on the first FAST that changes one
  of eight probed rows it reads up to four RED rows before the waveform and again after it, before the host writes
  either plane, and keeps the plane to the controller only when RED holds the new frame. Until then, and for the rest
  of the boot after a failed check, the host writes RED as on an X4 without ping-pong; the facade's tracking after a
  FAST given `prev` (`oldPlaneFollowsRefresh()`, since #1075) waits for the same check. The boot line says "the host's
  frame"; the driver logs the check's verdict at the first FAST.
- **Partial writes of B/W.** Any refresh that writes part of B/W must write all of it on a kept plane. The window
  refresh does now; the gray window updates (`displayGrayscaleWindow`, `displayRetainedGrayscaleOverlay`) run only
  after a gray pass, which rewrites both planes, and have no app caller.
- **Deep sleep.** A wake on the C3 is a reset: `begin()` reads the register again and the first refresh is a HALF or
  FULL, which writes both planes. The restart step covered that; a real sleep and wake was not filmed.
- **Board scope.** Ping-pong is read only on the X4 (`FREEINK_DEVICE_X4`, the board check, `sdaReadable`). The X4 Pro,
  X4 Classic and Sticky SSD1677 never read it and keep `OldPlane`; they lend a PSRAM arena and never release the
  secondary anyway.

## Verification

- SDK host suites: all eleven display runners, the Pro suite in its four builds (dual and single buffer, with and
  without diagnostics). Two mutations (the window rule, the resolver's kept branch) each fail a case.
- App host suite: `ctest`, 100 % of 7,983 on the A3a base.
- Display simulator (`tools/display-sim/run_all.py`, 2026-12-12), all 26 boards, dual and single buffer, every app
  variant, against this SDK and against the `witchhunt` tip `d4fac965`, both with the swapping model: 182 rows, 180
  identical. The two that differ are the X4 SSD1677 with ping-pong on, in OTP and set by the driver, `target` variant:
  1 of 200 walks failed on the tip, 0 of 200 on this SDK. A2 and A3a stay clean on every board. The `target` walks that
  still fail (1 of 200 on the X4 SSD1677 with ping-pong off or unread, 2 of 200 on the X3) fail the same way on the
  tip: the open finding of a lend that keeps the displayed frame while a deferred async fast refresh is pending.
- The simulator first showed the driver-set board on the host's path: it fed the model the driver's writes only after
  each call, so the check after the `0x37` write in `begin()` read the bit clear. Register reads now see every write
  sent before them; the tip's rows did not change with that fix.
- The production build on the same X4, on the camera stand (2026-12-12, `bf98a2a9a`, Text AA on Fast), against
  A3a's build (`bd54221b4`) on the same steps:
  - boot: `RAM ping-pong on in OTP`, `FAST baseline: the controller's own`;
  - two jumps into chapters not laid out yet: both builds lent the block (`INCR_RELEASED`, a 48,000-byte arena) with
    no RED seed. On A3a the first build ran resident (a 10,240-byte arena from the heap) and both seeded RED. The
    largest free block after the first build: 63,476 bytes, against 40,948 on A3a;
  - each build page stayed on screen and the next ten turns all went one-pass, as on A3a; no display error line;
  - reading across a chapter end while the next chapter built: crossed with no RED seed, the page matched after the bars
    and after six turns back and six on, and the landing page was clean in the stand photo.
- The camera suite against the production build (2026-12-12, `test/x4-pingpong-production`): confirmed, all four arms;
  results above, with the measured turn with the buffer released.
- The X3 (2026-12-12, `6f709a290`, the same steps as A3a's X3 smoke run): boot line `FAST baseline: the controller's
  own`; 9 of 9 checks, every count equal to A3a's (both build pages kept with their AA, `endScratchLend` 14 of 14, no
  lend refused, the page drawn again after five turns on and five back matched to the pixel, no display error). The
  same nine of ten turns went one-pass; the tenth, the first into spine 12, took the pre-rendered page in two passes,
  as on A3a.

## Open

- **A user-facing switch** for the trust. Not needed while the check catches a unit that does not swap.
- **What #1115's unit reads.** Its boot log would say whether its OTP has ping-pong on or the driver set it; the check
  does not depend on which.
- **The rest of S7:** the other drivers state their baseline (the X3's, the UltraChip X4s', the Picco's, the A4's,
  LovyanGFX's), and `fastRefreshNeedsHostFrame()` and `asyncRefreshHoldsFrameBuffer()` are answered from the driver
  instead of `PanelSel`.
- **A8:** the gates' RED terms (`BuildThroughGate::seedsRed`, `IndexingPopupGate`'s seed order) are dead code on a
  kept-plane X4 but still serve an X4 whose read-back fails; drop them only with that case.
- **Single buffer on the X4.** With anti-aliasing off and the pre-render off, a kept-plane X4 needs the second buffer
  only for overlays. After S6 and A7 (overlays redraw when no displayed frame is kept) such an X4 could run on one
  buffer and keep the 48 KB. Not planned.
