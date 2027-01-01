# Grayscale Anti-Aliasing Rendering

How the reader renders anti-aliased text on the e-ink panels: the two-plane model, the current
algorithm and the paths the reader chooses between, and the two earlier approaches it replaced.
Where each controller keeps its previous frame, and what a grayscale pass leaves behind on each, is in
[secondary-buffer-management.md](secondary-buffer-management.md).

---

## Background: two planes, four levels

The X3, X4 and X4 Pro controllers (UC8253 or UC8279d on the X3; SSD1677, UC8179 or UC8279 on the X4
and X4 Pro) hold two independent 1-bit planes:

| Plane | SSD1677 | UltraChip (UC8253, UC8279, UC8179) |
|-------|---------|-------------------------------------|
| LSB | BW RAM (`0x24`) | DTM1 (`0x10`) |
| MSB | RED RAM (`0x26`) | DTM2 (`0x13`) |

A grayscale waveform reads both planes at once and maps each pixel's two bits to a level. The
firmware writes two encodings (see `GfxRenderer::setAbsoluteGrayPlanes()` for the bit patterns):

- **Overlay** (reader text AA): a plane bit is set only for a grey pixel, and the B/W base supplies
  black and white. (LSB, MSB) = 11 dark grey, 01 light grey, 00 "leave the pixel as the base drew it".
- **Absolute** (images and the sleep cover, where `supportsAbsoluteGrayPlanes()`): the planes carry
  every pixel. (LSB, MSB) = 00 black, 10 dark grey, 01 light grey, 11 white.

Each driver translates these into its controller's own selector pattern (the SSD1677 complements
absolute planes for its factory LUT; UC8179 combines them with its snapshot of the base).

The T5S3 is different. Its panel has no controller: the ESP32-S3 drives it itself, through SQUID.
`SquidDriver` copies the planes into buffers of its own and writes page and greys into one 4-bpp
frame, and in normal reading the planes are captured during the B/W render and go out with the
page as one waveform (see "Which path the reader takes"). The comparison build `lilygo_t5s3_lgfx`
does the same through LovyanGFX's `Panel_EPD`.

Each plane is one framebuffer: 48,000 B on the X4 and X4 Pro (800×480 ÷ 8), 52,272 B on the X3
(792×528 ÷ 8). For a B/W page turn the same two planes hold "new frame" and "previous frame", so after
a grayscale pass they have to be put back to the B/W page before the next differential refresh, or the
diff runs against plane data and ghosts. That is the cleanup step below.

The X3 and X4 run on an ESP32-C3 with no PSRAM. Both framebuffers are resident, and any grayscale
scheme has to fit in the heap that is left, shared with the EPUB parser, the font cache, the image
decoders and the task stacks.

---

## Current approach: reuse the B/W framebuffer as plane scratch

### Why it works

`copyGrayscaleLsbBuffers()` and `copyGrayscaleMsbBuffers()` stream whatever full-size buffer they are
given. Once the B/W page has been pushed with `displayBuffer()`, the swap has left that page in
`frameBufferActive`, and the write buffer is not needed until the next render. So the write buffer can
serve as the render target for each plane in turn, with each plane streamed to the controller as soon
as it is rendered. No extra allocation.

### How it works

`GfxRenderer::renderGrayscalePlanesSequential(renderFn, shouldAbort)`:

```
1. clearScreen(0x00)                  the write buffer becomes plane scratch
2. setRenderMode(GRAYSCALE_LSB); renderFn(GRAYSCALE_LSB)
3. shouldAbort()? -> abandonGrayscalePass()
4. copyGrayscaleLsbBuffers()          stream the plane to the controller
5. clearScreen(0x00); setRenderMode(GRAYSCALE_MSB); renderFn(GRAYSCALE_MSB)
6. shouldAbort()? -> abandonGrayscalePass()
7. copyGrayscaleMsbBuffers()
8. setRenderMode(BW); displayGrayBuffer()        the gray waveform
9. cleanupGrayscaleWithPreviousBuffer()
```

Step 9 hands the driver `frameBufferActive`, the full B/W page (images included) that the last
`displayBuffer()` swapped there, as its baseline for the next fast refresh, and copies it back into the
write buffer. Each driver restores its own state from it (the per-controller table is in
[secondary-buffer-management.md](secondary-buffer-management.md)). With the secondary away (lent or
released) it hands the driver `nullptr` instead: the driver drops its synced claim and takes a clean
sync on its next push, and the write buffer keeps the last plane. The write buffer is never accepted
as a baseline, because by step 9 it holds a plane (SDK `4a320d6`). The reader only runs AA with the
secondary resident, so that branch is a safety net.

`abandonGrayscalePass()` runs the same cleanup without the gray flush, so an aborted pass leaves the
B/W page on screen and the baseline intact.

`renderGrayscalePlanesInterleaved()` is the same sequence entered while an async B/W refresh is still
running (`triggerDisplayAsync()`): the LSB plane renders during the waveform, and
`finishDisplayAsync()` waits out the rest before the first plane write.

```
ESP32 RAM during the pass:
  B/W framebuffer  [48-52 KB]  render scratch for both planes
  Extra:            0 KB
```

### Which path the reader takes

All three need text anti-aliasing on and a resident, non-degraded secondary
(`EpubReaderActivity::renderContents()` checks `hasSecondaryBuffer()`).

| Path | Where | What happens |
|---|---|---|
| Single push | `supportsGrayFrame()`: the T5S3, and the X4 Pro, the X4 Classic, the Murphy, the Picco and the EEGO A4 on text pages with Text Anti-Aliasing on Fast | `beginGrayCapture()` makes the B/W render write both planes as it goes; page and greys go out as one waveform (`triggerGrayscaleFrame()`). |
| Inline | `!usesDeferredAa()`: an async-capable panel that is not an X3 and does not keep its deferred pass (X4, X4 Pro, X4 Classic, SSD1677 Picco, Sticky) | B/W page via `triggerDisplayAsync()`, then `renderGrayscalePlanesInterleaved()`. While the reader is flipping it waits after the B/W waveform before committing, and a press in that time cancels it, so a reader flipping through pages is not held by a pass they will never see (`AaSettle.h`). Flipping: the page was reached by a page turn less than `BG_BUILD_BORROW_QUIET_MS` (1.5 s) after the turn before it. The wait is the shorter of 400 ms and the time the pass before ran past its last abort point (its gray refresh and the restore: 0.42 s on the X4 Pro, 0.16 s on the X4). A page the reader stays on (a book open, a jump, a chapter's first page at a reading pace, a redraw) gets its gray with no wait. A turn parked on the render lock counts as a press (`pageTurnWaitingForLock_`): by then it has been drained and released, and nothing else shows it. Skipped when a page turn is already on its way. |
| Deferred | the X3, any panel that cannot overlap, and the panels named in `HalDisplay::keepsDeferredGrayPass()` (the Picco's SE0400, the Murphy's UC8253 and the EEGO A4's UC8279C, whose drivers can overlap and which were checked with this pass only). In Dark Mode, whatever the panel. On an inline panel too: the page a chapter build drew, and the first page after Dark Mode, while the polarity change is owed to the panel | The B/W page is shown; `runDeferredGrayscalePass()` runs `renderGrayscalePlanesSequential()` from idle time, and a page turn aborts it. |

### Dark Mode: a pass of the pictures alone

Dark Mode inverts each B/W frame on its way out and leaves the gray planes as they are (`HalDisplay::setInverted()`). A
picture is drawn inverted into the frame, in the B/W pass only (`GfxRenderer::keepsImagePolarity()`), so the glass holds
the same picture as in normal polarity and the same planes give it the same grays. Text is another matter: the pass
lightens what the page drew black (`lut_picco_se0400_gray`), and a glyph's edge on a black page is white before it comes.

So where the driver allows its overlay over an inverted page (`grayscaleWhileInverted()` in the SDK, asked through
`graysPicturesWhileInverted()`), a page with pictures gets a pass that draws the pictures and no text. Every pixel of the
page around them is in neither plane and rests. Everywhere else Dark Mode draws the pictures as **Images**: Black & White
does. What a page's pass draws is one decision, `PageGrayPass::covers()`, and every site of the reader asks it
(`EpubReaderActivity::grayPassFor()`):

| | Text Anti-Aliasing on | off |
|---|---|---|
| normal polarity | text and pictures | no pass |
| Dark Mode, `graysPicturesWhileInverted()` (the Picco's SE0400, YRD and OPM panels) | pictures alone; a page of text has no pass | no pass |
| Dark Mode, `invertsGrayFrame()` (the T5S3) | text alone, in the single push | no pass |
| Dark Mode, any other panel | no pass | no pass |

- No panel refreshes asynchronously while inverted (`HalDisplay::supportsAsyncRefresh()`), so the pass is the deferred
  one, or the replay of a pre-rendered page.
- The deferred pass keeps what was decided when its page was drawn (`PendingGrayscale::covers`): a switch of Dark Mode can
  fall between the two.
- The pass replays no picture in a table's cell, in either polarity. In Dark Mode a page whose pictures are all in tables
  gets none.
- The reader leaves the next screen a HALF when a picture's gray is on the glass, as it does after any anti-aliased page
  in normal polarity (`PageGrayPass::exitOwesHalf()`). Quick Resume drops it: its page stays, and the moon goes on FAST.
- The simulator's case `dark-picture` (`tools/display-sim/`) shows the same picture in both polarities and an untouched
  page around it. It does not model tones or flashing.

The idea is CrossInk's (`21362974`, Julia Nguyen), which does it on the X4 Pro with absolute planes of the whole page. The
other boards: [display-and-refresh.md](future_work/display-and-refresh.md#picture-grays-in-dark-mode-on-the-other-boards).

### One-pass text (X4 Pro, X4 Classic, Murphy M3, BOOX Picco, EEGO A4, X3, X4)

Text Anti-Aliasing's Fast puts this panel on the single push for text pages. Each pixel gets
one of four waveforms in one refresh: rest, to white, to black, or one gray. A pixel the glass already
shows at its target rests, so text that stays put is not driven again; the others are driven to the
page. On UC8179 X4 Pro/X4 Classic, Murphy M3 and Picco SE0400 the rule is one SDK helper,
`RestTextCodes.h`, with each driver mapping the four drives onto its own controller's planes (288 KB of
PSRAM on UC8179 X4 Pro/X4 Classic; three 12.5 KB planes on Murphy M3, where gray takes the gray drive on
every page as tuned). UC8279 X4 Pro/X4 Classic instead uses `X4ProTextAa` (576 KB PSRAM charge map with
`kX4ProTextUc8279` / `kX4ProTextUc8279Zhx`), and EEGO A4 uses `writeGray3Page()` with stock V1.0.3 Gray3
codes and async `displayGrayFrameStart()`. The point is that nothing visibly changes once the page is up.
It is no faster: the finished page lands about when today's B/W page does.

`display.supportsOnePassText()` offers Fast beside Two-Pass (`TextAntiAliasingOption.h`; elsewhere the row is Off and
On, and On stores Fast), and the reader takes it only where it answers yes
(`EpubReaderActivity::getEffectiveFastTextAntiAliasing()`). `ReaderUtils::OnePassTextScope` holds the mode for
one page's render, pre-render or display, because while it is on `copyGrayscale*Buffers()` stage planes
instead of uploading them. Everything outside those three calls, a menu, a sleep image, the BMP viewer,
the MD and XTC readers, finds it off and runs as before. A page with images stays off too: the
capture rides the glyph blit and records no image greys.

The X3 and the X4 have no memory for either, so the planes are composed in the two frame buffers
(`renderer.composesOnePassText()`). An X4 Pro or X4 Classic with an SSD1677 takes the X4's path. `beginOnePassMask()` turns the buffer holding the frame on screen into
the old plane, white where a pixel was white and stays white, and points the renderer at it; the page's
gray is drawn into it, and `displayOnePassFrame()` sends both in one refresh. When the frame on screen is
not known, after a Background-B borrow say, `beginOnePassMask()` returns null and that page takes the two
passes. Each board's waveform and what was measured are under
[One-pass text AA, board by board](#one-pass-text-aa-board-by-board).

### Absolute planes: images and the sleep cover

`GfxRenderer::beginAbsoluteGrayPass()` opens an absolute pass on panels that support one (the sleep
cover in `SleepActivity`, and `BmpViewerActivity`). It consumes a pending refresh override as the base
mode, the SDK pushes the B/W base, and the planes then go out in the absolute encoding. On the UC8279d
this selects the long XTH4 waveform (the vertical-banding fix ported from crosspoint-reader PR #3469);
on the UC8253 the planes go out under the `gc` bank with both endpoints idle, after a real base push;
on the SSD1677 the factory waveform draws base and greys in one pass (`GrayscaleBase::Combined`). The
T5S3 has no absolute mode: its sleep cover paints 8-bit grey into the borrowed panel canvas
(`borrowGray8Canvas()`, `displayGray8Canvas()`). So do the X4 Pro with UC8179 and the Picco's SE0400, at 16
levels: see [Pictures above four levels](#pictures-above-four-levels).

### Greys left on the glass

The cleanup puts controller RAM back to the B/W page, but the glass still holds grey at every AA edge.
A later differential push that trusts the RAM gives those pixels only a gentle white-to-white drive.
`Uc8253X3Driver` therefore tracks `_grayOnGlass` (set by every gray waveform, cleared only by a
waveform that drives every pixel) and takes a clean base for the next grayscale pass while it is set;
UC8179 and UC8279 X4 use `_redriveAfterGray`. UC8279d and SSD1677 do not track it (open, see
[future_work/display-and-refresh.md](future_work/display-and-refresh.md)).

An absolute pass (the sleep cover, the BMP viewer) on `Uc8253X3Driver` scrubs the glass to white before its base
whatever the glass holds, B/W screens included: from Home, the differential base left Home's blacks visible through
the cover's light grays (X3, 2026-12-06). It costs one `_half` (~460 ms). The reader's overlay base keeps the plain
differential.

### Timing (X3 UC8253, device log 2026-09-23)

| Refresh | Duration |
|---|---|
| Page turn (`X3_DRF_fast`) | ~408 ms (retuned from ~382 ms in #1136: 20 frames B→W, WW all ground) |
| AA gray waveform (`X3_DRF`) | ~228 ms |
| Periodic scrub (`X3_DRF_half`) | ~460 ms; 128 ms more since 2026-12-13 (`_half_diff`) |

### Invariant that makes this safe

The write buffer holds plane data from step 1 to step 9. That is safe because:

- the B/W page is already on the panel and in `frameBufferActive` before the pass begins, and
- step 9 restores the driver's baseline and the write buffer from `frameBufferActive`, not from the
  write buffer, so images and all other B/W content come back too.

> **Note for maintainers:** this depends on `frameBufferActive` holding the B/W page that was pushed
> just before the pass. If another swapping refresh happens between the B/W push and the pass,
> `frameBufferActive` no longer holds the right frame and the next FAST differential ghosts.

Planes are sent row-reversed by `EpdBus::sendPlaneFlipped()` while streaming; the framebuffer itself
is never flipped in place.

### Trade-offs

- Zero extra allocation, so no fragmentation and no AA suspension under memory pressure; and also no
  "suspend and recover" safety valve.
- Two render passes (one per plane) on the staged paths; the single-push path walks the page once.
- The write buffer is not valid B/W content during the pass. Anything that reads it in that window
  (a screenshot, an overlay) sees a plane.

---

## One-pass text AA, board by board

How each board composes a one-pass page, its waveform, and what was measured. The unified setting is **Text
Anti-Aliasing** (`Off` / `Fast` / `Two-Pass`), which defaults to **`Fast`** (one-pass ON by default since 2.56,
except non-gray Murphy builds which default to `Off`; `CrossPointSettings.h`): #646 for the X4 Pro with UC8179 and the
Murphy M3, #648 for the X3, #650 for the X4. Open work is in
[future_work/display-and-refresh.md](future_work/display-and-refresh.md), "One-pass text AA".

**Why it is an option.** Text passes by eye and, more to the point, the screen no longer flickers slightly when the AA
pass finishes. It is not faster.

**Source.** Free-Ink/freeink-sdk branch `fix-display-updates`, tip `d73c852`, and crosspoint-reader branch
`fix-display-updates` at `8739c86f6` ("Direct AA"), which pins that same SDK tip. Only the slice for the X4 Pro's
controller came over: a full merge conflicts widely with `witchhunt`, and most of the branch's churn is Picco work.

### X4 Pro with UC8179: a pixel at its target rests

Since 2026-11-14 the X4 Pro composes like the Murphy and the Picco. `RestTextAa` (SDK `RestTextAa.h`) codes each
pixel from what the glass holds to the page with the shared rule (`RestTextCodes.h`), and one 18-frame table drives
all four codes (`kRestTextUc8179` in `Uc8179Driver.cpp`):

| Code | Drive |
|---|---|
| Rest | none |
| To white | white 16 frames |
| Gray | white 8, black 4, idle 4, white 2 |
| To black | black 12 frames |

- **Memory:** six planes, 288 KB of PSRAM (the page, two staging planes, its gray, the glass in B/W and its gray),
  allocated at the first one-pass page. S3 only.
- **What the glass holds:** after a clean refresh it is the page in B/W, so only the gray moves. After any other B/W
  frame, a menu say, it is not known, and every pixel of the next page is driven to its target once.
- `FREEINK_UC8179_TEXT_REST=0` builds the charge-map pass described below.

**Measured on one X4 Pro, gray lab (2026-11-14, `tools/camera-lab/x4prolab.py`).** Reader runs: 150 pages each,
key to finished frame over serial, one-pass on, a HALF every 30 pages. Levels: % of white from the webcam, 0 = black.

| | Charge map (until 2026-11-14) | Rest |
|---|---|---|
| Page turn, median / p90 | 1,390 / 1,459 ms | 1,262 / 1,333 ms |
| Gray, from white / from black | 31 % / 0 % | 65 % / 63 % |
| PSRAM | 576 KB | 288 KB |
| Waveform | 23 frames | 18 frames |

- **Gray:** the charge-map gray (white 4, black 3) depends on the start: 31 % from white, black from black. The rest
  gray drives white first and lands 2 points apart from either start.
- **Ghosting (Test 11):** bands held black for 50, 200 and 500 pages, then turned white, came back within 2.1 points
  of a band held for one page, for rest as for re-drive. Black held at rest did not fade within 8.5 minutes.
- **After reading:** 150 pages left no structure on a white frame that the camera resolves.

#### Before: the charge map (until 2026-11-14)

Without one-pass a page takes a B/W refresh and then an AA overlay refresh. The first one-pass port composed both into
one refresh, where each pixel gets one of four waveforms: black, gray, hold, white. Hold is a one-frame nudge for a pixel that stays white,
which covers about 80% of the panel on a text page. A charge map (one byte per pixel) tracks each pixel's net drive, and
releases a held pixel into a real white drive once it has drifted too far.

- **Memory:** `X4ProTextAa` needs 576 KB of PSRAM (`SIZE*12`), so it is S3 only.
- **Tones:** all overlay grays collapse to one gray, so a page has three tones instead of four.
- **Waveforms:** fixed external LUTs for SSD1677, UC8179 and UC8279. The branch cites stock firmware 26110201 for them.
- **Who enables it:** upstream's firmware, through `ReaderRefreshScope`. Ours switches it per page with
  `setOnePassText()` (`ReaderUtils::OnePassTextScope`).

**Measured on an X4 Pro with UC8179.** Test port on our pin, one image with a runtime toggle, same book and start page.
Literata 14, AA on, refresh every 30 pages. 74 one-pass pages: no panic, no compose failure, no stuck BUSY.

| | Today | One-pass |
|---|---|---|
| Key press to finished AA page, 3 s cadence (median) | 1620 ms | 1140 ms |
| Panel waveform per page | 667 + 296 ms | 641 ms |
| 1.2 s cadence: AA passes aborted | 5 of 15 | 0 |
| About 1 s per press: AA passes aborted | 17 of 20 | 0 |
| About 1 s per press: ms per page | 1016 | 1131 |

- **Where the time goes:** today's B/W page lands at about 1060 ms and the AA pass finishes it at 1620 ms. One-pass lands
  the finished page at 1140 ms. So a page turn reaches the panel no sooner. What goes away is the AA step after it.
- **Blocking cost per page (medians):** compose 49, upload 117, waveform 641, finish 95, reseed 115, total 1018 ms.
- **Pixels per page, of 384k:** hold about 308k, white-driven about 36k, black about 27k, gray about 13k.
- **Charge releases:** 1.7-2.6k pixels per page, 5-7% of white drives.
- **After a HALF:** 2632 ms and about 343k pixels driven white, because any B/W frame wipes the history. By code
  reading, a menu open and close has the same effect on the next page.
- **Memory during the run:** PSRAM free about 7.37 MB, internal free 183 KB (minimum 166 KB).

**By eye, 2026-11-07, on this X4 Pro:** text looks okay, with no artifacts or ghosting, and it does not feel a lot
faster, which fits the numbers above. Upstream issue #4344 reports text on a UC8279 unit as a large improvement.

### Murphy M3: one gray, and a pixel at its target rests

**Why one gray.** Before one-pass the gray landed about 330 ms after the page. Four levels cannot be one refresh
without a flash: a page turn needs rest, to white, to black, light and dark, and a refresh has four LUT slots. Merging
rest with to white would drive the whole background one way on every page. Three levels fit: rest, to white, to black,
and one gray that nets to zero and takes about as long as FAST (proposed as VSL 4, VSH 8, VSL 4, 16 frames). Text
darkness Lighter shows roughly how one gray looks.

Its own waveform, not the X4 Pro's: `MURPHY_LUT_2x_TEXT` in `Uc8253MurphyLuts.h`, chosen by
`Uc8253MurphyDriver::displayGrayFrame()` from the page and the record it keeps of the glass. No charge map: a pixel
that already shows its target rests, which adds no drive, so a page needs only the planes the driver already had plus
three of 12.5 KB. The rule is the shared `RestTextCodes.h` with `grayRests = false`: unlike the X4 Pro and the Picco,
gray that stays gray takes the gray drive again on every page.

| Slot | Waveform | Why |
|---|---|---|
| Rests | rest, 20 frames | The pixel already shows its target, white or black. Less drive than FAST, whose `KK` adds a frame of VSH |
| To white | VSL 20 | FAST's `R22` |
| Gray | VSL 5, VSH 8, VSL 3 | VSH 8 takes any start to black, 1% from white; VSL 3 then lands about 48%, between the nudge's 35% and 58% |
| To black | VSH 15 | FAST's `R23` |

**Measured, `tools/camera-lab` Test 9 (2026-11-07), one panel, room temperature:**
- Gray lands within the panel's own spread from white or gray. That spread is about 6 points from top to bottom, with
  every band starting white.
- A pixel that was black lands 7-10 points darker, the first time only. From a HALF's black it is the 10.
- White from ink falls 4-7 points short of white, as FAST's does. Black lands black, and rest leaves grays alone.
- A 16-frame reset halves the darker-from-black step, but it lands far darker and takes 683 ms against 443 ms.

**Measured in the reader:** a text page turn is one refresh of 442-452 ms, where today's is FAST at about 470 ms plus a
nudge of 205-275 ms. A HALF, the page after an image page or a menu, an image page itself and the first page after
boot keep the two passes. 12 of 12 fast presses landed, no fault.

A pixel that stays black rests every page, which matters on this panel: the gray lab's Test 11 (2026-11-08) shows
black re-driven every page fading by 14.5 after 500 pages and coming back 8 points lighter than the white around it,
where rest stays clean (`tools/camera-lab/README.md`).

### Xteink X3 (UC8253): composed, no extra memory

The X3 has no PSRAM, so its planes are composed in the two frame buffers it already has.
`FreeInkDisplay::beginOnePassMask()` turns the buffer that holds the frame on screen into the old plane
(white before and after), the reader draws the page's gray into it with one MSB pass, and
`displayOnePassFrame()` sends both planes and makes the page the frame on screen. `_activeHoldsDisplayed`
guards it: only a frame a display just put there counts, and after a lend or a window update the page
takes the two-pass path. `Uc8253X3Driver` runs one 24-frame bank: rest, 24 frames to white (`kOnePassWhite`,
raised from 18 in #1136 to cut fast-turn ghosting), FAST's 18 frames to black, and gray VSL 9, VSH 12, VSL 3
(lab Test 9 on an X3, see `tools/camera-lab/README.md`).

**Measured in the reader (X3, 2026-11-07):** 26 text pages one-pass, each one refresh of 445 ms (FAST
alone is 382 ms) after a gray render of about 55 ms; heap flat; the setting holds over a reboot. Those were
pre-rendered turns: until 2.41 a page rendered fresh (no pre-render to show) lent the secondary buffer to its font
prewarm, which loses the frame on screen, so it always took two passes. Now a page bound for one-pass keeps the
buffer and its prewarm uses the heap (`renderContents`). Two passes remain for image pages, a HALF (the periodic one,
and the one after an image page, a popup or a book open), the page after a menu, a page after a Background-B borrow,
a page redrawn because a glyph found no memory, and fast flipping (`aaPreempted`).

**A pixel that stays black** is driven 18 frames every page: the composed planes have no memory to tell it from
gray. Measured with the gray lab's Tests 10 and 11 (2026-11-07): held black for up to 500 pages, it comes back white
as far as one held for a page, and further than the full refresh's flash (1.8 points short at 500) or rest (1 point);
nothing creeps back over the hour after. Its black is 2-4 points deeper while held. The same test on the Murphy M3
(2026-11-08) does show the re-drive (above), so the X3's result is the X3 panel's, not a rule.

### Xteink X4, X4 Pro and X4 Classic with SSD1677: composed, no extra memory

The X3's composed path, with the work in `Ssd1677Driver::displayOnePassStart()`: BW RAM takes the page,
RED RAM the old plane, one `0xCC` external-LUT activation, then `displayFinish()` puts the page in both
planes. The waveform is Free-Ink's `kX4ProTextSsd1677` with rows 1 and 3 exchanged: the row is
RED * 2 + BW, so ours runs black (VSH1 17), to white (VSL 24), gray (VSL 6, VSH1 4) and white that stays
white (the X4 Pro's VSL 2 hold nudge).

The X4 Pro and the X4 Classic with this controller take the same path since 2026-12-15: same driver config, same
panel class, and the waveform is the X4 Pro's to begin with. Upstream reaches the same table on them through its
combined base, with a page's planes in PSRAM. **It has run on an X4 only:** no X4 Pro or X4 Classic with an SSD1677
was at hand, and for those two there are the SDK's host tests and the display simulator. Their chapter builds leave the
frame buffers alone, so the page a build draws goes up in one refresh there too (`displayBuildPage()`).

**Measured on an X4 (2026-11-07):** 13 text pages one-pass, each one refresh of 596-600 ms, against FAST at
507 ms plus a 144 ms gray pass today; gray render 35-42 ms; heap flat; no fault. The camera showed a clean
page, but cannot judge the gray. Fast flipping skips AA, as today.

The X4 re-drives black too (VSH1 17 a page). Measured on 2026-11-08 through the reader's `CMD:LAB` (lab Test 11), it
behaves like the X3: within half a point after 500 pages, and resting black fades there.

### BOOX Picco (SSD2677): a pixel at its target rests, a clean refresh keeps two passes

`Ssd2677Driver` takes the single push. A text page stages its gray (LSB | MSB) and goes out as one refresh coded
with the shared `RestTextCodes.h`, gray that stays resting, under one 22-frame table (`lut_picco_se0400_text_rest`):
to black 20 frames, to white 20, gray white 6, black 10, white 4, rest none. The gray lab on a retail Picco
(2026-11-14) put that gray at 72-76 % of white from a white or a black start.

A clean refresh (a book open, the periodic HALF, the first page after boot) keeps two passes, as on the Murphy M3:
the page in B/W, then its gray as two-pass mode sends it, the stock overlay `lut_picco_se0400_gray` (dark 3 frames
of white, light 4). Until 2026-11-16 the B/W page was followed by the rest pass, whose refresh took 296 ms in the
reader against the overlay's 119-120. Such a page shows two-pass mode's two grays; the page after it drives that gray
to the rest gray once, then it rests. Planes: the staged gray, the page, the staged LSB (kept apart for the overlay)
and the glass's gray, 48,000 bytes each in PSRAM from the first one-pass page.

**Measured on the Picco (2026-11-16):** *The Odyssey*, BOOK IV, the speed comparison's protocol and settings; host
ms from the command to the screen settled, median (n).

| | Two-pass | One-pass, before | One-pass, since |
|---|---|---|---|
| Warm open (5) | 1,726-1,735 | 1,967 | 1,777 |
| HALF turn (3) | 1,723-1,733 | 1,885 | 1,701 |
| FAST turn (42) | 1,644-1,645 | 1,134 | 1,130 |

What is left of the open's gap to two-pass is the plane capture before the first refresh and in the next page's
pre-render: the open's last refresh ends 1,253 ms after the command, two-pass's 1,267. The overlay's gray level on
this panel was not measured.

### Xteink X4 Pro and X4 Classic with UC8279: PSRAM charge map (`X4ProTextAa`)

`Uc8279X4Driver` takes the single push on PSRAM boards since #1145 (`supportsOnePassText()`). Rather than the
288 KB `RestTextCodes.h` planes used on UC8179, it uses `X4ProTextAa` (a 576 KB PSRAM charge map) paired with
the stock `kX4ProTextUc8279` / `kX4ProTextUc8279Zhx` LUTs. **Like SSD1677 X4 Pro/X4 Classic, it has not yet
run on a physical UC8279 X4 Pro or X4 Classic unit here** — verified via SDK host tests and the display
simulator.

### EEGO Reader A4 (UC8279C): stock Gray3 single push, async

`Uc8279cA4Driver` takes the single push (`supportsOnePassText()`, #1097/#1114) using `writeGray3Page()` with
the stock V1.0.3 Gray3 codes and overlaps the refresh asynchronously via `displayGrayFrameStart()`.

### What carries over to other drivers

What upstream's branch holds beyond the slice we took, and where each piece could work:

| Tweak | Where it could work |
|---|---|
| One-pass as written | Done across all X4 Pro and X4 Classic controllers (UC8179 via `RestTextAa`, UC8279 via `X4ProTextAa`, SSD1677 via the composed path) |
| One-pass on Murphy M3 | Done, its own waveform (above) |
| One-pass on C3 (X4, X3) | Done as the composed path, in the two frame buffers a C3 already has (above); the SSD1677 X4 Pro and X4 Classic use it too |
| One-pass on T5S3 | No: no LUTs, already single push |
| Drive gray pixels to the new target on the next B/W frame | Only SSD1677 lacks this. Its 48 KB mask fits SSD1677 X4 Pro units, not a C3 |
| Separate reader and UI waveforms, ">1/8 of bytes changed" test | Only where we own two fast waveforms: X3, Murphy |
| Dark-mode black re-drive | Any differential driver, but expect a background pulse. Test first |
| AA on inverted pages | Done for a page's pictures on the Picco (above, "Dark Mode: a pass of the pictures alone"). Text needs tables that gray a white pixel too, as the one-pass ones do, proven on dark pages |
| XTH4 tail fix in `Uc8279X3Luts.h` | Applies directly, our table lacks it. Unverified against stock, so test on a UC8279 X3 |
| Doses checked against the LUT (`testTextWaveforms`) | Copy for any external-LUT driver |
| Rest-frame LUT, Picco init and power policy | Panel-specific, skip |

### UC8279 image tones swapped upstream (#4344): fixed in our pin

`Uc8279X4Driver::selectImagePacket()` selects `kX4ProImage` for X4 Pro variants (`0x02`, `0x03`, `0x67..0x69`)
and our SDK pin already carries the Free-Ink/freeink-sdk#182 fix (uploading via `kQualityLutReg` rather than
`0x20 + i`), confirmed by the issue's reporter on a UC8279 X4 Pro on 2026-11-07. The diagnosis is kept here
for reference when auditing UC8279 image tables.

The report shows a sleep image on the Direct AA build where a near-black coat and rock come out lighter than the sky.
That is not lost contrast: dark gray and light gray have traded places.

**Cause.** `Uc8279X4Driver::displayGray()` uploads `kX4ProImage` with `bus.cmd(0x20 + i)`. The bank it replaced,
`kQualityBank`, goes through `kQualityLutReg = {0x20, 0x21, 0x23, 0x22, 0x24}`. Stock image tables run VCOM, black,
light, dark, white, and our absolute planes are inverted on the way out, so black and white land right while dark gray
selects `0x22`.

| Level | Planes (LSB, MSB) | On the wire (DTM1, DTM2) | Register | `kQualityBank` (2.0.0) ends | `kX4ProImage` ends |
|---|---|---|---|---|---|
| 1 dark gray | 1, 0 | 0, 1 | `0x22` | B16 W2 (dark) | B24 W6 (light) |
| 2 light gray | 0, 1 | 1, 0 | `0x23` | B16 W2 B1 W2 (light) | B24 W3 (dark) |

B and W are frames driven towards black (rail 1) and white (rail 2). `kX4ProTextUc8279` settles both the rails and the
selection: its black dose sits on rail 1 at `0x24`, and its hold row, wire (0, 1), sits at `0x22`. The `kQualityBank`
tails come from compiling `makeQualityBank()` at its default speed of 60. The planes come from `grayPlanePixel()` in
absolute mode, and `streamPlane(..., invert=true)` inverts them.

**Evidence from the report's photos.** The original BMP was run through the firmware's Atkinson quantizer with legacy
thresholds, which is what UC8279 uses. Each photo was then fitted against the four level densities, with nothing in the
fit assuming a swap:

| Photo | Black | Dark | Light | White | R² |
|---|---|---|---|---|---|
| 2.0.0 | 34 | 91 | 146 | 210 | 0.95 |
| Direct AA | 75 | **165** | **113** | 215 | 0.77 |

The black figure on the Direct AA row is weak: black is 3.7% of the pixels and the fit is looser. Do not read a black
level problem into it.

**The fix.** Free-Ink#182 uploads the packet through `kQualityLutReg`. `test_pro.cpp` asserted the straight order, so it
passed with the bug; the PR makes it check that `0x22` ends darker than `0x23`. Every use of the packet is affected:
sleep images, covers, and book pages with images, since upstream's reader sends those through Absolute on UC8279.

**Not checked.** Stock's plane order: the rows match stock's, so stock must send dark gray as (1, 0). Our X4 Pro cannot
run this path: the boot probe reads the controller and picks `Uc8179Driver`.

**Note on `kX4ProImage`:** bytes verified against stock (26102901, at `0xe4ff3` and `0xe5560`) say nothing about
the register order; keep the `kQualityLutReg` mapping whenever updating UC8279 image packets.

---

## Murphy M3: gray and its B/W waveforms

Murphy builds have four-level gray, through `-DFREEINK_MURPHY_GRAY` in `[murphy_board]`; a build without it hides the
settings through `HalCapabilities::panelShowsGray()`. How the gray was found, and every table behind the decisions
below, are in [tools/camera-lab/README.md](../tools/camera-lab/README.md). All of it comes from one panel,
at room temperature. Open work is in [future_work/display-and-refresh.md](future_work/display-and-refresh.md),
"Murphy M3 gray".

A book with a stored `textAntiAliasingOverride` of 0 (Off) stays B/W whatever the setting says. Books opened on a Murphy
before gray may carry one, which is how the first reader test came out B/W.

**Image midtones.** BMP, JPG and PNG all show in one gray pass, and Confirm's gray and B/W toggle works. Midtones
came out dark: the 4-level dither assumed light gray at 67 %, and ours is 50-58 % (the lab's Test 5 has the ramp; JPG
and PNG also read 8-15 points below BMP on a soft test image). The waveform was left as it is (light gray at 5 frames
instead of 4 would be about 70 %, but it would change text as well; not tried). Sleep pictures and the BMP viewer
dither with the Murphy's own table instead (#873, [Pictures above four levels](#pictures-above-four-levels)); pictures
in books keep the even midpoints.

**FAST gives black to white 20 frames instead of 15,** as VSL needs about twice as long as VSH. B/W UI screens ghost,
which is why their refresh counter came down; on a real Settings list the band a selection bar leaves went from 4.2
to 2.5 points (the lab's Test 6). 24 frames overshoots, and neither VSL at -15 V nor a VSL touch on `WW` helped.

**The refresh counter.** The driver no longer promotes FAST to a full refresh on its own, so the setting means what it
says, and "Never" means no periodic full refresh at all. It had capped every setting at 9 while the log still said
FAST. At 20 the UI and the reader looked fine by eye. Ghosting over runs longer than 9 has not been measured.

**HALF stays as the manufacturer set it.** HALF leaves more ghost than FAST, and more VSL on `WW` in
`MURPHY_LUT_21_DEFAULT` would clean better at no cost in time, but it whitens the background, and every FAST after it
then lands short of the new white, so the two have to be judged as a pair (the lab's Test 7 and 8). FAST runs far more
often than HALF, and on a real list 10 extra frames came out as a net loss, so HALF was left alone. If the ghost after
HALF ever matters more, 10 extra + 25 is the balanced choice, at 100 ms more per FAST.

**DC.** 20 frames against 15 nets 5 toward white per round trip in frames, though nominally 20 x 12.6 V about balances
15 x 16.6 V. The true centre is unknown with no factory VCOM.

**Upstream.** Offered to Free-Ink/freeink-sdk: gray as #174 and the FAST change and the limit removal as #176, both
merged into Free-Ink main on 2026-11-04. HALF was not offered, as it did not change. The firmware still pins our fork,
for other reasons (`.gitmodules`: the T5S3 support of Free-Ink #51 and our fixes on it).

---

## Pictures above four levels

Sleep pictures and the BMP viewer. Open work is in
[future_work/display-and-refresh.md](future_work/display-and-refresh.md), "Sleep pictures above four levels".

**Four levels, one table per panel (#873).** On a 4-level panel a picture is dithered with Atkinson onto the four
levels (`quantizeGray4()`, `lib/GfxRenderer/BitmapHelpers.h`). Atkinson carries 6/8 of the error, so a uniform gray
settles on a pure level wherever `4*gray - 3*feedback` falls in that level's band. When a panel's levels do not sit at
0/85/170/255, thresholds alone cannot fix the tone: the feedback has to say where the levels really are.
`HalCapabilities::imageGray4Levels()` holds each panel's thresholds and feedback, and `setupDisplayAndFonts()` seeds
`quantizeGray4()` with them. A panel not measured keeps the old table (thresholds 30/50/140 over even feedback),
an X4 with a UC8179 or UC8279 among them: a table goes by the controller as well as the board
(`imageGray4LevelsFor()`). Pictures in books keep the untuned midpoints (`quantizeGray4Level()`). Measured on the
gray-lab stand through a reference card, error against an even lightness ramp between the panel's own black and white,
mean / worst L*:

| Panel | Old table | Own table |
|---|---|---|
| Murphy M3 (UC8253) | 4.3 / 8.6 | 1.5 / 2.9 |
| X3 (UC8253) | 13.6 / 24.3 | 2.7 / 4.9 |
| X4 (SSD1677) | 5.6 / 10.4 | 1.6 / 3.1 |

The levels fed back exactly as measured were not enough (X3 10.6 worst, X4 6.2, with flat stretches): a dither mix
reads off its share on the glass. The values come from a dither model with a fitted dot gain; each table's comment
holds its measurements.

**Sixteen levels on a canvas (#869, #871).** The two 4-level grays sit far below a third and two thirds of white: 11
and 20 % on the X3, 6 and 63 % on the Picco, 8 and 29 % on the X4 Pro (camera, `CMD:SLEEP:SCREEN`). The cure is more
levels from calibrated waveforms. The X4 Pro with UC8179 (`Uc8179Driver`; the X4 Classic with one has the same
waveforms, not measured there) and the Picco's SE0400 (`Ssd2677Driver`)
report 16 levels (`grayLevels()`) and lend an 8-bit canvas in PSRAM (`borrowGray8Canvas()`). `SleepActivity` paints a
greyscale sleep BMP there at full depth wherever the panel reports more than four levels. The driver dithers the canvas
onto its 16 measured levels with the SDK's shared integer dither (`Gray16Canvas.h`: sRGB to L* through a table, then a
4x4 Bayer mix of the two levels around that L*) and draws them as a B/W base plus table passes: the shape of Free-Ink #220 (zuyan9)
and #223 (Katie Paxton-Fear), with each panel's own doses (`lut/Uc8179Gray16Luts.h`, `lut/Ssd2677Gray16Luts.h`).

- **Bayer, not Floyd-Steinberg (2026-12-31).** Error diffusion was used until then. Both were photographed on the T5S3,
  the only 16-level panel on the stand that day, twice each at 24 °C. Steps left in smooth shading, L* rms, on a gray
  ramp and on a picture of three shaded balls:

  | Dither | Ramp | Balls |
  |---|---|---|
  | Bayer, evenly spaced levels | 0.74, 0.81 | 0.95, 0.96 |
  | Floyd-Steinberg, evenly spaced levels | 0.72, 0.77 | 0.95, 1.00 |
  | Floyd-Steinberg on measured levels (the old sleep-picture dither) | 0.50, 0.54 | 0.79, 0.99 |
  | Bayer, position read from photos of a ramp | 0.28, 0.31 | 0.66, 0.77 |

  On the same tones the two are equal. Bayer gains because a gray always gets the same pattern, so what the panel makes
  of the mixes can be measured and corrected too.

  On a Picco the same day, each picture after a white page:

  | Dither | Ramp | Balls | Time to dither |
  |---|---|---|---|
  | Floyd-Steinberg (until then) | 0.82, 0.88 | 0.72, 0.73, 0.75 | 266-276 ms |
  | Bayer, placed by the levels' L* | 0.71, 0.76, 0.90, 0.91 | 0.70, 0.75, 0.78, 0.78 | 50 ms |
  | Bayer, placed by photos of a ramp (now) | 0.23, 0.26 | 0.47, 0.47 | not measured |

  So Bayer alone costs nothing there and saves about 0.2 s, and the steps go with a table of the Picco's own:
  `kGray16Places` (`lut/Ssd2677Gray16Luts.h`), where each of the 256 grays lies between the levels. It keeps the tone of
  the target table below. It comes from one device in one session
  ([future_work/display-and-refresh.md](future_work/display-and-refresh.md)). Neither ran on an X4 Pro or X4 Classic, which
  still place by L*.
- **A strong picture shows through the next one (Picco, 2026-12-31).** The one clear before a 16-level picture leaves
  some of the last one: after a ramp, an edge at half height was seen in an even background, and the steps of a repeated
  ramp grew from 0.63 to 1.13 L* rms. Compare photos only when the same page came before each.
- **X4 Pro (#869).** Two waveform findings. Pass 1's rows end their white drive together, with 0 V between the black
  and the white part: a pixel driving white beside one still driving black made the mix darker than either level
  alone (gray 88 read 30.6 L* for 37.3 wanted). And the 16 levels cross from the black base to the white base once,
  because mixes across the two bases also read too dark. Full-screen gray sweeps rise at every canvas step and land
  within 3.3 L* of the target; a sleep cover takes about 3.6 s. There is no tone table: one fitted to a sweep was
  dropped when the same firmware read 3 to 5 L* differently two hours later, as much as the table corrected. The
  canvas (384 KB) stays in PSRAM after the first 16-level picture; its three 48 KB planes are freed after each draw.
- **Picco (#871).** #223's design put level 1 about 18 L* below white, so highlights had nothing to dither with. The
  levels now spread evenly from white to black. Each candidate path was measured filling the screen inside the full
  pass sequence, since a level measured alone skips passes and reads 3-5 L* differently, and the dither targets the
  new levels' measured L*. Full-screen grays 0-255 against the sweep's own black and white: worst error 5.3 to 2.7 L*,
  mean 2.6 to 1.0, and now rising at every step. A 16-level picture takes 2.40 s on a clean screen. The design doses
  stay as `kGray16Design*`, for the reference-table test.
- **Picco tone target (2026-12-04).** The dither aimed each gray at its L* stretched evenly over the panel's 7.9..70.6.
  Against the panel's white that lifts a dark picture's shadows by a share of the black, and dark sleep covers looked
  flat. The driver now aims at `kGray16TargetTenths` (SDK `lut/Ssd2677Gray16Luts.h`): halfway in L* between that
  stretch and black-point compensation in luminance, where the gray's luminance is scaled between the panel's black and
  white luminance. Gray 64 now aims at 22.4 instead of 24.9 L*, gray 128 at 39.4 instead of 41.5; black and white keep
  their levels. The 50 % was chosen by eye on two sleep covers, one dark and one light. Strengths 0-100 % were switched
  at runtime in a test build: 75 % and 100 % came out too dark, and 25 % was about as good as 50 %. A second full clear
  before the image, the start #223's levels were measured from, made no visible difference, so one clear stays. Since 2026-12-31 the driver reaches
  this tone through `kGray16Places`, read from pictures drawn to it. The X4 Pro keeps the even stretch.
- **Picco drive over a sleep (2026-12-21).** The driver returns a 16-level picture's net drive toward black before the
  next frame, from its PSRAM copy of the picture's levels, which deep sleep loses. `SleepPictureDrive` keeps them on the
  card (`sleep_drive.bin`) and hands them back just before the next 16-level sleep picture, so at most one picture's
  drive is ever owed. #223 (Katie Paxton-Fear) returns it at the wake, before the first page. Measured on a retail
  Picco, four deep sleeps with one cover: going to sleep takes about 1 s longer (three refreshes, 0.85 s; reading the
  file 46 ms, writing the new one 70 ms), and the wake shows no extra refresh.

**Limits.** X4 Pro units with SSD1677 or UC8279 keep four levels. PNG sleep images stay at four levels on the X4 Pro
and the Picco: the PNG decoder paints the canvas only in builds where `HalDisplay::kMayLendGray8Canvas` (the T5S3),
and elsewhere draws into the framebuffer, which the canvas path clears. So their Equalize filter takes the four-level
strength there, not the 16-level panel's (`SleepEqualizeBlend::forPng`): the deep curve bands at four levels. Pictures
in books do not use the canvas there either.

**Gray-level plans, compiled out.** A panel with no memory for a canvas (the C3 boards) is to take more than four
levels as data: `gray_levels::Plan` (`lib/hal/GrayLevelPlan.h`), a B/W base and passes of 1-bit planes chosen by
16-bit ink masks, #220's shape. `SleepActivity` routes a greyscale picture to the canvas, else to a plan, else to four
levels; a plan that fails, or a canvas that cannot be borrowed, falls back to four levels. It draws each plane from
the cover again with `GrayLevelQuantizer`, an ordered dither against the panel's measured L*: error diffusion cannot
give a pixel the same ink on every read of a scaled picture. Where the cover is already built it lends the secondary
buffer to fill both planes of a pass in one read (`renderSleepLevelPlanes()`). No panel answers with a plan yet:
`HalDisplay::grayLevelPlan()` is nullptr, and `HalDisplay::kMayRunGrayLevelPlan` (false) compiles the path out. That
costs about 0.85 KB of C3 flash (stubs, the `drawBitmap()` branch, the canvas fallback); compiled in, about 3.9 KB.
The quantizer is integer only: a first float version pulled soft-float `pow` and `cbrt` into the C3 image.

---

## Earlier approaches (removed)

### Snapshot (legacy)

Allocate a second 48 KB buffer, copy the B/W page into it (`storeBwBuffer()`), render each plane into
the framebuffer, stream it, then copy the snapshot back (`restoreBwBuffer()`) and resync the
controller from it. Simple, but it allocated 48 KB on every page turn. On the C3 the heap fragmented
over a session until the allocation failed and AA was silently suspended
(`antiAliasingSuspendedLowMemory`). `storeBwBuffer()` and `restoreBwBuffer()` remain in `GfxRenderer`
for the screenshot path.

### Tiled strips (interim)

Render each plane in horizontal strips into a ~24 KB scratch held for the reader session, culling
glyphs outside the strip, and stream each strip with a windowed RAM write, leaving the B/W framebuffer
untouched. It saved the per-page allocation but needed 2-3 render passes per plane and a windowed
write API from the open-x4-sdk whose licence turned out to be incompatible with the project. The
firmware's strip path was removed; `GfxRenderer::isStripActive()` and `glyphIntersectsStrip()` remain
as no-op stubs. The SDK has its own `writeGrayscalePlaneStrip()` again, for absolute-plane uploads,
but the reader does not use it.

### Comparison

| Property | Snapshot | Tiled strips | B/W-buffer reuse (current) |
|---|---|---|---|
| Extra peak RAM | 48 KB per page | ~24 KB for the session | 0 KB |
| Allocation pattern | alloc/free every page | one alloc at session start | none |
| Fragmentation risk | high over long sessions | low | none |
| Render passes per plane | 1 | 2-3 (strips) | 1 |
| B/W framebuffer intact during the pass | no | yes | no |
| Controller resync source | the snapshot | the live framebuffer | `frameBufferActive` |
| AA suspension under pressure | yes | no | no |

---

## Key API reference

| Method | Layer | Purpose |
|--------|-------|---------|
| `renderGrayscalePlanesSequential(fn, abort)` | `GfxRenderer` | The staged pass, end to end |
| `renderGrayscalePlanesInterleaved(fn, abort)` | `GfxRenderer` | The same, overlapping an async B/W refresh |
| `beginGrayCapture()` / `displayGrayscaleFrame()` / `triggerGrayscaleFrame()` | `GfxRenderer` | Single-push AA where `supportsGrayFrame()` |
| `beginAbsoluteGrayPass()` | `GfxRenderer` → `HalDisplay` | Open an absolute pass and push its B/W base |
| `copyGrayscaleLsbBuffers()` / `copyGrayscaleMsbBuffers()` | `GfxRenderer` → `HalDisplay` → `FreeInkDisplay` | Stream a plane to the controller |
| `displayGrayBuffer()` | `GfxRenderer` → `HalDisplay` → `FreeInkDisplay` | Run the grayscale waveform (no swap) |
| `cleanupGrayscaleWithPreviousBuffer()` | `GfxRenderer` → `HalDisplay` → `FreeInkDisplay` | Restore the driver's baseline and the write buffer from `frameBufferActive`; with the secondary away, tell the driver there is no baseline |

## Scheduling: the deferred pass runs before the next-page pre-render

On the deferred path the AA pass runs before Background A re-arms, because the planes and a
pre-rendered page compete for the same heap. Whoever arms the pass leaves the pre-render to it: `render()` holds
the pre-render off while the pass is owed, and `runDeferredGrayscalePass()` asks for it at its end. Both go by the pass
that is owed, not by what the panel usually does. The cost (a quick turn inside the AA window pays a full
render) and the candidate reordering are in
[future_work/display-and-refresh.md](future_work/display-and-refresh.md) under "Pre-render before the
deferred AA pass".
