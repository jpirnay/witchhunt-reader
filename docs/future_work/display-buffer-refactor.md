# Display-buffer refactor after #1067

The refactor of how the display keeps track of the frame on the glass, step by step: what each step is, what is
merged, what is left, in which order, and what each one buys. The plan and its audit were written on 2026-12-09 in a
review that never entered the repository; this file is now the record.

State on 2026-12-11: app master `dd6c16bdd` (SDK pin `da900055`), SDK `witchhunt` tip `d4fac965`. Code is named by
function; line numbers drift, and where one is given it is from the tree named beside it.

## Why

#1067: on the X4 the page a chapter build left on the screen stayed under the next page. #1077 closed that path and
the reporter confirmed it on 2026-12-10. The review behind the fix found the cause in the protocol, not in one site:

- **Three places can hold the frame on the glass:** the secondary framebuffer (S), the write buffer (W) and the
  controller's old-data plane (O: RED on the SSD1677, DTM1 on the UltraChip parts, a driver shadow on the Picco, the
  SSD2677 and LovyanGFX). Callers had to keep the three in step by call order. No call checked the fact it relied on.
- **The facade knew, and five entry points did not ask.** `FreeInkDisplay` tracks whether S holds the frame on the
  glass (`_activeHoldsDisplayed`). The gray cleanup handed S to the driver as the baseline anyway (F16, the #1067
  line), as did the FAST's previous frame after a return (F6), the RED seed (F11), the window refresh (F12) and the
  overlay sync (F3).
- **Nobody tracked O.** The facade assumed it was current (a one-shot armed by every return) or took the caller's word
  (`setSingleBufferFastDiff()`). The app made up for it with RED seeds at many call sites, seven copies of a four-call
  lend preamble, per-feature gates (`BuildThroughGate`, `IndexingPopupGate`) and forced HALF refreshes.
- **The lend took the wrong block.** `borrowSecondaryBuffer()` lends the block that holds the frame on the glass and
  rebuilds it on return from whatever W holds. After a push W is two frames old and read by nothing; lending that
  block instead, as `borrowSecondaryBufferDuringRefresh()` already did, makes most of the protocol unnecessary.

The refactor moves the knowledge into the SDK facade (what S holds, what O holds, one baseline decision per refresh)
and lets the app say what it means ("lend me scratch; the page stays on the glass") instead of how to get there.

**Who is exposed.** The C3 boards (X4, X3): their lends take the secondary framebuffer. The S3 boards lend a PSRAM
arena and never touch the display's buffers (`HalCapabilities::keepsSecondaryBuffer()`), unless the arena cannot be
allocated.

## Invariants

The target state, stated so that a host test or a development-build check can test it. Master before the refactor
broke I1, I3, I4 and I5.

- **I1, baseline.** At the start of every differential refresh the controller's old-data plane equals the glass.
- **I2, a record always exists.** The frame on the glass is held by S (tracked) or by O (tracked), or the facade knows
  that neither holds it, and then the next full-frame refresh is not differential.
- **I3, no unverified statement to a driver.** A host buffer reaches a driver as "the frame on the glass" (`prev`, the
  cleanup's baseline, a seed) only when the facade tracks it as such or the caller states it at that call. A statement
  can be checked against a digest taken when the buffer last was the frame on the glass.
- **I4, overlay base.** A draw "over what is shown" starts from a buffer that is the frame on the glass, or is told
  there is none and redraws.
- **I5, lends keep the books.** After any lend, return, release or realloc, `displayedFrame()` is the true frame or
  null, never an older one.
- **I6, pending refresh.** `displayFinish()` gets the frame the pending refresh is painting.
- **I7, one holder.** A lent block has one holder.

## The ghosting cases L1 to L4

| Case | Boards | What goes wrong | State |
|---|---|---|---|
| L1 (#1067) | C3 X4, SSD1677 with ping-pong on or off; UltraChip C3 X4 in the simulator | the build page's text stays under the next page | fixed by A0 (#1077); reporter confirmed 2026-12-10; A2 replaced the fix with `PageStaysOnGlass` |
| L2 | C3 X4 and X3 | an overlay over Book Search's list composes over the list one update back, for up to a second | fixed at its site by A1 (#1078); A7 makes every overlay ask instead of copying a seed (I4); a redraw under it waits for A5 |
| L3 | C3 X4, SSD1677 | Book Search's glyph lend seeds RED from a stale secondary; the next FAST diffs against the wrong frame | fixed at its site by A1; S5 makes the seed refuse a secondary that came back from a lend |
| L4 (latent) | C3 X4, SSD1677 with ping-pong off or unreadable | after a lend, the FAST trusts a RED one frame behind | closed in the SDK by S5; the app gets it with A3a's pin. Every X4 read so far reports ping-pong on |

**L1.** A resident chapter build pushes its popup and its first page dual-buffered and ends with the page kept.
`armBuildPageGray` lends S for the deferred gray pass; the return copies the stale W over S (F9); the pass's cleanup
writes that into RED (F16); the next FAST diffs against it (F6). The simulator found it in 10 of 12 Back variants and
the forward case. Not on the X3, whose builds run released, so W is the page at the return. Not on the S3 boards,
whose lend is the arena.

**L2.** List frame F1 on the glass, S = F1, W = the older F0. Book Search's chapter parse borrowed without a sync and
returned: S := F0. Until the list redrew, every "draw over what is shown" (forced refresh, toggle notice, screenshot,
light drawer, popup) composed over F0. Low severity.

**L3.** After L2's lend, the list redraws with the glyph lend allowed. A glyph miss with the heap under the floor runs
`syncRedRamFromFrameBuffer()` from S: RED := F0, and the one-shot is cancelled. The return arms it again; the next
FAST diffs the new list against F0 while the glass shows F1. The trigger (a miss in a Book Search render with less
than the glyph's bytes plus 24 KB free) is from reading the code; it was simulated, not produced on a device.

**L4.** Any return followed by a FAST, when the push before the lend was a dual-buffer FAST and nothing has rewritten
RED since. The common shape is the reader's page prewarm lend after a pre-rendered page with AA off. With ping-pong
on, the controller copies the new frame into RED after each FAST and the case cannot happen. The X4 driver turns
ping-pong on at `begin()` where the OTP leaves it off (#1075); L4 is live where the register is unreadable or the
write does not take. The simulator's shrunk sequences: `PageFast > RenderedPage`, `PageFastAsync > RenderedPage`,
`Overlay > RenderedPage`.

## Order and dependencies

```
A0, A1                    fixes, merged
S1 -> S2 -> S3 -> A2      merged; the app pins S3
S3 -> S4 -> S5            merged in the SDK; the app pins them since A3a
A2 + S5 -> A3a -> A3, A4, A5, A6  A3a merged (#1110); A3 on its branch
S3 -> S6 -> A7            merged (SDK #32, #1113)
S5 + PP's X4 result -> S7  PP answered; S7's trust part merged (SDK #31, #1111)
A3..A6 + S7 -> A8         last
PP                        answered on the X4 2026-12-11
```

**The pin rule.** The app may not pin S4 or later without A3a in the same PR. S4 makes a gray cleanup after an
untracked return pass no baseline, which costs the X4 a HALF on the next turn; A3a is the step that ends the reader's
lends tracked. With S5 pinned, a hand-rolled lend site (Home and the others in A5) that returns untracked and then
releases costs a HALF on an X4 with ping-pong off, until A3 to A6 move it to `ScratchLend`.

| Step | Repo | Change | PR | State |
|---|---|---|---|---|
| A0 | app | keep the frame on the glass through the build page's gray lend | #1077 | merged 2026-12-09 |
| A1 | app | Book Search's lend keeps the list on the glass | #1078 | merged 2026-12-09 |
| S1 | SDK | replay the SSD1677 planes, check the baseline before every differential refresh | #25 | merged 2026-12-09, `9e9fe62d` |
| S2 | SDK | track whether the old-data plane is the frame on the glass | #26 | merged 2026-12-09, `33553768` |
| S3 | SDK | a scratch lend that keeps the displayed frame | #27 | merged 2026-12-09, `72caccaa` |
| A2 | app | pin S3; `ScratchLend` | #1083 | merged 2026-12-11, `dd6c16bdd` |
| S4 | SDK | the gray cleanup takes S as baseline only while tracked | #28 | merged 2026-12-10, `becaf004`; pinned by A3a |
| S5 | SDK | one baseline decision per full-frame refresh | #30 | merged 2026-12-10, `7f47996f`; pinned by A3a |
| PP | SDK + app | plane diagnostics for the X4's RAM ping-pong | SDK #29; app none | SDK merged `399b85f6`; answered on the X4 2026-12-11 (camera suite) |
| A3a | app | keep the composed one-pass AA through the reader's scratch lends; pin S5 | #1110 | merged 2026-12-12; X4 acceptance and X3 smoke passed |
| A3 | app | the reader's lends that draw nothing keep the page; B through `lendScratch()` | branch `refactor/reader-lends-scratchlend` | open |
| A4-A6 | app | each area lends through `ScratchLend` | none | not started |
| S6 | SDK | `restoreDisplayedFrame()` | #32 | merged 2026-12-12, `87a63380` |
| A7 | app | overlays ask for the displayed frame | #1113 | merged 2026-12-12; X3, X4 and EEGO A4 runs passed |
| S7 | SDK + app | the baseline model comes from the driver | SDK #31, #1111 | the SSD1677 trust part merged 2026-12-12 (`4ab27025`, `5fce5c3e4`); the rest not started |
| A8 | app | drop the gates' RED terms; docs | none | not started |

## The steps

### A0: the build page's gray lend (#1077, merged)

`armBuildPageGray`'s lend: before the borrow, where S holds the frame on the glass, seed RED and copy S into W. Fixes
L1. Cost: one 48 KB copy and one RED write (9.6 ms of SPI at 40 MHz) per chapter build that ends with its page kept,
not per page turn. A2 replaced it at the site.

### A1: Book Search's lend (#1078, merged)

The chapter-parse lend in `BookSearchActivity` gets A0's guarded preamble. Fixes L2 and L3 at that site.

### S1: replay the SSD1677 planes (SDK #25, merged)

`test_pro.cpp` replays the driver's bus traffic into a model of BW, RED and the glass and checks I1 before every
differential refresh. L1, L3 and L4 are cases, with L2's stale overlay base and the single-buffer async case. Benefit:
every later SDK step is tested against the planes, not against call order. Missing: only the SSD1677 is modelled in
the SDK's own suite; every other panel is modelled in the app's display simulator (`tools/display-sim/`, below).
Moving that into the SDK as a host test, beside `run_pro.py`, is open; it fits S7, where every driver's model counts.

### S2: track the old-data plane (SDK #26, merged)

`oldPlaneCurrent()`: whether O holds the frame on the glass, kept by every refresh, seed and cleanup;
`isRedRamSynced()` reports it. The SSD1677 driver keeps what `enableRamPingPong()` read back as
`oldPlaneFollowsRefresh()`. Nothing decided on it yet. C3 cost: flash +200 B, RAM unchanged.

### S3: the scratch lend (SDK #27, merged)

`lendScratch(LendKeeps)` and `endScratchLend(WriteBufferHolds)`, beside the old calls.

- `LendKeeps::DisplayedFrame` lends W's block (two frames old) and makes the frame on the glass the single
  framebuffer: no copy, no bus traffic. `LendKeeps::WriteBuffer` lends S, as `borrowSecondaryBuffer()` does.
- `endScratchLend(DisplayedFrame)` says "nothing was drawn since the last push". The facade accepts it only if it
  knows itself that nothing shipped since (`_lentFrameShown`) and, where `FREEINK_CHECK_LEND_STATEMENTS` is defined,
  a digest of the framebuffer matches. An accepted word makes S the tracked frame again. `Unknown` is the safe default.
- The lend seeds RED by rule: only where `oldPlaneCurrent()` is false and S holds the frame.

### A2: `ScratchLend` (#1083, merged)

- The app pins `da900055`: master's previous pin (`00a61260`) plus S1 to S3, without S4 and S5. On the SDK that commit
  is branch `pin/scratch-lend-a4`, merged into `witchhunt` as `d4fac965`.
- `HalDisplay::lendScratch()`/`endScratchLend()` follow `borrowSecondaryBuffer()`'s rules (the PSRAM arena on S3, the
  SPI bus lock, refused during a standing lend); `GfxRenderer` passes them through and follows the framebuffer pointer.
- `ScratchLend` (`lib/GfxRenderer/ScratchLend.h`) replaces the reader's `LentSecondary`, constructed with what the
  host keeps: `Keeps::PageStaysOnGlass` (A0's and A1's sites) or `Keeps::FrameBeingDrawn` (every other former
  `LentSecondary` site). Every lend still ends as `Unknown`.
- Device runs (2026-12-11, `8f3bf2dbe`) on the X4, X3, EEGO A4 and X4 Classic: a jump into a chapter not laid out
  yet, reading on into a chapter while it builds, Book Search over 31 chapters, Dark Mode, quick turns and pictures
  all passed. The X4's panel was photographed clean; on the other three the screenshots were compared. The Picco ran
  an earlier head, without Book Search. Murphy, X4 Pro, T5S3 and Sticky did not run it.
- C3 cost, including S1 to S3: RAM +16 B, flash +884 B.
- Benefit: no 48 KB copy at the two sites, and a RED seed only where RED is behind.

### S4: the gray cleanup's baseline (SDK #28, merged, pinned by A3a)

Narrowed by the audit to two changes. `cleanupGrayscaleWithPreviousBuffer()` passes S to the driver as the baseline
only while S is tracked as the frame on the glass, and nullptr otherwise (W still gets S's bytes, so the screens that
draw over W keep working). The facade forgets the displayed frame only where a call changes a buffer; before, ten
entry points forgot it ahead of their no-op guard. Behaviour: after an untracked return, a gray cleanup gives the
driver no baseline, so the X4 takes a HALF on the next turn. Hence the pin rule.

### S5: one baseline decision per refresh (SDK #30, merged, pinned by A3a)

- `PanelDriver::fastBaseline()`: `OldPlane` (the SSD1677, every config but the Picco's waveforms), `HostFrame` (the
  Murphy's UC8253, whose FAST writes `prev` into its old plane every time), `Unstated` (the default; every other
  driver keeps the facade's old rules until S7).
- `resolveBaseline()` at the seven full-frame push sites: for a stated driver, a FAST gets S while S is the tracked
  frame; failing that, an `OldPlane` driver diffs against O while `oldPlaneCurrent()`; otherwise the FAST runs as a
  HALF. The one-shot after a return and `setSingleBufferFastDiff()` no longer decide anything for these drivers; both
  stay for CrossPoint parity.
- A borrow or release first seeds O from S where S holds the glass and O is behind (`OldPlane` only).
- `syncRedRamFromFrameBuffer()` (`OldPlane`) writes nothing where O is current or S came back from a lend (audit F11).
- Closes L4. Verified on the host only: eight suites, every L1 to L4 case keeps the baseline with ping-pong on and off,
  17 mutations of the resolver and the seeds all caught. C3 cost: RAM +0, flash +276 B.
- Left open: F12, and every `Unstated` driver (S7).

### PP: plane diagnostics for the X4's ping-pong (beside the queue)

Answers whether the SSD1677 keeps RED current by itself, as the X3's UC8179c does with N2OCP. If it does, S7 can stop
the X4 uploading RED before every FAST.

- **SDK #29 (merged):** `readControllerPlane()`, `setRamPingPong()`, `setTrustRamPingPong()`, compiled only under
  `FREEINK_PLANE_DIAGNOSTICS` and only for the X4.
- **SDK `refactor/sda-readable` (`dd517cb4`, pushed, no PR):** `BoardConfig::DisplayPins::sdaReadable`, set only on
  the X4, replaces the driver's X4 board check for the read-back. No host suite builds that path; only a C3 firmware
  build compiles it. Its PR goes with the app's PP PR. Merge `witchhunt` into it first.
- **App `feat/plane-diagnostics` (`eff122305`, pushed, no PR):** serial `CMD:EPD`, `EPD:PINGPONG:ON|OFF`,
  `EPD:TRUST:ON|OFF` in the `default` env, and `tools/plane_check.py` with three modes: `check` (ping-pong on: RED
  equals the new frame after each FAST), `negative` (off: RED lags one frame) and `trust` (the driver skips its RED
  write; watch the glass). It sits on #1083's head from before its master merge and pins the #29 branch before its
  merge (`00a23225`): rebase onto master and re-pin onto `witchhunt`.
- **Evidence so far, all on the owner's X4:** 2026-12-08, register `0x2D` reads ping-pong on in OTP, and page turns
  that wrote no RED were clean with it on and left the page before with it off. 2026-12-11, a diagnostics build of
  #1083: with ping-pong off, RED read back 19,653 bytes behind after a FAST, and level with the glass after Book
  Search's lends.
- **Answered** (2026-12-11, one X4, the camera suite on `test/x4-pingpong-suite`, app and SDK, pushed, no
  PR): with ping-pong on the controller **swaps** B/W and RED after every mode-2 update, the custom-LUT refresh
  included, so RED is the frame just shown. With the host's RED writes off, RED matched after 16 of 16 fast
  refreshes and after the text walks (AA off, one-pass, two-pass, Dark Mode), the bars, a build-through crossing, an
  idle turn and a restart; the glass matched the shipped path's; the controls failed. The boot log line shows
  `sdaReadable` lets the read through. Record: [docs/design/x4-ram-ping-pong.md](../design/x4-ram-ping-pong.md).
- **Left:** the diagnostics code itself (`readControllerPlane()` behind `sdaReadable`, the serial `CMD:EPD`) is not on
  master; it lives on the suite branches and on `feat/plane-diagnostics` / `refactor/sda-readable`.
- **Not answerable on the owner's Picco:** it carries the SE0400NQW47 panel with an SSD2677, which takes old and new
  in one write and has no controller-kept old plane. The Picco plane reads are parked: SDK
  `feat/picco-plane-diagnostics` (`4e6180ca`), app `parked/picco-plane-check` (`acc4d7b15`). Only the X4 can answer.

### A3a: one-pass AA through the reader's lends, and the S5 pin (merged, #1110)

Branch `perf/reader-keep-lend` (pushed). Master merged into it on 2026-12-12 (`4148fe32d`); it pins the `witchhunt`
tip `d4fac965`, which holds master's `da900055` and S5's `7f47996f`.

1. Pin `witchhunt` `d4fac965` (S4 and S5 on top of master's pin).
2. HAL: a refused "displayed frame" word is logged as an error only where the lend kept the page and nothing shipped
   since (the caller drew while lent). A gray cleanup with no baseline logs a line.
3. `ScratchLend` ends `PageStaysOnGlass` with `WriteBufferHolds::DisplayedFrame` (`armBuildPageGray`, Book Search).
4. The eight development envs define `FREEINK_CHECK_LEND_STATEMENTS=1`; release envs trust the word.
5. The chapter build's lend comes back with the word when the build page was the last frame shipped, so
   `armBuildPageGray`'s lend starts tracked.
6. The page prewarm in `renderContents` lends `PageStaysOnGlass` on every page; the write buffer is cleared after the
   lend. `prewarmKeepsFrameOnScreen()` and its heap path go.

**Benefit.** On the X4 with Fast AA, the first turn after a kept build page goes one-pass; today
`beginOnePassMask()` refuses there because the return cleared the tracking, and the turn goes two-pass. The prewarm
stops taking glyph scratch from the heap. The app gets S4 and S5, which closes L4.

**Checked.** The display simulator (`tools/display-sim/`, variant `A3a`), on master's pin and on the `witchhunt`
tip: the one-pass mask is accepted after the keep-lend and the gray pass, on the four X4 ping-pong states and the X3's
UC8253 (the boards that compose one-pass text), with no hard violation; its walks are clean on all 26 boards.

**Done since** (2026-12-12):
- Master merged in and re-pinned onto `d4fac965` (a merge, not a rebase: the branch was pushed).
- The audit item on lends during the one-pass mask (under "Open audit findings"): no lend is out while the mask is.
  The prewarm's lend closes in its own block before the page's BW render, and `displayComposedOnePass()` takes no
  lend between `beginOnePassMask()` and `displayOnePassFrame()`.
- Host suite: 100 % of 7,983. Size against master in the same worktree (`default`): RAM +8 B, flash +742 B, S4 and S5
  included.

- X4 acceptance (2026-12-12, `bd54221b4`, Text AA on Fast): two jumps into chapters not laid out yet each kept the
  build page (`AA owed`); the first turn after it, and every one of the ten turns, logged `One-pass AA (composed)`;
  every lend's word was taken (`endScratchLend` 3 of 3), no display error. The glass was clean in the stand photos.
- X3 smoke run (2026-12-12, the same build and steps): both build pages stayed on screen with their AA, the page
  drawn again after five turns on and five back matched to the pixel, every lend's word was taken (`endScratchLend`
  14 of 14), no display error. Nine of the ten turns after the builds went one-pass; the first turn into spine 12 took
  the pre-rendered page and replayed its AA in two passes. Not compared with master on the X3.
- PR #1110: CI passed on every env; merged 2026-12-12.

### A3 to A6: every lend through `ScratchLend` (A3 on its branch)

One PR per area. Each picks `Keeps` per site, deletes the site's RED seeds, flags and comments, and ends lends
tracked where the page stayed. Depends on A3a (the pin and the statement check). Benefit: with S5 pinned and
ping-pong off, an untracked return followed by a release costs a HALF; these steps make the returns tracked again.
The tracking readers (`saveWakePage`, Background-B's `seedsRed`, `applyHygiene`, `beginOnePassMask`) see "untracked"
after every `FrameBeingDrawn` return today.

- **A3, the reader's lends** (`EpubReaderActivity`): `onExit`'s star parse (`FrameBeingDrawn` on master, but nothing
  draws after it and the return seeds S from a stale W when no pre-render is restored: make it `PageStaysOnGlass`);
  `stepStarredPages` and `warmPageForImageLane` (choose `Keeps` from `preRenderedPage.ready`); `starJumpTarget`;
  `renderContents`' warm lend; `openFootnoteSheet`; `beginBackgroundBorrow`/`endBackgroundBorrow`.
- **A4, the reader's builds:** `recoverSecondaryBufferIfNeeded` (three branches on hand-kept flags),
  `compileSectionCache`'s lend, release and realloc, `resolvePendingImageHeadersFromFramebuffer` (both lend with no
  RED seed: right with ping-pong only), the incremental build's start, and the build popup's seed after an async
  popup.
- **A5, the other screens:** Home's cover loads, the file browser, font selection, dictionary word select, the
  finished-book screen, first-open indexing in `ReaderActivity` (both lend kinds), the sleep screen's gray-plane
  borrow, Serial Transfer.
- **A6, network and Bluetooth:** `NetworkMemoryTrim` (returns a lend it does not own, then seeds from S) and
  `BleRadio`'s standing lend.

**A3, on branch `refactor/reader-lends-scratchlend`.**
- `EpubReaderActivity::quietLendKeeps()`: a lend that draws nothing keeps the page on the glass unless a pre-render
  waits in the write buffer (`preRenderedPage.ready` or `usePreRenderedBuffer`), whose block that lend would hand out.
  The star parses (`onExit`, `stepStarredPages`, `starJumpTarget`), the image lane and the footnote capture take it.
- The picture warm in `renderContents` writes the image caches alone (`ScopedCacheOnlyImageWrites`, as the lane does)
  and its lend keeps the page; the clear before its return goes.
- Background-B lends through `lendScratch()` instead of seeding RED and borrowing. Its return says `DisplayedFrame`
  where it kept the page and no page was drawn while it was out (`backgroundDrewWhileLent_`, set where
  `recoverSecondaryBufferIfNeeded` lets a build-through page draw). A quiet borrow draws nothing (every render gives
  the block back first, an overlay suspends the work), and B starts only with no refresh pending. A build-through
  alone does not make the return unknown: armed on a chapter's last pages, it often finishes with no page turned (X4:
  the first device run returned it unknown, and the turn into the next chapter went two-pass). The gate still reads
  `backgroundRedSeeded_`, computed as before; its RED terms are A8's.
- The display simulator's variant `A3` (three operations: `ReaderLend`, `BackgroundBorrow`, `ImagePage`, and rows
  `lend`, `bb`, `img`, `bbt`, the last a build-through that draws no page), on SDK `0761be1d`: on the X4 SSD1677 in its
  four ping-pong states and the X3 UC8253 the frame stays tracked through each and the next turn goes one-pass, where
  `A7` loses it, goes two-pass and leaves 1,077 gray pixels on the X4 and 1,074 on the X3. Its walks fail on no board;
  `A7`'s fail 11 to 14 of 200 on each C3 board (an overlay over a write buffer the display does not know).
- Device runs, X4 (camera) and X3 (log): a bookmark's parse lends the displayed frame and gets it back tracked; the
  starred page drawn again after four turns on and four back differs by no pixel. B's build on a chapter's last page
  comes back tracked and the turn into the next chapter goes one-pass on both (two-pass on master); a turn into the
  chapter B is still building hands the build to C. The image lane's lend and the page-turn warm (reached on the X3 by
  turning past the lane's window) come back tracked. No display error and no wrong lend statement in any run.
  Ghosts on the X4, the same before #1075 (795088671), at #1075 and on master under the same turns, so older than the
  refactor: a two-pass turn leaves the previous page dark, a one-pass turn after a page drawn HALF + gray (a jump) a
  light ghost of its text, and a picture page shows the page before faintly in its dark areas. A3 adds one one-pass turn
  (the one after B's last-page build). The two-pass ghost, measured with the camera (the darkening at the previous
  page's ink after the turn, in camera grey levels, paper about 114, five to twelve turns a case):
  - Any FAST turn leaves about 1.8 (sd 0.5, 28 turns), AA off as well: the panel's OTP partial waveform.
  - A two-pass turn adds 1.6 to that, whatever drew the page before (one-pass, two-pass or AA off). Its own gray
    refresh makes it: with that refresh skipped (planes, LUT and RED cleanup as usual) the turn equals a FAST turn.
    The ghost does not grow over the next 15 s on the page.
  - The gray LUT writes VCOM 0x30, the value the OTP's 90 C waveform loads (the X4's HALF, 1A=5A); the
    room-temperature FAST loads 0x10 (0x2D's second byte read back before each push). With the gray pass left at 0x10
    the extra is 0.6 (t = 2.1), and the AA tones show no change at the camera's resolution.
  - Release 2.51 has the same ghosts. Its extra measured 0.4, 2.54 to 2.56 1.1 to 1.3; their pages differ (the
    chapter lays out to 105 to 130 pages), so that is no clean step, and none falls at 2.55's early power-on.
  It is not the simulator's C5: C5 counts old gray left inside the new page's letters, and the gray cleanup does give
  the next FAST the shown B/W frame, AA pixels black, so the old letters are driven. The X4's AA gray pass now keeps
  the panel's VCOM (SDK `Ssd1677Driver::grayKeepsPanelVcom()`, a board check), so the table taken verbatim from the
  stock firmware loses only its VCOM byte there; the X4 Pro and the X4 Classic's SSD1677 still write it, unmeasured.

### S6: `restoreDisplayedFrame()` (SDK #32, merged)

`bool restoreDisplayedFrame()`: "the next draw is an overlay on what is shown". It copies the tracked frame
(`displayedFrame()`) into W and returns true, or changes nothing and returns false: while lent or released, after an
untracked return or a realloc, after an inversion until the next push, and always in single-buffer mode. It touches no
panel RAM. `syncWriteBufferFromActive()` stays as it is for CrossPoint parity. The SDK host test walks each of those
states, L2's sequence included; a mutant that copies like the old call fails it. The display simulator gives the same
182 rows as `witchhunt`.

### A7: overlays ask for the displayed frame (#1113, merged)

Branch `feat/overlays-ask-displayed-frame`, pinning S6 (`87a63380`). It builds the design agreed in the "Framebuffer
contract" item of [display-and-refresh.md](display-and-refresh.md), which it removes: one routine and a redraw hook
instead of a sync and a hook at every caller; an RAII guard, new `drawPopup()` signatures and an SDK type for "the
displayed frame" were rejected there. It departs from that design where the list below says why.

- `Activity::redrawVisibleFrame()` replaces `prepareFramebufferForCapture()`; default false.
  `ActivityManager::ensureWriteBufferShowsPanel(what)` asks it, then `restoreDisplayedFrame()`, and logs (debug) when
  neither knows the frame. The light-drawer gesture, a toggle notice, a screenshot, the forced refresh, the radio's
  lend and its give-back, and the serial `LEND STANDING` call it.
- The reader's hook takes the display's copy first and gives up the pre-render it overwrote. Where the display does
  not know the frame it draws the page again only if a pre-render was staged, as the old hook did, not always: during
  a build of the current section the panel shows the build's page or the Indexing popup, which a page drawn from the
  section is not. The Txt, Md and Xtc readers do not override it: nothing of theirs is staged in W, and the sleep
  screen's statics read the position from the card and draw Markdown as plain text.
- The popups and busy indicator in `BaseTheme` and `LyraTheme` take only the display's copy
  (`BaseTheme::overlayOnDisplayedFrame`): they are drawn from the middle of a screen's own work, where its redraw must
  not run. So do the light drawer's later passes and the reader's live bars.
- `showBusyIndicator()` takes only the copy too, without the screen's redraw, which would cost the reader a page draw
  before every slow transition; it skips where the display does not know the frame, which replaces its
  `hasSecondaryBuffer()` test.
- Where the frame is not known, every other caller draws over W as it stands instead of copying an untracked
  secondary. That secondary was seeded from W at its return, so the two differ only where something was drawn into W
  since. A redraw of non-reader screens under an overlay is not built: once A3 to A6 end every lend tracked, only a
  release, a realloc and an inversion are left before their next push (D5 in display-and-refresh.md).

Checks: host tests 100%, all eight envs build, X3/X4 RAM unchanged. The display simulator's `A7` variant (A3a's
lends, overlays as built here, flagged wherever their base is not the frame on the glass) is clean on all 26 boards,
row for row as A3a. No host harness compiles `GfxRenderer` or the manager; the migration is reviewed by eye.

On the X3 (2026-12-12, `4f2fe49fd`, 16 of 16 checks): three times, a capture taken with the next page pre-rendered in
W was the page on the panel, the hook gave the pre-render up, the next turn showed the next page, and the page drawn
again matched the capture to the pixel. The serial standing lend taken over a pre-render gave it up the same way; a
turn while lent went on, and a capture while lent (the reader drew its page again over a new pre-render) matched the
page. Not exercised: the busy indicator, and a caller that hears "not known".

On the X4 (2026-12-12, the PR head `31551975d` with master merged in, so with S7's trust part; 16 of 16 checks, the
same steps with the camera on the glass): the same results, and the glass showed the captured page and then the next
one with no trace of the page before. One popup heard "not known": the Indexing popup on a book's first open, right
after first-open indexing's lend came back without a word (`ReaderActivity`, A5). That return seeds the secondary from
W, which was synced from the panel just before the lend, so the old copy and W as it stands are the same bytes there.
The busy indicator left early on Back to Home on both boards, before any of A7's code, so it is still not exercised.

On the EEGO A4 (2026-12-12, the PR head `47ebea5d1`; 20 of 20 checks): the light drawer, pulled down from the top edge
with the next page pre-rendered in W, twice. The reader gave the pre-render up, and the drawer's frame differed from
the page on the panel only in the drawer's band (rows 22 to 369 of 768); below it, the next page differs from the
page by over 32,000 pixels, so a drawer composed over the pre-render would have shown. A brightness step (a later
pass, over the display's copy) redrew only inside the band; Back showed the same page to the pixel, and the next turn
went on to the next page. The reader bars' Light action gave the same band over the same page. The same 20 checks
pass on a local merge of #1113 with #1114 on the SDK's `fd1f71b2` (the A4's B/W refresh made asynchronous, SDK #33).
No caller heard "not known". The standing lend does not apply there: an S3 board keeps its secondary, and the serial
lend refuses.

### S7: the baseline model comes from the driver (trust part merged)

- Every driver states its FAST baseline; S5 started with the SSD1677 and the Murphy. The others keep their own
  baseline (the X3 drivers, UC8179, UC8279 X4, SSD2677, the Picco config, the A4, LovyanGFX) and need an answer that
  says so.
- `fastRefreshNeedsHostFrame()` and `asyncRefreshHoldsFrameBuffer()` are answered from it instead of `PanelSel`.
- The audit items that need the driver's answer: `_oldPlaneCurrent` is set by seeds that the driver ignores (only the
  SSD1677 and PaperMono implement `seedPreviousFrame()`); a Picco FAST with no host frame is noted current while RED
  keeps `_piccoOld`; a FULL with `fullFromPrevious` (no profile) leaves RED holding `prev`.
- **Merged, the trust part** (SDK #31, `4ab27025`; app #1111, `5fce5c3e4`): `FastBaseline::OldPlaneKept`, stated by
  the SSD1677 while ping-pong reads back on. The facade hands it no host frame while `oldPlaneCurrent()`, loads RED
  from S once where it is not, and
  `fastRefreshNeedsHostFrame()` is false on such an X4, so the reader takes the X3's paths there. The window refresh
  sends the whole frame on a kept plane. The display simulator: 180 of 182 rows unchanged against the tip; the X4
  SSD1677 with ping-pong on, in OTP and set by the driver, one walk better each.
- On the X4 (2026-12-12) the production build logged the controller's baseline at boot, lent the block to both chapter
  builds with no RED seed (A3a: one resident build, two seeds), kept one-pass AA on every turn and read through a
  chapter end while it built. The camera suite against it confirmed the trust in all four arms, with the glass level
  with A3a's path. With the buffer released a turn took 614 ms against 633.5 ms on A3a's path (medians of ten). The
  larger step, a HALF of about 1,860 ms turned into a fast refresh, is S5's and ships with A3a. On the X3 the
  same smoke steps as A3a's gave the same counts. Record:
  [docs/design/x4-ram-ping-pong.md](../design/x4-ram-ping-pong.md).

Depends on S5 (merged), PP's X4 result for the trust part, and a device check on each board whose answer changes.
Benefit: the UltraChip X4s, the Picco, the A4 and the T5S3 lose a needless HALF when single-buffered. With the trust,
one plane write less per FAST on the X4 (48,000 bytes, 9.6 ms at 40 MHz), and the C3's secondary framebuffer no longer
carries the panel's baseline, so lending or releasing it costs nothing on the glass. It is the "Split PanelSel from the
baseline model" item of [display-and-refresh.md](display-and-refresh.md); write the driver conformance test of that
file's "no-baseline contract" item with it.

### A8: drop the gates' RED terms, and the docs (not started)

`BuildThroughGate::seedsRed`, `mayBegin`'s RED terms, `IndexingPopupGate`'s seed order, and
`forceHalfRefreshAfterPopup_` where it only covers a missing baseline. The HALFs that clean a popup's ghost for quality
stay. Docs: [secondary-buffer-management.md](../secondary-buffer-management.md), the framebuffer section of
`.skills/SKILL.md` (name the two `Keeps`, and that `PageStaysOnGlass` must never run with a pre-render pending: it lends
the write buffer's block). Depends on A3 to A6 and S7.

## Open audit findings

The audit of 2026-12-09 read S1 to S4 and every app path into the SDK. What it found and what is still open:

**Left for S7 (SDK).**
- For `Unstated` drivers, `consumePrevFrameFor()` still hands the driver an untracked S: a window refresh, then a full
  FAST, leaves ink.
- `_oldPlaneCurrent` set by seeds the driver ignores; the Picco and `fullFromPrevious` cases (above).

**SDK, pre-existing, a PR each.**
- F12: `displayWindow()` hands the driver S as the previous frame without asking whether S is tracked. No app caller
  (`GfxRenderer::displayWindow` is unused). The fix keeps S in step through a window by copying the painted rectangle,
  which needs the driver to report what it painted. The simulator also found the Murphy's window refresh leaves the
  facade's previous frame stale. Do it before anything calls a window refresh.
- Lends and releases are granted while the one-pass mask is out, and `displayOnePassFrame()` then swaps in a null
  page. No app path was found that does it (the composed one-pass draws under `RenderLock`, and the reader skips the
  glyph lend). Refuse the lend while `_onePassMask` is set. Recheck before A3a's PR, which lends on every page.
- A lend that keeps the displayed frame (`lendScratch(DisplayedFrame)`), taken while a deferred async FAST is pending
  and followed by pushes while lent: the first push diffs against the wrong plane (simulator, `target` variant on the
  `witchhunt` tip: 71,177 px on the X4 SSD1677, 1 walk of 200 in each ping-pong state, 2 on the X3 UC8279; shrunk
  `PageFastDeferred > LendScreen`). No shipped path and not A3a: their lends that push do not keep the frame. A3's
  Background-B borrow keeps it and pushes while lent in a build-through, but starts only with no refresh pending
  (`lookAheadMayRun`, under the render lock). A5 needs it settled: finish the pending FAST at such a lend, or refuse
  the lend.
- An async FAST while lent or released re-reads the live framebuffer at its finish (`_pendingFrameSync`) after
  `noteFullFramePush()` already marked O current. A redraw before the finish leaves the wrong frame on the glass (a
  host test shows it). S4 and S5 did not touch it.
- An overlay `displayGrayBuffer()` (factory mode or a custom LUT) keeps `_activeHoldsDisplayed` set while the glass
  shows an absolute picture. Harmless on the SSD1677, whose `_needsGrayClear` covers it.
- Single-buffer build (no env of ours) on an SSD1677 without ping-pong: a shadowed async push left RED one frame
  behind (simulator; `PageFastAsync > PageFastAsync > PageFast`). Clean in the simulator since S5; no device builds
  this mode.
- Test gaps the audit's mutations left: the plane clears in `abortPostRefresh`, `runMaintenance` and
  `displayOnePassFrame`; `keepDisplayedCopy()` while lent; no X3 or UC8179 lend rig;
  `FREEINK_CHECK_LEND_STATEMENTS=0` never built; the lend and plane tests are dual-buffer only.

**For A3a: all four are on the A3a branch.** `ScratchLend`'s return always said `Unknown` (step 3); the chapter
build's legacy return left `armBuildPageGray`'s lend untracked, so the facade would refuse A3a's word (step 5); the
HAL logged an error for a correct word on a lend that began untracked, and no app env defined the statement check
(steps 2 and 4); the cleanup without a baseline was silent (step 2).

**For A3 to A6.** The four notes listed under A3 and A4: the `onExit` star parse's `Keeps` and `Keeps` from
`preRenderedPage.ready` (both done in A3), the two build lends without a RED seed, and the tracking readers.

**Docs and comments already stale** (fix in A8 or sooner; the audit named lines in master `e27b64576`, recheck them):
`docs/secondary-buffer-management.md`, `docs/grayscale-aa-rendering.md`, `docs/future_work/display-and-refresh.md`,
`docs/future_work/reader-priority-scheme.md`, `docs/contributing/eink-controllers.md`, `GfxRenderer.h`,
`GfxRenderer.cpp`, `ScratchLend.h`, `HalDisplay.h`, `EpubReaderActivity.cpp` (the "whitened" realloc notes), and
`.skills/SKILL.md`'s framebuffer section.

## The display simulator

[tools/display-sim/](../../tools/display-sim/) (its README has the commands, the operations and the models).

**What it is for.** A ghost from a wrong refresh baseline needs a particular board, ping-pong state and order of lends
and gray passes before it shows, and then a camera to see it; #1067 took a field report, three test builds and photos.
The simulator answers the same question on the host in minutes, for every panel our boards reach. It compiles the real
SDK facade and every panel driver, replays the app's display calls through a model of each controller family (its RAM
planes and the glass, from the datasheets and the drivers' byte streams), and after every call checks the glass, the
baseline (I1), the overlay base (I4) and the displayed-frame record (I5). It runs hand cases for L1 to L4 and controls,
the A3a acceptance rows, and 200 random walks of 14 operations per board, and shrinks each failure to the shortest
sequence that still fails.

**How it serves this refactor.**
- Every step has an app variant (`pre-A0`, `A0+A1`, `A2`, `A3a`, `target`), so a step can be checked before it is
  written: give its variant the new calls, run it against the SDK it needs.
- An SDK step is checked by running the matrix against the SDK branch and against the app's pin, and comparing.
- `--replay` turns a shrunk sequence (or a field report reduced to one) into a trace of every refresh as the
  controller saw it.
- It shows what the device runs must confirm: the controller-model assumptions in the table below.

It cannot judge waveform quality, gray levels, temperature or timing. Its operations restate the app's call sites by
hand: when a site changes, its operation has to change with it.

## Verification so far

**The simulator, 2026-12-09** (the pre-refactor tree, app `e27b64576`, SDK `e04f5f6b`, with the review's prototype):

- Master: L1 on every C3 X4 panel (SSD1677 in every ping-pong state, both UltraChip controllers); L2 on every C3 board;
  L3 on the SSD1677; L4 with ping-pong off.
- A0 and A1: no hard violation on any board but L4 on an X4 SSD1677 with ping-pong off or unreadable (14 of 200 walks).
- The prototype of the full design, with the app using the new lend: no hard violation on any board, 0 of 200 walks.
- S3 boards: clean, because every lend is the PSRAM arena. If the arena cannot be allocated, the SSD1677 Piccos and
  the UC8279 X4 Pro and X4 Classic ghost in the per-family smoke runs. The run of 2026-12-11 shows that the SSD1677
  X4 Pro, X4 Classic and Sticky do too (C2 46,623 px on the FAST after).

**The simulator, 2026-12-11** (`tools/display-sim/`, all 26 boards, dual- and single-buffer, over three SDK trees:
`e04f5f6b` before the refactor, `da900055` master's pin with S1 to S3, `d4fac965` the `witchhunt` tip with S4 and S5;
full tables in its README):

- The old tree reproduces the 2026-12-09 record exactly. Master's pin changes nothing the old app's sequences can see.
- A2, the app on master: no hard violation on any board, 0 of 200 walks, on the pin and on the tip.
- A3a: the same, and the one-pass turn after a kept build page (above).
- S4 and S5 alone close L1, L3 and L4: on the tip even the pre-A0 app keeps only L2 (the overlay base, which A1 fixes
  at its site) on the eight C3 boards. A0 and A1 are clean there.
- The arena-failure ghosting on the S3 boards (above) and the facade's own lend in the #1067 shape on the C3 UltraChip
  X4s are clean on the tip. What remains there is F12, `displayWindow` with ping-pong off (no caller).
- The `target` variant (the full design, with A5's lends on Home and the other screens) fails 1 to 2 walks of 200 on
  the X4 SSD1677 and the X3 UC8279: a new open finding, above.

**Device assumptions the verdicts rest on.**

| Assumption | If wrong | Check | State |
|---|---|---|---|
| SSD1677 OTP mode 2 drives only pixels whose RED and BW bits differ | every X4 SSD1677 verdict | lab frame with RED = BW = a page not on the glass, `0x22 = 0xFC`: nothing moves | in part: white over white is not driven (0.89 of a block left, 2026-12-11); black over black partly is (trail 0.01 to 0.23); the simulator keeps the stricter rule |
| ping-pong swaps BW and RED after every mode-2 activation, OTP or custom LUT | the ping-pong-on rows of L4 and A3a, and the trust | PP's camera suite | answered 2026-12-11: swaps, also after `0xCC`; the SDK replay and the simulator model the swap |
| which ping-pong state a given X4 is in | whether L4 is live on it | the boot log line | the owner's X4 and the #1067 reporter's: on in OTP |
| the X3's N2OCP copies NEW to OLD after every refresh, also partial and with a LUT-register refresh | the X3's clean rows | FAST page A, B, A: no residue of B | open |
| an UltraChip X4 at the forced 90 C bank is differential, at 30 C clean | L1 on the UltraChip X4s | lab frame at TSSET `0x5A` | open; needs an UltraChip X4 |
| ping-pong state on the X4 Pro, X4 Classic and Sticky SSD1677 | only the arena-failure case | read `0x2D` byte 6 | open; none at hand |

## Branches and builds

| Branch | Repo | Head | What |
|---|---|---|---|
| `refactor/reader-lends-scratchlend` | app | | A3 |
| `test/x4-pingpong-production` | app | `d9423b574` | the camera suite against S7's trust part, pushed, no PR |
| `test/x4-pingpong-suite` | app and SDK | | PP's camera suite (`tools/camera-lab/x4_pingpong.py`), pushed, no PR |
| `feat/plane-diagnostics` | app | `eff122305` | PP's app side, pushed, no PR |
| `refactor/sda-readable` | SDK | `dd517cb4` | PP's capability gate, pushed, no PR |
| `feat/picco-plane-diagnostics` | SDK | `4e6180ca` | parked: the Picco plane reads |
| `parked/picco-plane-check` | app | `acc4d7b15` | parked: the Picco side of `plane_check.py` |

## Next, in order

1. **A3:** its PR and device checks on the X4 and the X3 (a star parse, a picture page, B's quiet borrow and a
   build-through, each followed by turns; every `endScratchLend` word taken, no display error).
2. **A4 to A6.** The busy indicator, A7's one path no device ran, shows only where the refresh is asynchronous once
   #1114 is in: the EEGO A4 is the board for it.
3. **The rest of S7**: the other drivers state their baseline.
4. **A8.**

PP itself is answered; the diagnostics PRs (`refactor/sda-readable`, `feat/plane-diagnostics`) are optional.

Before every step, run the display simulator: an SDK step against its branch and the app's pin, an app step with
its variant (add one where the step is new). For every app PR that moves the pin, CI builds the supported envs. A3 to
A6 change behaviour only on the C3, but the S3 envs compile the same code. Device checks the simulator cannot replace:
X4 and X3, AA on and off, a chapter crossing with a kept build page, Book Search with an SD font, Home's cover loads.
