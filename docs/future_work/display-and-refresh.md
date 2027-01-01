# Display and refresh

Status: open items, checked against master `4a3deb8a0` on 2026-12-11. The 2026-09 display, framebuffer and
sleep-ghosting audits these items came from were removed in the 2026-10-07 docs cleanup; they are in git history.

Background for every item: [secondary-buffer-management.md](../secondary-buffer-management.md) (what each
framebuffer holds, and where each controller keeps its previous frame).

## Greys on the glass: UC8279d and SSD1677 do not track them

**Open.** After an anti-aliased page, `Uc8279Driver::cleanupGrayscaleBuffers()` and
`Ssd1677Driver::cleanupGrayscaleBuffers()` restore controller RAM to the B/W page and report a clean
sync, while the glass still holds grey at every AA edge. UC8253 had the same gap and it caused the X3
sleep-cover ghost; it now tracks the state as `_grayOnGlass`. UC8179 and UC8279 X4 track it as
`_redriveAfterGray`. SSD1677 tracks it after a factory (absolute) pass only: `displayGray()` sets
`_needsGrayClear`, which promotes the next FAST; the external-LUT (overlay) pass sets nothing outside the Picco.

**Why it matters.** A differential push after an AA page gives those grey pixels the gentle
white-to-white cell. On UC8253 that left the page's text outline on the sleep cover.

**Where.** `Uc8279Driver::displayGrayscaleBase()` (`cleanBaseNeeded`), `Uc8279Driver::displayGray()`,
`Ssd1677Driver::cleanupGrayscaleBuffers()`.

**Ruled out.** SSD1677's sleep cover is safe: its absolute pass is `GrayscaleBase::Combined` (no base
push, the factory waveform drives every pixel), confirmed clean on an X4 on 2026-09-23. UC8279d was
never tested; there is no unit.

**Next.** On a UC8279d X3 (log tag `8279_DRF`), read a few AA pages and sleep onto a grayscale cover.
If the text ghosts, port `_grayOnGlass` (set by the gray waveform, cleared only by a GC push or a
revert, never by a RAM restore) with a host test in `run_uc8279.py`. An alternative for every
UltraChip driver is UC8179's rule: a Half or Full fallback in `displayGrayscaleBase()` is a floor,
never the differential transition.

## Re-landing the reverted framebuffer fixes

**Open.** Five host-buffer defects (D1-D5) were found by code reading on 2026-09-23, fixed on a branch,
flashed, and reverted when they turned out not to cause the X3 sleep ghost. D1 was re-landed (SDK
`4a320d6`: `cleanupGrayscaleWithPreviousBuffer()` accepts only `frameBufferActive`). D2, D3 and D5 are the
items below. D4 is closed as no defect (2026-12-01). It said Quick Resume saves the slot the moon refresh's swap
leaves behind, "the page without the moon (or, with AA off, the page before)". That slot is the frame displayed
before the sleep screen, the current page, and the wake covers the moon's place with its loading icon. On an X3 with
AA off, after three page turns, the wake's first frame showed the current page (5/20) and no moon. The proposed fix,
a sync before the write, would have saved the moon frame, and under D3's trigger the stale page drawn into it
(comment at `saveSleepFrameBuffer()` in `main.cpp`).

**Why it matters.** Each one composites or saves the wrong frame in a specific state. None of them was
the observed symptom, so none has device evidence yet.

**Lesson.** The first fix was chosen from a story, not from a test that separates causes, and it
changed nothing. Re-audit each defect against its own trigger before re-landing it.

**Where the written fixes are.** Nowhere any more. They were unreachable commits: firmware `c17d939ab` (a docs
commit; the fixes were its ancestors `a6276195f` D2, `1989118a6` D5, `195bcd5d4` D3 and `d2ddab827` D4), SDK
`96f031d` (D1) and `08222e1` (D5). None of them exists now, locally, in the SDK or on GitHub (checked 2026-11-09).

**Next.** Rewrite each fix from its description below, after the re-audit.

## D2: the reader's hook cannot repair a plane left in the write buffer (narrowed)

**Open, narrowed.** `EpubReaderActivity::redrawVisibleFrame()` (which replaced `prepareFramebufferForCapture()`)
takes the display's copy first (`restoreDisplayedFrame()`), so the ordinary post-swap state is repaired, and gives up
a pre-render that the copy overwrote. Where the display does not know the frame it draws the page again only if a
pre-render was staged, as before: during a build of the current section the panel shows the build's page or the
Indexing popup, which a page drawn from the section is not. Still open: a plane left behind when a grayscale pass ran
with the secondary away (`cleanupGrayscaleWithPreviousBuffer()` then restores nothing). The hook answers false
there, and the caller draws over the plane. `XtcReaderActivity` does not override the hook: nothing of its own is
staged in the write buffer, and the static the sleep screen uses reads the position from the card, so what it draws is
not the frame on the panel.

**Why it matters.** The Overlay and Quick Resume sleep screens, the frontlight drawer and screenshots
all draw on top of the write buffer.

**Tried.** `restoreCurrentPageToBufferIfStale()`, which also fires when no displayed frame is
available. Reverted with the rest.

**Next.** A gray pass with the secondary away says which plane it left, and the reader's hook draws the page again
then. Needs the state of "Make the display state queryable" below.

## D3: goToSleep() prepares nothing (narrowed)

**Open.** `ActivityManager::goToSleep()` replaces the activity and pumps `loop()` without the
`ActivityManager::ensureWriteBufferShowsPanel()` routine that
`dispatchLightPanelGesture()` runs. `SleepActivity::renderOverlaySleepScreen()` and
`renderLastScreenSleepScreen()` then draw onto whatever the write buffer holds. From an EPUB, the
replace runs `EpubReaderActivity::onExit()`, which calls `restoreCurrentPageToBufferIfPreRendered()`,
so there only the sync half is missing.

The Quick Resume frame file is not affected: it is saved after the moon refresh's swap, so it holds the frame
displayed before the sleep screen, not the moon frame drawn here.

**Narrowed.** With AA on it is correct: every completed or aborted AA pass ends in
`cleanupGrayscaleWithPreviousBuffer()`, which copies the displayed frame into the write buffer (X3,
2026-09-24: Overlay sleep after two quick turns showed the current page). Still possible with AA off,
or for a sleep in the ~0.5 s before the deferred AA pass runs.

**Tried.** `goToSleep()` running the old sync-and-hook pair under a `RenderLock` before the pump. Reverted.

**Next.** Repeat the test with AA off. Re-land only if it shows the previous page. Since #991 a sleep that will resume
into a book first runs `saveWakePage()` (`main.cpp`), which syncs the write buffer from the displayed frame where the
card can be read during a refresh and the secondary holds the frame on screen (read in the code, not run). So run the
test where that does not apply: after a lend came back, under Dark Mode, or with Quick Resume.

## D5: a resident secondary can hold a frame that was never displayed (narrowed)

**Open, narrowed.** `FreeInkDisplay::returnSecondaryBuffer()` and `reallocSecondaryBuffer()` seed the restored
secondary from the write buffer, which may hold a pre-rendered page, a plane or scratch. `hasSecondaryBuffer()` then
reports true, and `syncWriteBufferFromActive()` copies the block without saying whether it is the panel content. The
`_redBaselineAuthoritative` one-shot protects the SSD1677's RED plane, not the host copy.

**What A7 changed.** Every draw over the panel now asks: the popups and the busy indicator in the themes, the light
drawer, the reader's live bars, a toggle notice, a screenshot, the forced refresh and the radio's lend go through the
SDK's `restoreDisplayedFrame()` (S6), directly or through `ActivityManager::ensureWriteBufferShowsPanel()`, which asks
the screen's `redrawVisibleFrame()` first. Where the display does not know the frame they no longer copy such a seed:
they draw over the write buffer as it stands, which is the frame that seeded it unless something was drawn since, and
a debug line names them. The busy indicator is skipped there instead.

**Still open.**
- The screens' own preambles to a borrow still call `syncWriteBufferFromDisplayed()` (Home, the file browser, book
  info, the sleep cover, the font selector, dictionary word select, the Finished Book screen, first-open indexing in
  `ReaderActivity`, and the reader's Indexing popup paths). They sync before they lend, where the secondary still holds
  the frame; A3 to A5 move them onto the tracked lend, whose return keeps the frame known.
- Where an overlay hears "not known" outside the reader, nothing redraws the screen under it. Once every lend's return
  is tracked (A3 to A6) that leaves only a release, a realloc and an inversion before their next push.

**Next.** After A5 and A6, list what can still answer "not known" and decide per caller between a redraw and drawing
over the write buffer.

## Driver conformance test for the no-baseline contract

**Open.** Every driver must treat `cleanupGrayscaleBuffers(bus, nullptr)` as "no baseline: take a clean
sync on the next push". The ones the X3, X4, X4 Pro and T5S3 use do, each in its own way (UC8253 drops
`_redRamSynced`, UC8179 and UC8279 X4 set `_needFullClear`, UC8279d sets `_forceFullSyncNext`, SSD1677
leaves `_inGrayscaleMode` set, LGFX rebuilds its canvas on the next push). The Picco's `Ssd2677Driver`
keeps an old plane of its own (`_old`) and only finishes an owed text page; the Murphy's
`Uc8253MurphyDriver` has the base no-op (it takes `prev` for FAST). Only
`test_pro.cpp::testGrayCleanupBaseline` checks the contract, and only for `Uc8279X4Driver`.

**Why it matters.** A new controller that keeps its synced claim ships ghosting.

**Next.** In the SDK host suite, for each linked driver: run a grayscale pass, call
`cleanupGrayscaleBuffers(nullptr)`, assert that the next refresh is a clean or full sync. For the SE0400 and the
Murphy, first write down what "no baseline" should mean for a driver that keeps its own plane or reads `prev`.

## Make the display state queryable

**Open.** Three states decide what is safe to draw or push:
1. what the write buffer holds: the panel, the next page (`preRenderedPage.ready`), a plane (nothing
   records it), a stale frame (the post-swap default) or scratch;
2. what the secondary holds: the panel, an unproven seed (after a return or realloc), lent
   (`_secondaryLent`, private) or released. `secondaryHoldsFrameOnScreen()` (#805) now tells the panel from
   anything else, and `HalDisplay::keepsPreviousFrame()` tells an S3 PSRAM-block lend, which leaves the display's
   buffer in place, from a lend of the buffer itself. A lent and a released secondary still look the same on a C3;
3. whether the glass carries grey the B/W baseline does not describe: per driver and private
   (`_grayOnGlass`, `_redriveAfterGray`, SSD1677's `_needsGrayClear` after an absolute pass only),
   absent on UC8279d.

**Why it matters.** A consumer about to push a differential after a grey page (sleep cover, Home after the reader,
a T5S3 FAST) cannot ask about state 3. For state 2 the overlays now ask the SDK's `restoreDisplayedFrame()` (A7), so
`ActivityManager::showBusyIndicator()` no longer skips on `hasSecondaryBuffer()`: it skips where the display does not
know the frame, which an S3 PSRAM-block lend leaves known.

**Not a design yet.** States 1 and 2 are host-side and cheap. State 3 decides the refresh mode and
must be answered by each driver, so keep it separate from the other two.

**Next.** Design state 3 when a second consumer needs it. State 1's plane is D2's open part.

## Split PanelSel from the baseline model

**Open.** `FreeInkDisplay::PanelSel` (`X4`, `X3`, `M5`; default `X4`) picks the driver and also stands
for "this controller keeps a host-managed previous frame", which is true of the SSD1677 (and the Murphy's UC8253,
which takes `prev` for FAST) only. Every board that is not an X3 reads as `X4`: X4 and X4 Pro units on UC8179 or
UC8279, the T5S3, the Murphy M3 and the BOOX Picco. The X4's SSD1677 with RAM ping-pong on keeps its own baseline
after a FAST, and it now says so (`FastBaseline::OldPlaneKept`, branch `perf/ssd1677-ping-pong-baseline`,
[docs/design/x4-ram-ping-pong.md](../design/x4-ram-ping-pong.md)); the other drivers do not yet.
- `resolveReleasedMode()` turns FAST into HALF while the secondary is away (unless
  `setSingleBufferFastDiff(true)`), also on drivers that ignore `prev` and keep their own baseline.
- `isRedRamSynced()` reports a RED plane that UC8179, UC8279 X4 and LGFX do not have.
- `syncRedRamFromFrameBuffer()` runs there; harmless only because `seedPreviousFrame()` is a no-op
  outside SSD1677.
- The firmware no longer asks by board name: it asks the facade's own rules,
  `fastRefreshNeedsHostFrame()` (build mode, RED seeds, post-popup HALFs, the X4's build-through in
  `BuildThroughGate`) and `asyncRefreshHoldsFrameBuffer()` (deferred AA). Both are still keyed on `PanelSel`, so
  fixing them here fixes every firmware decision at once. The reader's side of `fastRefreshNeedsHostFrame()` is an
  item of its own in [reader-priority-scheme.md](reader-priority-scheme.md).

The SDK's `displayCommitted()` and `abortPostRefresh()` / `postRefreshAborted()` are still unused: the
reader hand-rolls `aaPreemptedByNavigation()`, and the refresh cadence assumes every submit commits.
Whether the PSRAM boards need to release the secondary at all is settled by #614: no S3 board does
(`HalCapabilities::keepsSecondaryBuffer()`). So the FAST-to-HALF downgrade during a borrow now matters only on C3 X4
units with a UC8179 or UC8279.

**Why it matters.** A downgraded FAST costs a HALF waveform: on an X4, ~1755 ms instead of ~476 ms
(2026-08-19, during a Background-B borrow).

**Next.** SDK: a `PanelDriver` capability for "consumes a host-managed previous frame" (true where the
driver uses `prev`), and answer `fastRefreshNeedsHostFrame()` and `asyncRefreshHoldsFrameBuffer()` from
it instead of `PanelSel`. That changes behaviour on the UC8179/UC8279 X4-family units and the S3 boards
(no needless FAST-to-HALF downgrades, released builds, build-through), so it wants a device check on each.

## LGFX write-buffer copy before displayGrayBuffer()

**Open.** `HalDisplay::displayGrayBuffer()` copies the displayed frame into the write buffer when the
controller is `LgfxEpd`, a board-name check. Since Free-Ink/freeink-sdk#47 `LgfxEpdDriver::displayGray()`
ignores `fb` and darkens its own canvas, so the copy no longer serves the purpose it was written for.

**Why it was kept.** It touches the host write buffer, not the canvas, and whether the plane-restore
step after it depends on it was never settled on the panel. Cost: one buffer copy per two-push AA pass
on the T5S3, which now mostly uses single-push AA.

**Next.** Remove it behind a device test that exercises the two-push overlay path on a T5S3.

## Window-aware updates: a full review (requested)

**Open, requested 2026-11-23.** Before anything calls `displayWindow()`, the whole window-aware update path is to be
reviewed in one pass, every layer and every screen that redraws only part of the panel, rather than one caller at a
time. The three items after this one are its known pieces; this one lists what the review covers.

**Drivers.** Which controllers can refresh a rectangle at all, what each override does with an unaligned or invalid
window (returns, falls back to a full FAST, refreshes the whole panel), and what a window saves against a full FAST
in time and ghosting. The SSD1677 and UC8279 measurements in the next item found next to nothing. `Ssd1677Driver::
displayWindow()` also copies the window and its previous frame into two `std::vector`s sized to the window: under
`-fno-exceptions` a failed allocation aborts, and on the X4 a half-screen window is about 24 KB twice. A window path
has to stream rows from the frame buffer, or take a lent block, before any caller uses it on the X4.

**Facade and HAL.** `FreeInkDisplay::displayWindow()` falls back to a full FAST when the output is inverted (Dark
Mode). It does not swap the buffers and drops its frame-on-screen flag, so the page after a window loses the one-pass
text path (`composesOnePassText()`). No capability query reaches the firmware (next item).

**Renderer.** `GfxRenderer::displayWindow()` maps the rectangle for the orientation but does not snap it to the
controller's byte alignment, whose axis flips with the orientation.

**Callers.** None today. The candidates: the reader's live overlay, `EpubReaderActivity::paintLiveOverlay()`, which
paints the reader bars and the footnote sheet over the frame on the panel and refreshes it whole; the popups and the
busy indicator (`PopupShip::Window`, below); the light drawer (`FrontlightPanelActivity`); the status bar.

**Next.** Measure on every controller first (UC8253 on the X3 and the Murphy, UC8179 and UC8279 on the X4 Pro,
SSD1677 on the X4, SSD2677 on the Picco, the T5S3's panel): a full-width band of 60 rows and half the screen against
a whole-panel FAST, time and ghosting. Then settle the contract in the SDK and the HAL together (capability query,
alignment, fallback, the frame on screen after a window), and route the live overlay and the popups through it only
after that.

## Windowed refresh: capability query, alignment, baseline

**Open.** `PanelDriver::displayWindow()` defaults to a whole-panel FAST. `Ssd1677Driver`, `PaperMonoDriver` and
`Uc8279X4Driver` override it (the last is Free-Ink/freeink-sdk#91). The SSD1677 and PaperMono overrides return
silently on a window whose x or width is not byte-aligned; `Uc8279X4Driver` refreshes the whole panel with FAST then,
and also when its differential baseline is not valid. A caller cannot tell "refreshed the window", "refreshed the
whole panel" and "did nothing" apart, and there is no `supportsWindowedRefresh()`. After a windowed refresh
`frameBufferActive` still holds the old content for that rectangle (no swap), so the next FAST can leave those pixels
as the window left them; the facade does drop its frame-on-screen flag (`secondaryHoldsFrameOnScreen()` false), so
the one-pass mask no longer trusts that frame. `GfxRenderer::displayWindow()` has no caller today, and it does not
snap the rectangle to byte alignment.

**Ruled out.** On the SSD1677 a windowed refresh is not worth having. X4, 2026-09-16: 88 of 480 rows
took 505-511 ms against 527-529 ms for a full-frame FAST, and it ghosted; built, measured, reverted.
Free-Ink/freeink-sdk#91 measured the same on a UC8279 with its own override (32 rows 514 ms, 480 rows 556 ms).

**Next.** Only if a driver turns out to save real time (next item): add `supportsWindowedRefresh()`
(false in the base) and surface it like `supportsAsyncRefresh()`; snap to byte alignment in
`GfxRenderer::displayWindow()`, because the constrained axis flips with orientation; fall back to a
full refresh instead of returning; copy the refreshed rectangle into `frameBufferActive`.

## displayWindow() on UC8253 and UC8179

**Open.** `Uc8253X3Driver` and `Uc8179Driver` already drive the partial-window commands (PTL `0x90`,
PTIN `0x91`, PTOUT `0x92`): UC8253 in its windowed `preconditionGrayscale()`, UC8179 as a whole-panel
PTIN on FAST. Neither overrides `displayWindow()`. Free-Ink/freeink-sdk#220 (open) carries one for the X3,
`Uc8253X3Driver::displayWindow()`: it writes the window's DTM2 sub-rectangle, refreshes, and syncs DTM1 inside the
window, for popups and bottom sheets. #860 took only that PR's idle power-off and its DTM1 skip.

**Why it matters.** A real partial would make popups, the busy indicator, the frontlight drawer and the
status bar cheaper.

**Known constraint.** An earlier X3 (UC8253) experiment, from before the FreeInk SDK: a PTL window
narrower than the full source range speckled about one refresh in ten, with every LUT bank; a
full-width window limited only in gate rows was clean 9/9. In portrait only a logical left or right
edge strip has that shape; a status bar does not.

**Unmeasured.** Whether a row-limited window saves waveform time on these parts at all. The SSD1677
and UC8279 measurements above say it may not.

**Next.** Measure before writing or porting the override: a full-width 60-row window against a whole-panel FAST, on
an X3 (#220's override is the quickest way to one) and on an X4 Pro with UC8179.

## PopupShip::Window

**Open.** `BaseTheme::drawPopup()` and `drawBusyIndicator()` return the box `Rect`, but `PopupShip` has
only `Blocking`, `Async` and `Caller`, so every popup ships a full-frame refresh. The busy indicator is
limited to panels whose FAST takes under `kMaxFastRefreshMs` (1000 ms, in `ActivityManager::showBusyIndicator()`)
for that reason.

**Depends on.** A driver whose windowed refresh saves time (item above).

**Next.** Add `PopupShip::Window`, which ships the returned `Rect` through `GfxRenderer::displayWindow()`.

## Short 1-phase UI waveforms (MicroSlate QuickRefresh)

**Ruled out on X4 Classic UC8179 (2027-01-01).** Tested MicroSlate 3.0.6's `QuickRefresh` recipe
(`Josh-writes/freeink-sdk`, branch `ms-typing`: 1-phase register LUT driving only changing pixels at
`PLL 0x0F`, unchanged pixels resting, panel rails held with a 10 s idle `powerOffBetweenFrames()`) on an
Xteink X4 Classic with a UC8179 panel across `UiListActivity`, `SettingsActivity`, `SettingsSubmenuActivity`,
`FileBrowserActivity`, and `KeyboardEntryActivity`.

Measured `displayBuffer()` (`DISP`) and press-to-quiet `CMD:IDLE` in Settings (identical `DISP` timings in
FileBrowser):

| Mode | `displayBuffer()` | `CMD:IDLE` |
| --- | --- | --- |
| Stock OTP `FAST` | 628–629 ms | 902–903 ms |
| 32 frames (`PLL 0x0F`) | 338–339 ms | 612–613 ms |
| 24 frames (`PLL 0x0F`) | 296–297 ms | 572 ms |
| 16 frames (`PLL 0x0F`) | 255 ms | 522 ms |

`PLL 0x0F` ran at 5.25 ms/frame (~190 Hz) with a ~171 ms full-plane SPI + controller overhead floor.
However, on glass at 24 frames (~126 ms of white drive against `kRestTextUc8179`'s ~320 ms black-to-white
return), every solid-black list selection bar left visible grey residue when selection moved off it.
Thin-glyph typing (MicroSlate's use case) tolerates the shorter white drive better than wide inverted
selection bars; stretching the white phase back toward ~300 ms erases most of the speedup over stock
OTP `FAST` and drops temperature compensation.

**Also evaluated and skipped (same review):** YACP `v2.1 RC2`'s "3-pass Magic Flash" runs the existing OEM
`aa_pre_bw_mid` preconditioning LUT three times in a row (~1.4–1.6 s) on X3 (UC8253) and X4 Pro/Classic
UC8279 variant `0x68` (AA-off light text only). On X3, Witch Reader's `_half_diff` (~0.7–0.8 s, no black
flash) is faster, and repeated unidirectional drives shift X3 VCOM (`HalfSettlePlan.h`, `#1180`).

## X3 and the pre-render heap floor

**Likely resolved: confirm, then delete this item.** On 2026-09-23 Background A (next-page
pre-render) did not run on the X3 (UC8253, AA on, 17 turns). Free heap after each AA pass was
~42.9 KB, and every page logged `PreRender skipped: free=… < floor=45056`. The floor then
(`PRE_RENDER_MIN_FREE_HEAP_BYTES`, 44 KB, since replaced by `PreRenderGate.h`) was derived on 2026-08-02 (commit
`6f097ad77`), when the X3 entered the pass at 53-55 KB free.

On 2026-10-08 it ran (X3, AA on, one session in one book). After each deferred AA pass,
`Reader mem[prerender_begin]` showed 58.5 KB free, the pass ran, and a turn found its page
pre-rendered. What brought the retained baseline back down was not identified.

2026-10-19: the floor is derived from what the passes measure now (`PreRenderGate.h`), and a TrueType set no
longer holds its scratch block while reading (spec 8.3 of the TTF design). With a book's fonts loaded, which had
refused the pass on nearly every turn, the X3 pre-rendered every turn of a test book at 41.8-52.2 KB free. The
2026-11-17 bench behind [the reader's priority scheme](../design/reader-priority-scheme.md) logged `Pre-rendered page`
after the `Deferred AA` on the X3 as well.

**Why it matters.** Without A every turn pays the page render on top of the waveform.

**Ruled out.** Lowering the floor. It is derived from what the pass consumes (~23 KB transient), and
the pass must stay clear of the reserve the sliced section build needs.

**Next.** Watch `Reader mem[prerender_begin]` and `PreRender skipped: free=… < floor=…` (a debug
line in `renderPreRenderPass()`) across a few books and a longer session. The re-arm in
`stepBackgroundSectionBuild()` checks the floor too but logs only through
`HEAP_GATE("preRenderArm", …)`, which is compiled out unless `HEAP_GATE_TRACE=1`; build with it, or a
re-arm the floor refuses goes unseen. If no page skips for the floor, delete this item. If it recurs, find
what grew: bisect from `6f097ad77` on one book, using the `Reader mem[...] ... allocBytes=` line in
`EpubReaderActivity` as the metric.

## Pre-render before the deferred AA pass

**Open.** `EpubReaderActivity::serviceBackgroundWork()` runs the deferred AA pass first. Background A
is armed by `renderContents()`, but on a deferred-AA panel its pass is held back while the AA is owed
(`PreRender deferred: AA owed` in `render()`) and re-requested when the AA has run. The AA's cleanup
(`cleanupGrayscaleWithPreviousBuffer()`) copies the current page back over the write buffer, which
would wipe a pre-rendered next page, and a render requested while AA is owed makes
`aaPreemptedByNavigation()` abort the AA. A quick turn inside the AA window pays a full render. Measured on a T5S3 on
2026-08-17, when it still deferred AA: AA ~605 ms (planes 80 + gray 473 + restore 52), pre-render ~53 ms; 2 of 6
quick turns found a pre-rendered page.

**Status.** The T5S3 now sends AA as a single push in normal reading, so the measured case no longer happens there.
The deferred path (`EpubReaderActivity::usesDeferredAa()`) is the X3's, any panel's that cannot overlap, and since
#811 also the two-pass pages of the Picco's SE0400 and the Murphy's UC8253 (`HalDisplay::keepsDeferredGrayPass()`),
whose drivers can overlap but were checked with the deferred pass only. On the X3, A runs again as of 2026-10-08
(item above). Text Anti-Aliasing's Fast (#648 on the X3, the default since 2.56) sends a text page with its gray in one refresh and
no deferred pass; Two-Pass and image pages are unchanged. The X3 log shows the order on every page: the deferred
AA (planes ~296 + gray ~357 + restore ~50 ms), then the pre-render (~70 ms).

**Next.** Measure how often a quick turn lands inside the AA window, on the X3 and, in two-pass mode, on the Picco and
the Murphy. Reordering needs a C3 heap check and a device test, not an inference from one log.

## Pre-render across a chapter boundary

**Open.** Background A never crosses a section. `EpubReaderActivity::renderPreRenderPass()` skips when
`nextPage >= availablePages`. All six arming sites need a next page in the current section:
`renderContents()`, `renderBufferDisplayPass()`, `keepBuildPageOnScreen()`, `serviceBuildThroughGray()` (#1071) and
the re-arm in `stepBackgroundSectionBuild()` test `currentPage + 1 < pageCount`, and the image lane's re-arm in
`warmPageForImageLane()` (#406) arms only for page `currentPage + 1` of the current spine. None arms while
Background-B builds through page turns (`backgroundBuildThrough_`, #805). So the first page of every chapter renders
fresh, including a chapter-opening illustration.

**Why it matters.** X4, 2026-10-08, turn into a chapter whose first page has a cached image:

| Step | Time |
|---|---|
| Section load | 35 ms |
| Image size probe | 32 ms (removed by #407: `ImageBlock::wouldShowPlaceholder()` checks the cache first) |
| Font prewarm | 36 ms |
| BW render | 68 ms |
| Waveform + inline AA | ~775 ms |

A pre-render would bring the first pixels forward by ~105 ms, from ~146 ms after the press to
~40 ms. That happens once per chapter. On the X4 the turn as a whole finishes at about the same
time: a pre-rendered page runs its AA after the waveform instead of overlapping it. The expensive
part, the decode, is already off the turn, because the image lane warms the next section's first
pages.

**Deferred** 2026-10-08: the gain is small for the change it needs.

**Design, if picked up.**
1. Arm on a section's last page when a next spine exists, at all six sites above.
2. Pre-render (spine + 1, page 0). Use Background-B's `backgroundSection_` when it holds that spine
   complete; otherwise load the section the way the image lane's spill into the next section does.
   Skip the pass unless `buildSection()` would use that cache as it is.
3. Extend the fast path in `pageTurn()`. On the last page, with that pre-render ready, make the same
   crossing `stepPageStateLocked()` makes (`navTarget` to page 0, `currentSpineIndex++`,
   `section.reset()`) and hand the buffer over through `usePreRenderedBuffer`.
4. In the BufferDisplay pass, when there is no section yet, run `buildSection()` first. On a cache
   hit it reads the LUT and draws nothing. Show the buffer only if it hit and resolved page 0.
   Anything else falls back to the normal path, which redraws.

**Risks.**
- Steps 3 and 4 touch the code behind #351 (a render shelved as a PreRender pass) and the
  deferred-AA buffer clobber.
- Step 2 must apply exactly the rules `buildSection()` uses to throw a cache away: 0-page truncated,
  embedded-style fallback, image-header, table-row or CSS degraded. Otherwise an "Indexing" popup
  lands on a page that was shown as pre-rendered. Pull those rules into one predicate that both
  call, as a separate refactor first.

**Next.** Measure on the X3 before deciding. Its turns are waveform-bound, which may change the
trade-off. A runs there again as of 2026-10-08 (see "X3 and the pre-render heap floor").

## Heap-recovery restart: a sleep during the warm pass

**Open.** Since #541 the fragmented-heap restart asks the once-per-boot latch (`heapRecoveryRestartAvailable()`)
before it releases the framebuffers. One refusal is still possible after the release: a power press
during the pre-reboot image warm pass (seconds, the whole chapter) sets `deepSleepInProgress` on the
loop task, and `trySilentRestartToReaderForHeapRecovery()` then refuses with both buffers already
released. The reader goes on with a null frame.

**Next.** Either give both buffers back on that refusal (a `HalDisplay`/`GfxRenderer` realloc), or
let `enterDeepSleep()`'s guard test the display's own buffer, as `GfxRenderer::displayBuffer()` does,
so a sleep requested during the pass reboots into sleep.

## One-pass text AA

**Open.** One-pass text AA shipped on the X4 Pro with UC8179, the Murphy M3, the X3 and the X4 (#646, #648, #650),
and on the BOOX Picco's SE0400. Since #1045 it is the default (**Text Anti-Aliasing**: Fast; Off on a Murphy built
without gray). How each board does it, and what was measured:
[grayscale-aa-rendering.md](../grayscale-aa-rendering.md#one-pass-text-aa-board-by-board). Two-pass pages that come
from the reader's own scheduling (a Background-B borrow, the page a chapter build draws) are in
[reader-priority-scheme.md](reader-priority-scheme.md).

**Next.**
1. The X4 Pro rests since 2026-11-14: Test 11 held black for 500 pages with no ghost and a 150-page read left
   nothing on white. Untried: a long read by eye, and the cold.
2. The same on the Murphy M3 and the X3, by eye first. The Murphy also needs a long read for how it reads.
3. The X4 (SSD1677) by eye, and whether its hold row should rest. The hold row nudges the background 2 frames of VSL
   every page; whether rest looks better is untried, but testable: since #655 `x4lab.py` drives frames through the
   reader's `CMD:LAB` (`SerialTestApiLab.cpp`), and Test 11 ran on the X4.
4. Run `kUc8279X3_Xth4`'s tail fix on a UC8279 X3. It applies directly to `Uc8279X3Luts.h`, which lacks it, but is
   unverified against stock.

**The Picco's clean refresh shows two-pass gray.** Since 2026-11-16 (#801) a HALF page with Text Anti-Aliasing on Fast
gets the overlay's two grays, and the pages after it the rest table's one. Whether that shows is for the eye: the
overlay's level on this panel was not measured. If it does, the choices are one code for all gray (the overlay's light
step), the rest pass back on a clean refresh (0.18-0.19 s a HALF page), or a short gray-from-black table tuned in the
gray lab.

**X4 Pro and X4 Classic panels we have not seen.** Both boards offer Fast on all three controllers since 2026-12-15.
It has been looked at on UC8179 units only. The UC8279 runs upstream's own waveform as a single push (#1145), the
SSD1677 the X4's composed path, whose table is upstream's for the X4 Pro. Next, with a unit of either: a long read by
eye, the first page after a menu and after a sleep, and Test 11 of the camera lab (black held for hundreds of pages).
Upstream's own path for both (`beginGrayscale(Overlay)` and the gray window) stays in the SDK; our firmware never
calls it (SDK `2eab7151`'s message).

**The X4 Pro's waveform does not follow temperature.** The one-pass table is fixed (`kRestTextUc8179` in
`Uc8179Driver.cpp`).

**Smaller items on the X3.**
- A gray pixel that a menu turns black gets only FAST's 2-frame nudge, as no plane says it was gray.
- A forced refresh override arriving after the mask was built shows that page in B/W only.
- A pixel staying black is driven 18 frames every page. Measured clean over 500 pages and the hour after; what the DC
  that adds does to the panel over weeks is not measured. Raised upstream on Free-Ink#184.

## Murphy M3 gray

**Open.** Murphy builds have four-level gray (`-DFREEINK_MURPHY_GRAY`); what was decided and why is in
[grayscale-aa-rendering.md](../grayscale-aa-rendering.md#murphy-m3-gray-and-its-bw-waveforms), the measurements in
[tools/camera-lab/README.md](../../tools/camera-lab/README.md). All of it comes from one panel, at room
temperature.

**Long-term DC.** A fringe pixel does the ordinary cycle, white to black, a net-zero nudge, black to white. Gray that
stays black takes 15 frames toward black that nothing pays back, through the marks
`Uc8253MurphyDriver::writeOldPlane()` adds. Lab Test 11 on this Murphy (#654) measured part of it: black
held for 500 pages under the per-page VSH 15 re-drive fades by 14.5 and, driven white, comes back 8 points lighter
than the white around it; rest and the FAST row leave about 1 point (`tools/camera-lab/README.md`, Test 11). The
one-pass path rests such pixels, so on text pages with Text Anti-Aliasing on Fast this gets smaller, not larger. What
weeks of reading do is still unmeasured.
- Next step: read for some weeks, then compare a clean white and black with the shots kept from the lab.

**Temperature.** The waveforms were measured at room temperature, which was not recorded. The OTP is blank, so the
controller has no temperature ranges to fall back on, and the driver does not read the sensor.
- Next step: record the room temperature with each lab run, and measure the levels again in the cold and the warm;
  per-band tables only if they move.

**Upstream.** The lent block is offered as Free-Ink/freeink-sdk#175, still open, and not in use here: the firmware
still lends its block from `HalDisplay`. The Murphy's one-pass text is Free-Ink #183, open.

## Custom sleep images are never scaled up (CrossPoint #4185, CrossInk e36b25b1)

**Open.** `GfxRenderer::drawBitmap()` only scales down (its `ImageScale` fit is applied only when
`fit.isDownscale()`), so a custom sleep BMP smaller than the screen is drawn at its own size. 2.52 fixed the placement
of one larger on one side (`SleepImagePlacement::place`, centred, only the overflow cut); the upscaling in that
CrossInk fix was not taken. A BMP with one bit per pixel takes another way and is stretched, which is a fault of its own:
[A small black and white BMP is stretched](code-quality-faults/a-small-black-and-white-bmp-is-stretched.md). Both upstreams scale through a cached screen-sized BMP (a converter of about 180 lines, a
C3 flash cost, no section bump). Prefer CrossInk's version if it is ported: a cache key hashed from the whole file (FAT
times do not change on a board without a clock; one full SD read per sleep), an explicit target size, 1-bit sources
kept 1-bit for the B/W refresh, and a direct-draw fallback. crosspoint-reader #4185 (merged), Justin Mitchell
(@itsthisjustin); CrossInk e36b25b1, Julia Nguyen (@uxjulia).

## Sleep pictures above four levels

What shipped (each 4-level panel's own dither table, 16 levels on the X4 Pro and the Picco, the compiled-out
gray-level plan) is in [grayscale-aa-rendering.md](../grayscale-aa-rendering.md#pictures-above-four-levels).

- **X3:** port Free-Ink #220's 16-gray into our UC8253 driver, answer `HalDisplay::grayLevelPlan()` from its masks
  (`freeink::gray16`) and an L* table measured with a reference card, forward the base and passes, and turn on
  `HalDisplay::kMayRunGrayLevelPlan` for it.
- **X4 (SSD1677):** lab tooling first (register records and a HALF lab frame in `Ssd1677Driver`; only
  `Uc8179Driver` takes `setLabRegisters()` today), then the same measurement, then a plan.
- **Cost of a plan:** one read of the cover per pass with the secondary lent, one per plane without; neither is
  measured.
- **Temperature (X4 Pro, Picco):** the 16-level doses have no temperature compensation. On the X4 Pro the same
  firmware read 3 to 5 L* differently two hours later (#869). Next: log the panel's temperature with each run;
  per-band tables if the levels move with it.
- **DC balance (X4 Pro):** pass 1's longest row drives 32 frames toward black against 9 toward white (#869).
- **Fast-turn dissolve (Picco):** not measured under #871's paths. It erases with a fixed dose; the periodic full turn
  resets it.
- **16-level text (Picco):** has no soft level under #871's paths; the pull pass pulls deep levels back instead. The
  firmware does not use 16-level text.
- **Tables for the Bayer mixes (Picco, X4 Pro):** the Picco's `kGray16Places` was read from two photos of a dithered ramp
  in one session at room temperature (2026-12-31; the numbers are in the page linked above). Still to see: the ramp and
  the shaded balls on another day, and at another temperature, and whether a table read then agrees. The X4 Pro and the
  X4 Classic place their grays by the levels' L* alone and have not been photographed; `gray16::canvasToPlaces()` takes a
  table for them too. Put the same white page before every picture, and read the levels inside a picture that uses all of
  them: on the T5S3 a white patch read 99 % on a white page and 77 % on a black one.
- **Tone target, other panels:** only the Picco's 16-level dither aims halfway toward black-point compensation in
  luminance (`kGray16TargetTenths`). The X4 Pro's 16 levels and every 4-level table (#873, which aims at an even L*
  ramp between the panel's own black and white) still lift a dark picture's shadows. That matters most on the Murphy,
  whose glass spans only 7:1. Not looked at on those panels. The Picco's 50 % was judged by one person on two covers.
- **Sleep cover filter on the Picco:** the Adaptive filter together with the new tone target looked best on both
  covers. The filter's default is still None on every board.

## X3 wake refresh: 2.3 s of waveform (for the review of all refresh modes)

**Open, parked for that review (2026-12-01).** The first refresh after every X3 wake is the full sync that
`Uc8253X3Driver::begin()` arms (`_initialFullSyncsRemaining = 1`). Measured on master `d2a5a8fd7`, both resume paths:
panel power-on 128 ms, `_full` 934 ms, `delay(200)`, the `_normal` settle pass 459 ms, the no-op `_fast` settle
433 ms: `displayBuffer mode=HALF took 2302 ms`. The page is on the glass after `_full`; the last two passes change
nothing visible, but they hold the panel, so the first turn waits for them. On a plain reader resume the refresh was
half of the 4.5 s from app start to page; since #991 the wake paints the saved page while the book opens, and the
total has not been measured again for this item.

The refresh-policy design of 2026-12-02
([spec](../superpowers/specs/2026-12-02-refresh-policy-design.md)) treats the wake's refresh as a rebase, never dropped
or demoted, and names dropping the `_normal` pass if a photograph shows it changes nothing.

**Options.**
- YACP wakes from a cover sleep screen with a plain `_half` and no forced sync: "After seamless begin(), UC8253 Half
  drives each pixel to its target independently of the previous plane" (`restorePageFromSleepCover()`,
  `yacp2/lib/hal/HalDisplay.cpp:76-85`, tag `v2.0.0-yacp.877`). About 460 ms instead of 2.3 s. Whether `_half` clears a
  four-level cover or sleep image without residue is untested here.
- On a Quick Resume wake the page is already on the glass, and the full sync visibly flashes it (X3, 2026-12-01).
  YACP loads the saved frame into the controller as the old frame and runs a differential FAST instead.
- Run the no-op `_fast` settle ("the first differential after a full garbles on X3") just before the first FAST that
  needs it, instead of inside the wake refresh.

**Next.** Decide in the refresh-mode review, with photographs of a gray cover replaced by `_half` against the full sync.

## Picco: a gray picture's area reads lighter on the next page

**Open, seen 2026-12-04, by eye only.** On the BOOX Picco, the page drawn after a page with a gray picture shows the
picture's area slightly lighter than the paper around it. The owner saw it four times out of four:
- on master before #1024 (5f177bbf2, SDK afd8c972) and on freeink-sdk #15's test image;
- each with the chapter cache warm and cold.

It came up during #15's device run and does not come from #15.

**How it was shown: serial jumps, not page turns.**
- `CMD:ACT:READER:/test/people.epub@80:1` opened the author photo in *People We Meet on Vacation* (spine 79, page 0 in
  the log), then `@14:1` opened a text page.
- A jump reopens the book, so both pages came up with a HALF refresh followed by the gray pass:
  - the photo page logged `triggerDisplay mode=HALF` and `Deferred AA: ... gray=269ms`;
  - the text page logged `triggerGrayscaleFrame mode=HALF`.
- Settings: Text anti-aliasing on, one-pass text AA on, Image rendering "Display", Refresh after image pages off.
- Not checked: whether an ordinary FAST turn off a picture page shows it too.

**Not caused by the Picco's tone target (#1024).** The master build predates it, and reader pictures on the Picco do
not go through the 16-level canvas: `HalDisplay::kMayLendGray8Canvas` is set only for the T5S3
(`lib/hal/HalDisplay.h:313`).

**A lead, not tested.**
- After a gray pass the driver flags the page's gray pixels (`_grayPending`). The next B/W frame starts each of them
  opposite its target, "so the differential waveform drives each of them". See `Ssd2677Driver::displayStart()`,
  `freeink-sdk/libs/display/FreeInkDisplay/src/driver/Ssd2677Driver.cpp:231-236` at afd8c972.
- So a photo pixel that is white on the next page gets the black-to-white row from gray, while the paper around it
  gets white-to-white.
- HALF runs `lut_picco_se0400_full` (`lut/Ssd2677Luts.h:32`). If that row overshoots white when it starts from gray,
  the area reads lighter.
- The rest pass of one-pass text decides its own drives from gray to white (`restTextDrives()`,
  `driver/RestTextCodes.h:22`). It is the other path to check.

**Next.**
- Photograph the area against the paper, or measure it with the reference card, after the jump above and after a FAST
  turn off the photo page.
- Refresh after image pages is off by default on the Picco (#919) and was off in these runs. It adds a HALF on the turn
  after a picture page (`pendingHalfRefreshAfterImagePage` in `src/activities/reader/EpubReaderActivity.cpp`). The jumps
  already ran a HALF and still showed the area, so the setting is not expected to hide it. Check that on a FAST turn
  with the setting on.
- If the black-to-white row from gray is the cause, try a gentler drive for flagged gray pixels that end white.

## Picture grays in Dark Mode on the other boards

**Open, looked into 2027-01-01.** On the Picco a book's pictures keep their grays in Dark Mode
([grayscale-aa-rendering.md](../grayscale-aa-rendering.md#dark-mode-a-pass-of-the-pictures-alone)). The app side asks the
panel, so another board needs its driver to answer `grayscaleWhileInverted()`, after a look at the panel: the black page
around the picture must not get brighter while the pass runs. With that answer switched on in a copy of the SDK, the
simulator showed the same picture in both polarities on every panel. By board:

- **X4, X4 Pro and X4 Classic with an SSD1677, and the X3:** the FAST after the page leaves most of the picture's gray
  (24,534 of 28,791 px on the X4, 27,713 of 32,266 on the X3; 4,257 and 4,553 in normal polarity), a HALF none. So the
  grays may come only with **Refresh After Image Pages** on.
- **X4, X4 Pro and X4 Classic with a UC8179 or a UC8279, the Murphy M3:** the answer alone. The UC8179 driver of the boards
  with PSRAM took wrong pixels for the page on the glass after a picture's gray; fixed 2027-01-01 (SDK #87).
- **EEGO A4:** the answer alone, but its gray pass drives every pixel again, the black page too. Look closely.
- **LilyGo T5S3:** pictures go out on the 16-level canvas there, which the SDK does not lend while inverted. The kind of
  gray cache is chosen when the book opens, and would have to be chosen again when the polarity changes.
- **The Picco's DEPG panel and the Sticky:** left out on purpose. The SDK names a visible brightness pulse on dark pages for
  the first. It may come from the edges of text, which this pass leaves out. Not looked at.

## For the next SDK resync

Two open Free-Ink PRs would break this firmware silently if they land as they are. Both were still open at the
2026-11-27 resync, which brought neither: the reTerminal E1001 came in through another commit (5a38a50), without
#80's `PanelDriver` change. The 2026-12-05 resync (#1027, upstream `fe8d01fd`) brought neither as well, and both were
still open on 2026-12-11.

A third case of the same kind came in with that resync: `Ssd1677Config::initialHalfRefresh` sits before
`readerFastLut`, `textAaLut` and the Picco flags. No positional initialiser reaches that far today (the Metalio's,
the longest, stops at `fastLut`), and the later fields are set by name. A new positional one must count past it.

The two PRs:

- **Free-Ink #196** (Murphy M4) inserts `windowRefreshUsesHalfTemp` mid-way into `Ssd1677Config`
  (`Ssd1677Driver.h`): a positional initialiser of ours that the PR does not edit would shift by one field without an
  error. It also adds `RtcType::Rx8010`, which our pin already has (Free-Ink #179).
- **Free-Ink #80** (UC8179/GDEY075T7, reTerminal E1001) makes `PanelDriver::supportsGrayscale()` default to false and
  gates every gray entry point on it, and `displayGray()`'s default loses its black-and-white fallback.

Check both against our board configs and drivers when a resync brings them.

What every merge of upstream's display code must carry, from the review of its commits
([spec](../superpowers/specs/2026-12-03-display-datasheet-review-upstream-commits.md)) and the 2026-12-05 merge (SDK
`2eab7151`, whose message lists each conflict and the call made):

- Upstream `c27da30d` is a "diagnostic rollback" of our X3 driver. `witchhunt` overrides it in `Uc8253X3Driver.cpp`;
  keep the overrides.
- `Uc8179Driver` stayed ours: upstream reworked its charge-map text path, which `witchhunt` replaced with
  `RestTextAa`. Upstream's deferred DTM1 restore (`c0d0c5d5`) is not taken; the datasheet plan's Task 6 ports the idea
  ([panel-controllers.md](panel-controllers.md)). Its rework of December 2026 is under
  [X4 Classic](newer-boards.md#x4-classic-with-the-next-sdk-resync).
- Upstream's text-AA changes for the SSD1677 and the UC8279 (`e06a010f`, `52287edb`, `ffbb9a24`, `5cc4da3c`) are
  merged and unreached: they run only from `beginGrayscale(Overlay)` and the gray window. The review rated `ffbb9a24`
  (gray held across page turns; the first FAST after a text page made a HALF) as not to adopt, so read it again before
  anything opens that session.

## X3 mottling: what #1373 leaves open (#1180)

Planned for: 2.61. After many refreshes in a short time, speckle and a faint trace of old text can appear in the white
areas of an X3. Since #1373 the reader refreshes the screen once more when it has been awake and idle for 15 minutes.
All numbers are from one reader, the owner's X3, on 2026-12-26, one run a case unless said otherwise.

- **The first 15 minutes.** The speckle comes a few minutes after about 60 to 90 refreshes in 9 minutes and stays until
  the extra refresh. A full sync right after the load did not last: mottled again after 5 to 7 minutes, in three rounds.
  One after 12 minutes of rest or more did, watched for 10 to 15 minutes in four rounds. A plain white sleep screen
  drawn right after the same load stayed clean for 11 minutes. A guess that nobody has tested: asleep, the panel loses
  its power right after the sync, awake it keeps it for 120 seconds. Next step: the same load, a full sync, the panel
  powered off at once with the reader awake on Home, and a look after 7 and 12 minutes. If it stays clean, that could
  replace the wait. This is the first step for 2.61.
- **A restart forgets the use before it** (R412). `PanelRest` (`src/PanelRest.h`, the static at `src/main.cpp:649`)
  counts the refreshes in RAM, from the boot. The X3 restarts by itself (`silentRestart()` and its variants) when it
  leaves File Transfer over USB or a screen that used Wi-Fi: KOReader Sync, Weather, the font download, the time sync.
  After that the extra refresh does not come unless 30 more refreshes follow. Found by reading, not tried on a reader.
  Next step: keep the count over such a restart in `RTC_NOINIT` memory, as `silentRebootTarget` in `main.cpp` is. The
  rest is counted from the restart then, because `millis()` starts again. Then on an X3 the load, one such restart, 15
  minutes of rest and a look at the glass.
- **A short sleep forgets it too** (R412). Waking starts the count at 0 like a restart, so no refresh at rest follows,
  although the panel has not rested. Next step, in the same change: keep the count over sleep, and drop it when the
  sleep lasted 15 minutes or longer; the X3 has a clock chip. On battery an X3 wakes as from a power-on, where
  `RTC_NOINIT` memory is lost, so the count would have to go onto the card with the state that `enterDeepSleep()` saves
  anyway (`APP_STATE.saveToFile()`, `src/main.cpp:1267`). Found by reading: in the one run on 2026-12-29, below, 4
  minutes of sleep were enough and no refresh at rest was missed. Do the test in the first point before this.
- **More full syncs when it goes to sleep are not worth it.** Every sleep screen of the X3 asks for one already
  (`requestPanelSync()` in `SleepActivity.cpp`; only the moon over a page in Dark Mode goes out as a fast refresh), and
  the first refresh after waking is one (`Uc8253X3Driver.cpp:200` in the SDK). On 2026-12-23 a Screen Repair right after
  the load, 15 full syncs, brought the panel's voltage reading back by 1 of 7 steps; 25 minutes of rest brought back all.
- **Seen again** by the owner on 2026-12-29: mottling on Home during a test run, although 41 full syncs had run in the
  20 minutes before. It fits the first point: a full sync during heavy use does not last.
- **Awake it grew, the sleep picture was clean** (the owner, 2026-12-29). Later that day the reader stood on Home for 8
  minutes after its last restart, with no test running, and the mottling got stronger. Put to sleep by hand, it showed
  a sleep picture without residue at the first look. That is the second clean sleep picture right after a load. Woken
  on battery after about 4 minutes, it was clean at the first look and still clean 10 minutes later, awake on Home. So
  after the same heavy use a restart with its full sync did not last, but a short sleep and the full sync at waking
  did: one run, judged by eye. It fits the guess in the first point, that the panel has to lose its power; that is
  still untested.
- **Whether it helps the reporter** is not known. With Time to Sleep at its default of 10 minutes the extra refresh
  never comes. Next step: ask in #1180, with Time to Sleep above 15 minutes.
- **The two limits**, 30 refreshes and 15 minutes, are chosen and not measured. Nobody has looked at a book's page after
  its extra refresh. Next step: an hour of ordinary reading, then a look at the page before and after it.

## Refresh Screen shows nothing while a chapter is laid out

Planned for: 2.61. On every board, Refresh Screen in an EPUB draws nothing until the chapter is laid out; in a test
chapter of 542 pages that took about 18 seconds (X3, 2026-12-26). The refresh comes when the layout ends.

- Next step: let the pass that draws a page during a build take the forced refresh.

## The picture viewer spends its full refresh on "Loading"

Planned for: 2.61. In the picture viewer the full refresh asked for by Refresh Screen goes to the "Loading" frame, and
the picture after it gets a plain one. Found by reading the code.

- Where: `BmpViewerActivity::drawBmpImage()` and `drawDecodedImage()`, which draw the popup first.
- Next step: ask for the full refresh again before the picture is drawn.

## Four screens ask for the lent framebuffer before they take the lock

Planned for: 2.61. Home, the Library, the dictionary's word selection and the first open of a book borrow the second
framebuffer for covers, titles, a lookup or the index. They ask `hasSecondaryBuffer()` first and take the `RenderLock`
after it. If the render task has the block lent for the frame it is drawing just then, the answer is no, and the
screen does that piece of work on the heap, where an X3 may have no block of the size.

- Where: the `hasSecondaryBuffer()` before the `RenderLock` in `HomeActivity.cpp`, `DictionaryWordSelectActivity.cpp`
  and `ReaderActivity.cpp` (`lentForIndexing`), and in `FileBrowserActivity::lendForBackgroundWork()`.
- How sure: found by reading (R213 of the 2.60 review). No fault has been seen from it, and how often the two meet was
  not measured.
- Cure: ask under the lock, as `RenderLock` is held for the borrow anyway. A few lines in each place, no format change.
  #1391 did the same in the search for the next book.
- Next step: change the four in one pull request, and look for further callers of `hasSecondaryBuffer()` that ask outside
  the lock.
