# Framebuffers, baselines and the secondary buffer

Reference for what each framebuffer holds and when, where each panel controller keeps its "previous
frame", and how to lend or release the secondary buffer safely. Read it before writing code that
borrows or releases the secondary, draws on top of the frame on screen, or adds a grayscale path.

The display facade is `freeink::FreeInkDisplay` in the freeink-sdk submodule
(`libs/display/FreeInkDisplay`). `EInkDisplay.h` is only a compatibility alias
(`using EInkDisplay = freeink::FreeInkDisplay;`). The firmware reaches the facade through `HalDisplay`
(`lib/hal`) and `GfxRenderer`. Open problems in this area are in
[future_work/display-and-refresh.md](future_work/display-and-refresh.md).

---

## 1. Four things called "the previous frame"

They are different objects, and bug reports in this repo have mixed them up more than once.

| Name | What it is | Owner |
|---|---|---|
| **Glass** | The physical particle state, the only truth. After an anti-aliased page it holds grey at every glyph edge. | Physics |
| **Controller baseline** | What the controller diffs a new frame against. | Controller RAM (UltraChip DTM1, SSD1677 RED) or, on the T5S3, SQUID's own image of the glass |
| **Host copy** (`frameBufferActive`) | The frame the host last pushed. | `FreeInkDisplay` |
| **Advisory flags** | Bits that claim the baseline is in sync: the facade's `_redRamSynced`, and each driver's own (`_redRamSynced`, `_oldPlaneValid`, `_needFullClear`, `_inGrayscaleMode`, ...). | The facade and each driver separately |

**The host copy is the controller baseline on two controllers: the SSD1677**, which writes `prev` into
RED, **and the Murphy's UC8253**, which writes it into DTM1 for a FAST (`Uc8253MurphyDriver::displayStart()`;
without `prev` it takes a full refresh). Every other driver ignores `prev` and keeps its own baseline. So
borrowing, releasing or reseeding the secondary changes what the host believes is on the panel (which is
what overlays, popups, screenshots and Quick Resume read), and on those two also what the next FAST diffs
against.

---

## 2. Boards and controllers

| Board | Controller | Driver | Baseline lives in | Host buffer |
|---|---|---|---|---|
| X3 (ESP32-C3) | UC8253; UC8279d on newer units | `Uc8253X3Driver`, `Uc8279Driver` | DTM1 ("old" plane) | 792×528, 52,272 B |
| X4 (ESP32-C3) | SSD1677; UC8179 or UC8279 on newer units | `Ssd1677Driver`, `Uc8179Driver`, `Uc8279X4Driver` | SSD1677: RED RAM, written from `prev`. UltraChip: DTM1 | 800×480, 48,000 B |
| X4 Pro (ESP32-S3) | same three as the X4 | same | same | 800×480, 48,000 B |
| T5S3 (ESP32-S3) | ED047TC2 without a controller, through SQUID | `SquidDriver` | SQUID's 4-bpp image of what the glass shows | 960×540, 64,800 B |

The controller is found at boot by a display-bus probe (`freeink::applyXteinkDisplayController()`,
called from `HalGPIO::begin()` on the C3 and from `HalDisplay::begin()` on the S3), and
`FreeInkDisplay::selectDriver()` picks the driver from `BoardConfig::ACTIVE.displayController`.
Settings > System Information shows which controller a unit has. The Murphy M3 (`Uc8253MurphyDriver`) and the BOOX
Picco (`Ssd2677Driver` for its SE0400NQW47 panel, `Ssd1677Driver` for the others) are not described per controller
below; like every S3 board they keep their secondary (section 5). Controller overview:
[contributing/eink-controllers.md](contributing/eink-controllers.md). T5S3 panel:
[lilygo-t5s3-display-stack.md](lilygo-t5s3-display-stack.md).

---

## 3. The host buffers

`FreeInkDisplay::begin()` allocates two framebuffer-sized heap blocks (`frameBuffer0`, `frameBuffer1`).
`BoardConfig.h` enables `FREEINK_FB_PSRAM = 1` whenever `BOARD_HAS_PSRAM` (or `FREEINK_DEVICE_PICCO`) is set,
so all ESP32-S3 boards allocate the framebuffers in PSRAM (`MALLOC_CAP_SPIRAM`, with fallback to internal DRAM),
while ESP32-C3 boards allocate them in internal RAM with `malloc`. The firmware is always
dual-buffer: it never defines `EINK_DISPLAY_SINGLE_BUFFER_MODE`.

| Pointer | Meaning |
|---|---|
| `frameBuffer` | The write target: `clearScreen()`, glyphs and bitmaps land here. |
| `frameBufferActive` | The secondary. After a full-frame refresh it holds the frame just pushed. |
| `_secondaryLent` | The secondary block while it is lent out (private). |

`displayBuffer()`, `triggerDisplay()` and `triggerDisplayAsync()` end in `swapBuffers()`, so right
after a refresh:

```
frameBufferActive = the frame just pushed (what the panel shows)
frameBuffer       = the frame pushed before it (one generation stale)
```

These do **not** swap:
- `displayGrayBuffer()`: the two-push AA flow relies on `frameBufferActive` still holding the base it
  pushed.
- `displayGrayscaleFrame()`, `triggerGrayscaleFrame()`, `displayGray8Canvas()`: each supporting driver tracks its own
  panel/gray state rather than swapping the host 1-bit buffers (`supportsGrayFrame()` is implemented by 7 drivers —
  `SquidDriver`, `LgfxEpdDriver`, `Uc8179Driver`, `Uc8279X4Driver`, `Uc8279cA4Driver`, `Ssd2677Driver`,
  `Uc8253MurphyDriver` — and `borrowGray8Canvas()` / `displayGray8Canvas()` by 4 drivers — `SquidDriver`,
  `LgfxEpdDriver`, `Uc8179Driver`, `Ssd2677Driver`).
- `displayWindow()`: see "Common mistakes".

`swapBuffers()` does nothing while the secondary is away, so the write buffer then also holds what
was last pushed.

The invariant every compositing consumer relies on:

> **I1:** after a refresh, `frameBufferActive` is the panel content, and
> `syncWriteBufferFromDisplayed()` can restore the write buffer from it.

I1 holds only while the secondary is resident and has not been reseeded since the last full-frame
refresh. The display can say whether it holds: `secondaryHoldsFrameOnScreen()` is true only while
`frameBufferActive` holds the frame a display left on the glass, and false after a lend comes back, a
realloc, a window update, a canvas push, a one-pass mask or an inversion (the facade's private
`_activeHoldsDisplayed`). The X4's build-through asks it before seeding RED
(`BuildThroughGate::seedsRed()`), and `beginOnePassMask()` checks the same flag. The overlay paths
below do not ask it yet.

### What else ends up in the write buffer

| Producer | Write buffer afterwards | Recoverable from the secondary? |
|---|---|---|
| Any swapping refresh | The previous frame. | Yes |
| Background-A pre-render (`renderPreRenderPass`) | The **next** page. The pre-render lives in the write buffer, not the secondary. | Yes |
| Grayscale plane pass (`renderGrayscalePlanesSequential` / `Interleaved`) | The LSB, then the MSB plane, until the cleanup at its tail copies the displayed frame back. | Yes if resident. With the secondary away the plane stays. |
| `borrowSecondaryBuffer()` | Untouched: the frame from before the last refresh. No copy of the panel exists anywhere. | No |
| `HalDisplay::releaseSecondaryBuffer()` | The displayed frame, copied in before the free; then free for any use. | No, once overwritten |
| `returnSecondaryBuffer()` / `reallocSecondaryBuffer()` | Untouched, but the **secondary** is now a copy of the write buffer (or white) and reports resident. | No. `hasSecondaryBuffer()` says yes; only `secondaryHoldsFrameOnScreen()` says no |

### Who relies on I1

- Every draw over the panel. `BaseTheme::drawPopup()` and `drawBusyIndicator()` with `overlayDisplayedFrame=true`,
  the light drawer's later passes and the reader's live bars take the display's copy through
  `restoreDisplayedFrame()`, which copies only a frame the display tracks as the one on the panel and otherwise
  changes nothing and says so. `syncWriteBufferFromDisplayed()` copies the secondary whether or not it is that
  frame, and silently does nothing while the secondary is away; the screens' own borrow preambles still use it.
- `ActivityManager::ensureWriteBufferShowsPanel()`, for the light-drawer gesture, the busy indicator's skip, a toggle
  notice, a screenshot, the forced refresh and the radio's lend: the screen's `redrawVisibleFrame()` first (the
  reader gives up a pre-render the copy overwrote, or draws its page again where the display does not know the frame
  and a pre-render was staged), then the display's copy. False when neither could.
- `SleepActivity::renderOverlaySleepScreen()` and `renderLastScreenSleepScreen()`: they draw onto
  whatever the write buffer holds.
- `saveSleepFrameBuffer()` in `main.cpp`: saves `getFrameBuffer()` after the sleep screen's refresh.

---

## 4. Per controller: baseline, refresh modes, grayscale

### UC8253 (X3)

- **Baseline:** DTM1. After a FAST, HALF or one-pass refresh the controller has already put the frame
  there; `displayFinish()` rewrites it from `fb` only after a full sync (#860). `prev` is ignored.
- **FAST:** `_fast` bank, differential against DTM1.
- **HALF:** `_half_diff` bank: the `_half` drive (WW==BW and WB==BB: every pixel is driven toward its target
  regardless of DTM1), then 10 more frames for the pixels DTM1 says change. One short pass, not an inverting clear.
  The extra frames took the Library's dark covers, left on Home after Back as outlines, from -3 of 255 to 0, at
  128 ms per HALF (685 to 813 ms; jpirnay/freeink-sdk#39, 2026-12-13). The recovery target after a direct gray
  pass and `scrubToWhite()` keep `_half`: DTM1 does not hold the glass's frame there.
- **FULL:** DTM1 ← white, `_full` bank, long timing. FULL also runs for any request while
  `_redRamSynced` is false, a resync is pending or boot full-syncs remain.
- **Full sync (resync):** `_full`, then `_normal` passes and a `_fast` settle: 2177-2198 ms for a `displayBuffer()`
  HALF on the X3, against 686-709 ms for the plain `_half` (waveform 432-461 ms; 2026-12-02).
  - The driver runs one on its own for the first refresh after `begin()`, with one `_normal` pass. The light-mode wake
    paint (`triggerDisplay()`) gets it that way.
  - The firmware arms one (`HalDisplay::armSettleFor`, `HalfSettlePlan`) for a requested sync
    (`GfxRenderer::requestPanelSync()`: sleep screens, Screen Repair) and for a HALF through `displayBuffer()` /
    `refreshDisplay()` that is the first refresh since `begin()` (the boot splash, a Dark Mode wake), keeping its pass.
    `setInverted()` arms one for the first frame in the new polarity.
  - Every other HALF is `_half_diff`, whichever entry point ships it.
- **Grayscale overlay** (reader AA): LSB → DTM1, MSB → DTM2, `gc` nudge bank.
- **Grayscale absolute** (sleep cover, BMP viewer): `beginGrayscale(Absolute)` first pushes a real B/W
  base through `displayGrayscaleBase()`; the planes then go out under a bank that leaves WW and BB
  idle. It can add greys to a base; it cannot remove what the base left.
- **`displayGrayscaleBase()`:** takes a clean base (a real `display()` in the fallback mode, then the
  `_aa_pre_bw_mid` settle) when `cleanBaseNeeded`; otherwise the gentle `_aa_pre_bw_mid` differential
  against DTM1. Before that differential it scrubs to white (`X3_GRAYBASE_scrub`) when `_grayOnGlass` is set,
  and always for an absolute pass (the sleep cover, the BMP viewer), whatever screen it follows.
- **`_grayOnGlass`:** set by every gray waveform; cleared only by `_full`, `_half`, `_half_diff` or
  `grayscaleRevert()`, never by a RAM restore; part of `cleanBaseNeeded`. It keeps a sleep cover after
  AA pages from diffing against greys that are still on the glass.
- **`cleanupGrayscaleBuffers(bw)`:** DTM1 = DTM2 = `bw`, `_redRamSynced = true`. With `nullptr`:
  `_redRamSynced = false`, so the next push is FULL.

`_redRamSynced` is false only between `displayGray()` and the cleanup that follows it. In normal
reading every turn is `_fast`, every periodic scrub is `_half_diff`, and `_full` does not run.

### UC8279d (X3, newer units)

- **Baseline:** DTM1, synced in `displayFinish()`. `prev` is ignored.
- **FAST:** DU bank against DTM1, only with `_oldPlaneValid`.
- **HALF and FULL:** GC bank diffed against the real previous frame, not a white seed (a white seed
  left white-to-white pixels undriven, and the previous screen ghosted through).
- **Grayscale:** XTF_AA nudge (overlay) or XTH4 (absolute). Afterwards `_oldPlaneValid = false`; an
  absolute pass also sets `_forceFullSyncNext`.
- **`displayGrayscaleBase()`:** the same two branches as UC8253, but no grey-on-glass state.
- **`cleanupGrayscaleBuffers(bw)`:** both planes ← `bw`, `_oldPlaneValid = true`. With `nullptr`:
  `_oldPlaneValid = false`, `_forceFullSyncNext = true`.

### SSD1677 (X4, X4 Pro)

- **Baseline:** RED RAM. FAST writes BW ← `fb` and RED ← `prev`, or keeps RED when `prev` is null. HALF and
  FULL bypass RED (`CTRL1_BYPASS_RED`) and write both planes: absolute.
- **With RAM ping-pong on** (read back at `begin()`, the X4 only) the controller swaps the planes after every
  FAST, so RED holds the frame on the glass without the host: the driver states `OldPlaneKept`, the facade hands
  it no `prev` while `oldPlaneCurrent()`, and `fastRefreshNeedsHostFrame()` is false, as on the X3. Record:
  `docs/design/x4-ram-ping-pong.md`.
- **After a blocking refresh with `prev == nullptr`** the driver rewrites BW and RED from `fb`, except on a
  kept plane, where the controller already holds the frame. The async path (`displayStart()`) skips that resync:
  with `prev == nullptr`, RED keeps what it held until something rewrites it.
- **`seedPreviousFrame()`** writes RED with no refresh. It is what `syncRedRamFromFrameBuffer()` reaches.
- **Grayscale overlay:** LSB → BW RAM, MSB → RED RAM, custom LUT. `_inGrayscaleMode` then turns the
  next FAST into HALF unless the cleanup ran.
- **Grayscale absolute** (`_cfg.absoluteGrayscale`): `GrayscaleBase::Combined`. No base push; the
  factory waveform drives every pixel from the two planes, and `_needsGrayClear` promotes the next FAST.
- **`cleanupGrayscaleBuffers(bw)`:** RED ← `bw`, clears `_inGrayscaleMode`. With `nullptr`: nothing,
  so the next FAST becomes HALF.
- The first paint after boot or wake is promoted to HALF (`_needsInitialFull`).

### UC8179 (X4, X4 Pro)

- **Baseline:** DTM1 (OLD), synced in `displayFinish()`. `prev` is ignored.
- **FAST:** DU partial against OLD, only with `_oldPlaneValid && !_needFullClear`.
- **HALF:** charge scrub: OLD ← ~target, GC bank, so every pixel passes through a transition cell.
- **FULL:** OLD ← white, GC bank.
- **Grayscale:** `_grayBase` (a PSRAM snapshot of the B/W base; the allocation fails on the C3) restores
  both planes after `displayGray()`, and `_redriveAfterGray` routes the next FAST through
  `transitionGrayscaleBase()` (XTF_PRE_BW_MID, no flash) instead of a DU.
- **`displayGrayscaleBase()`** treats a Half or Full fallback as a floor: only a Fast fallback may
  become the differential transition.
- **`cleanupGrayscaleBuffers(bw)`:** nothing to do if the planes were already restored from
  `_grayBase`; otherwise both planes ← `bw`. With `nullptr`: `_needFullClear = true`.

### UC8279 800×480 (X4, X4 Pro)

The same model as UC8179. After a grey page `_redriveAfterGray` makes the next FAST seed
OLD ← ~target (a DU scrub). `displayGrayscaleBase()` promotes a Half fallback to a true Full GC.
`cleanupGrayscaleBuffers(bw)` writes DTM1 only; with `nullptr` it sets `_needFullClear`.

### ED047TC2 through SQUID (T5S3)

- **Baseline:** inside SQUID: a 4-bpp image of what the glass shows, updated after every refresh, greys included. The
  driver composes the whole next frame from `fb` on every push. `prev` is ignored.
- **FAST:** the DU table on the pixels that change. **HALF:** the GC16 table on every pixel. **FULL:** a clear and then
  the frame, two GC16 passes. A page with greys takes GC16 on the changed pixels where a B/W one takes DU.
- **Reader AA:** single push (`displayGrayFrame()` / `displayGrayFrameStart()`): base and greys in one waveform. The
  two-push path stages its base (`displayGrayscaleBase()`) and sends it with the greys in `displayGray()`, also as one.
- **Sleep cover and pictures:** 8-bit grey through `borrowGray8Canvas()` / `displayGray8Canvas()`, dithered to 16 levels;
  no planes.
- **`cleanupGrayscaleBuffers(bw)`:** writes `bw` into the driver's next frame. SQUID's image of the glass keeps the greys.
- **Async:** `displayStart()` hands the frame to a worker task and returns; `displayFinish()` waits.
- **A refresh that failed** is tried once more; `displayCommitted()` tells whether the frame reached the glass.

More in [LilyGo T5S3: SQUID raw-parallel display driver](future_work/lilygo-t5s3-squid-driver.md).

### ED047TC2 through LovyanGFX (T5S3, comparison build `lilygo_t5s3_lgfx` only)

- **Baseline:** inside LovyanGFX: `Panel_EPD`'s 4-bpp buffer and per-pixel step buffer. The driver writes all
  of the 4-bpp buffer from `fb` on every push (`pushFrame()`). `prev` is ignored.
- **FAST:** `epd_fast`, the differential bank. **HALF and FULL:** `epd_text`, the clean bank, after
  `normalizeForCleanBank()` re-tags the screen so that the clean bank scrubs all of it.
- **Reader AA:** single push (`displayGrayFrame()` / `displayGrayFrameStart()`): base and greys in one
  waveform. The two-push overlay (`displayGray()`) darkens the frame the base left in the 4-bpp
  buffer (`overlayPanelGray()`) and refreshes under the base's bank.
- **Sleep cover:** native 8-bit grey through `borrowGray8Canvas()` / `displayGray8Canvas()`; no planes.
- **`cleanupGrayscaleBuffers(bw)`:** writes `bw` into the 4-bpp buffer, the base of a `displayGray()` that
  comes without a push of its own. With `nullptr`: nothing; the next push writes the whole buffer anyway.
- **Async:** `displayStart()` queues the push and returns; `displayFinish()` waits. The yield inside
  the start is load-bearing; see the T5S3 doc.

### What a grayscale pass leaves behind

After an AA pass on page N the glass is page N plus grey at every AA edge. What each driver believes
after the cleanup:

| Controller | Baseline after cleanup | Remembers the grey? |
|---|---|---|
| UC8253 | DTM1 = DTM2 = B/W page N | Yes: `_grayOnGlass` |
| UC8279d | DTM1 = DTM2 = B/W page N | **No** |
| SSD1677 | RED = B/W page N | **No.** Its sleep cover is still safe: the absolute pass has no base push. |
| UC8179 | both planes = B/W page N, from `_grayBase` | Yes: `_redriveAfterGray`, the next FAST is the XTF_PRE_BW_MID transition |
| UC8279 X4 | DTM1 = B/W page N | Yes: `_redriveAfterGray`, the next FAST seeds OLD = ~target |
| SQUID | next frame = B/W page N | Yes: its image of the glass holds the greys, and the next push drives them from there |
| LGFX | canvas = B/W page N | LovyanGFX knows what it pushed; the host canvas does not |

Whether a missing memory shows depends on whether the next push's waveform moves a grey pixel to its
rail. On UC8253 one `_half` clears it and the differential `_aa_pre_bw_mid` does not (X3,
2026-09-23); that is why `_grayOnGlass` forces the clean branch.

### Cross-controller facts

- `prev` is consumed by the SSD1677 and the Murphy's UC8253 only.
- HALF is a different waveform on each controller: single-pass target drive (UC8253), GC diff against
  the real old frame (UC8279d), BYPASS_RED absolute (SSD1677), charge scrub (UC8179), invert-seed
  scrub (UC8279 X4), GC16 on every pixel (T5S3). A fix tuned on one does not carry over by mode name.
- `cleanupGrayscaleBuffers(nullptr)` means "no baseline, take a clean sync on the next push"
  everywhere, implemented differently: UC8253 drops `_redRamSynced`; UC8279d sets
  `_forceFullSyncNext`; UC8179 and UC8279 X4 set `_needFullClear`; SSD1677 leaves `_inGrayscaleMode`
  set so the next FAST becomes HALF; SQUID and LGFX compose the whole frame anew on the next push. The SE0400's
  `Ssd2677Driver` keeps an old plane of its own (`_old`), and its `nullptr` cleanup only finishes an
  owed text page; the Murphy's `Uc8253MurphyDriver` has the base no-op. Only `test_pro.cpp` checks
  the contract, for `Uc8279X4Driver`.
- `displayGrayBuffer()` hands every driver the write buffer, which holds the last plane at that point.
  SSD1677, UC8253 and UC8279d ignore it; UC8179 and UC8279 X4 use `_grayBase`; SQUID and LGFX put
  the planes on the frame they keep.
  `HalDisplay::displayGrayBuffer()` still copies the displayed frame into the write buffer first, on
  LGFX only.
- `GfxRenderer::beginAbsoluteGrayPass()` consumes a pending refresh override (for example the HALF the
  reader arms on exit) and hands it to the driver as the base mode.
- The facade's `_redRamSynced` (`isRedRamSynced()`) is advisory and means something only for the
  SSD1677; it is always false on the X3. The `redSynced=` field in `[FBUF]` log lines is this flag
  and prints `n/a` on the X3. It says nothing about any driver's own flags.

---

## 5. Lending the secondary

There are three ways to get framebuffer memory back. Prefer the first.

| | Borrow (`borrowSecondaryBuffer` / `returnSecondaryBuffer`) | Release (`releaseSecondaryBuffer` / `reallocSecondaryBuffer`) |
|---|---|---|
| The block | stays owned by the display; handed out as scratch (callers wrap it in a `BuildArena`) | freed to the heap |
| Getting it back | cannot fail | realloc can fail on a fragmented heap |
| Write buffer on entry | untouched: the frame from before the last refresh | `HalDisplay` copies the displayed frame in first |
| Pending refresh | drained | drained |
| On return | secondary seeded from the write buffer; one-shot RED handling armed | same |

The third way, releasing **both** buffers, is only for sessions that end in a reboot (Scenario 2).

The S3 boards never release (`HalCapabilities::keepsSecondaryBuffer()`: `HalDisplay` refuses the release). A borrow
there hands out a dedicated PSRAM block instead (`HalDisplay::lendsPsramArena()`), and the display stays
double-buffered. Callers see the same contract: `hasSecondaryBuffer()` is false while the block is out, so the
reader's recovery gives it back, while `keepsPreviousFrame()` stays true because the display's own buffer is still
there.

Borrowers today: Home cover loading, the Library's titles, covers and book-index build
(`FileBrowserActivity`), the font selector's previews (`FontSelectionActivity`), the word screen's
dictzip lookups (`DictionaryWordSelectActivity`), first-open indexing
in `ReaderActivity`, the reader's Background-B and Background-C builds, the blocking build when it can
lend, the reader's image warm and image lane, and the image-header walk. Releasers:
`trimMemoryForNetworkSession()` (network sessions, which reboot), `SerialTransferActivity` under low
heap, `SleepActivity` (cover and custom screens), and the reader's blocking section build when nothing
can be lent or a Background-C build failed. The full list, with the reasons, is in
[memory-allocation-strategy.md](memory-allocation-strategy.md) §9.1.

### The standing lend

A borrow lasts for one piece of work. A standing lend (`HalDisplay::lendSecondaryBufferStanding()`, the rules in
`lib/hal/StandingLend.h`) lasts until something else needs the block. Its holder keeps a heap of its own in the block
and gives it a callback that stops what lives there and ends the lend. The C3's Bluetooth LE radio holds one while a
book or the Bluetooth Remote screen is open (`src/BleRadio.cpp`, step 7 of
[future_work/ble-keyboards.md](future_work/ble-keyboards.md)).

- **Borrowers that can do without the block are left alone.** `borrowSecondaryBuffer()` returns nullptr while the lend
  stands, as it does while any lend is out. That covers Background-B's look-ahead page and a render's `ScratchLend`
  scratch, which falls back to the heap.
- **Code that cannot do without it asks first,** with `reclaimSecondaryBuffer()`, which calls the holder's callback.
  `releaseSecondaryBuffer()` and `reallocSecondaryBuffer()` ask on their own. The reader asks when a section is to be
  built, before it chooses how (Background-C needs the buffer home; without it the X3 built the chapter blocking), and
  `compileSectionCache()` again for the builds that come another way, and `SecondTry::memoryNow()` before the build
  behind the page. First-open indexing in `ReaderActivity`, the
  Wi-Fi memory trim and `SleepActivity` ask before they check `hasSecondaryBuffer()`. The build, Background-C, the
  release and the realloc are where the X3 experiment (E3 in the plan) had its radio step aside; in its soak every
  build got the block. The indexing, the trim and the sleep screen need it for the same reason and were not part of
  that soak.
- **`returnSecondaryBuffer()` never ends a standing lend.** It returns false and logs. The block is the holder's heap
  until its callback has stopped what lives there; handing it to the display early would let the next frame overwrite
  a live heap. That was the hazard in `trimMemoryForNetworkSession()`, which returns any lent block before it trims.
- **The callback runs on the task that needs the block,** the render task or the loop task, outside the display's bus
  lock. It must not wait for that task, and it calls `endStandingLend()` before it returns. When it keeps the block (its
  stop failed), `reclaimSecondaryBuffer()` returns false, a release or realloc fails, and the block is not touched.
- **The holder treats the lend as a borrow** around it: put the frame on the panel in the write buffer with
  `activityManager.ensureWriteBufferShowsPanel()` (under the render lock, as the screenshot does), and see to RED and
  single-buffer FAST as in Scenario 1 below. The routine asks the reader first: its next page is pre-rendered into
  the write buffer, the display's copy overwrites it, and a pre-render still marked ready is what the next forward
  turn would show, the page already on screen. A lend taken from outside the reader (the radio, `CMD:LEND`)
  cannot clear that mark itself; the reader's hook drops it, and draws its page again where the copy is not there.
- **And when it ends the lend for its own reasons,** the hook again first. The display seeds the returned block from
  the write buffer, and the reader pre-renders its next page there while the block is away, so the block would come
  home holding that page as the frame on the panel: with the radio on, Quick Resume saved the next page as the wake's
  frame (the sleep stops the radio before it draws). A reclaim needs no hook: its caller takes the block next and sees
  to its own frames (`PoolHome` in `src/BleRadio.cpp`).
- **Not on the boards that keep their secondary** (`HalCapabilities::keepsSecondaryBuffer()`): the call returns
  nullptr there. Those boards have PSRAM for such a heap, and their borrow lends the arena.

`CMD:LEND` in the serial test API holds a standing lend to try this ([serial-test-api.md](serial-test-api.md)).

### Scenario 1 — a temporary lend while the screen stays live

1. Hold the render lock.
2. If you will draw on top of the current screen while the block is out, call
   `syncWriteBufferFromDisplayed()` first. A borrow does not seed the write buffer.
3. On a non-X3 board call `syncRedRamFromFrameBuffer()` while `frameBufferActive` still holds the
   displayed frame. On the SSD1677 this writes it into RED; elsewhere it does nothing.
4. Borrow (or release).
5. If FAST refreshes will happen during the window, call `setSingleBufferFastDiff(true)`. Without it
   every FAST on a non-X3 board becomes HALF.
6. Do the work. B/W refreshes work; anti-aliasing does not (the reader turns AA off while
   `hasSecondaryBuffer()` is false). Each FAST leaves its frame in RED for the next one: a blocking one
   when it returns, a deferred one (`triggerDisplay()`) at `completeDisplay()`, from the write buffer, so
   draw nothing into it until then. Before freeink-sdk 334b512 the deferred one left RED alone and the
   next FAST diffed against the frame before, which stacked a build-through's pages on the X4 (#1067).
7. Return (or realloc), then `setSingleBufferFastDiff(false)`. No reseed is needed: the return arms a
   one-shot (`_redBaselineAuthoritative`), so the next full-frame FAST diffs against the RED plane the
   SSD1677 kept rather than against the unproven seed. A gray pass between the return and that FAST
   breaks this: its cleanup (`cleanupGrayscaleWithPreviousBuffer()`) writes the secondary, now the
   write buffer's copy, into RED. After a refresh with the secondary in place the write buffer holds the
   frame from two refreshes ago, so a lend before a page's deferred gray pass needs the frame on
   screen in the write buffer even though it draws nothing: on the X4 the page a chapter build left on
   screen otherwise took the Indexing popup over the page before into RED, and the next page went out
   over both (#1067). That lend is a `ScratchLend` that keeps the page on glass (below).

`ScratchLend` (`lib/GfxRenderer/ScratchLend.h`) does steps 2 to 4 and 7 for a lend whose block is
scratch, and says what the host keeps meanwhile (`HalDisplay::lendScratch`, freeink-sdk #27):

- `Keeps::PageStaysOnGlass`: the frame on screen stays and nothing draws until the return. Where the
  secondary holds that frame, the display lends the older buffer and keeps the frame on screen as the
  framebuffer, so the return seeds the secondary with it: no copy. `getFrameBuffer()` moves, and
  `GfxRenderer` follows.
- `Keeps::FrameBeingDrawn`: the write buffer holds a frame being drawn or a pre-render, and keeps it.

Either way the display writes the frame on screen into RED first, where a FAST reads RED and RED does
not hold that frame (`oldPlaneCurrent()`, never with RAM ping-pong on): the caller seeds nothing. Step 5
is still the caller's.

Background-B's borrow seeds RED while the secondary still holds the frame on screen
(`BuildThroughGate::seedsRed`), and every render takes the block back first
(`recoverSecondaryBufferIfNeeded()`), except in a build-through (`BG_BUILD_THROUGH_PAGES`): there B keeps
the block, single-buffer FAST is on, and the reader's pages run as in step 6.

### Scenario 2 — releasing both buffers before a reboot

`GfxRenderer::releaseFrameBuffers()` frees both buffers; the web server calls it after painting its
QR screen. The panel keeps showing its last image. No display call may follow until the device
reboots; `displayBuffer()` rejects a flush while the pointer is null. `releaseBuffers()` refuses while
the secondary is lent, which is why `trimMemoryForNetworkSession()` returns a lent block first.
`releaseFrameBuffersWithScratch()` installs a caller-owned scratch block as the write target, for the
reader's pre-reboot image warm pass.

Deep sleep: `SleepActivity` releases the secondary for cover and custom screens and never reallocs;
waking resets the chip. Quick Resume saves `getFrameBuffer()` to the SD card after the sleep screen
(`saveSleepFrameBuffer()`). Any other sleep screen, sleeping from the reader, saves the page on the glass before
the sleep screen draws (`saveWakePage()`: synced from the secondary while `secondaryHoldsFrameOnScreen()`, where
`HalDisplay::cardReadableDuringRefresh()`). It does so before the plugin events are sent, whose notices go over the
page; the S3 boards then put the page back for the screens drawn over it, Overlay and Quick Resume
(`PageUnderNotices`). On wake `loadSleepFrameBuffer()` loads either and pushes it with HALF, started without
waiting where the card can be read meanwhile: the book opens during the waveform, and the reader's first refresh
finishes it. That refresh is a FAST over the page on every board: the wake's HALF pays the refresh debt off, so
the reader's first frame owes no clean although it follows an activity change
([activity-manager.md](activity-manager.md), "Refresh hygiene").

### Code patterns

**Pattern 1a — release, keep FAST during the window** (`trimMemoryForNetworkSession()`,
`SerialTransferActivity`):

```cpp
renderer.syncRedRamFromFrameBuffer();  // while the secondary holds the panel
if (renderer.releaseSecondaryBuffer()) renderer.setSingleBufferFastDiff(true);
// ... heap-hungry work; B/W refreshes stay FAST ...
renderer.reallocSecondaryBuffer();           // skip when the session reboots
renderer.setSingleBufferFastDiff(false);
```

`syncRedRamFromFrameBuffer()` is safe on every panel: where a FAST refresh needs no host frame
(`fastRefreshNeedsHostFrame()` false, the X3) there is no RED to seed and it returns at once.

**Pattern 1b — borrow as an arena** (`HomeActivity`, `FileBrowserActivity`, `FontSelectionActivity`,
`ReaderActivity`, `DictionaryWordSelectActivity`):

```cpp
renderer.syncWriteBufferFromDisplayed();     // only if you will draw over the current screen
renderer.syncRedRamFromFrameBuffer();
size_t size = 0;
if (uint8_t* block = renderer.borrowSecondaryBuffer(&size)) {
  renderer.setSingleBufferFastDiff(true);
  // ... BuildArena arena(block, size); work ...
  // destroy everything allocated in the arena before the block goes back
  renderer.returnSecondaryBuffer();          // cannot fail
  renderer.setSingleBufferFastDiff(false);
}
```

**Pattern 2 — release both before a reboot** (web server):

```cpp
renderer.displayBuffer();        // the last frame this session shows
renderer.releaseFrameBuffers();  // no display call until the reboot
```

### Refresh-mode downgrade while the secondary is away

`FreeInkDisplay::resolveReleasedMode()` decides what a FAST request means:

| State | A FAST request becomes |
|---|---|
| Secondary resident | FAST |
| Away, opt-in off, X3 | FAST (the baseline is in DTM1) |
| Away, X4 SSD1677 with RAM ping-pong on, RED current | FAST (the controller keeps RED) |
| Away, opt-in off, any other board | **HALF** |
| Away, `setSingleBufferFastDiff(true)` | FAST, diffing against what the controller kept |

The rule keys on `PanelSel::X4`, and every board that is not an X3 reads as `X4`, including the
UC8179, UC8279, T5S3 and SE0400 (Picco) panels, which keep their own baseline and would not need it.
The S3 boards never reach it (they keep the secondary), so it bites the C3 X4 units with a UC8179 or
UC8279. On an X4 (SSD1677) a downgraded FAST took ~1755 ms against ~476 ms (2026-08-19). Ask the display for this
state (`hasSecondaryBuffer()`, `isRedRamSynced()`); do not mirror it in a HAL flag, because after a
failed realloc the copy and the truth diverge.

---

## 6. API reference

On `FreeInkDisplay`, forwarded by `HalDisplay` and `GfxRenderer` unless noted.

| Method | Notes |
|---|---|
| `borrowSecondaryBuffer(size_t*)` / `returnSecondaryBuffer()` | Lend the block without freeing it. Return cannot fail. |
| `lendSecondaryBufferStanding(size_t*, reclaim)` / `endStandingLend()` / `reclaimSecondaryBuffer()` / `standingLendHeld()` (`HalDisplay`, `GfxRenderer`) | The standing lend above. `returnSecondaryBuffer()` refuses while one is out. |
| `releaseSecondaryBuffer()` / `reallocSecondaryBuffer()` | Free and reallocate. Realloc returns false on OOM. `HalDisplay`'s release copies the displayed frame into the write buffer first and logs a double release. |
| `hasSecondaryBuffer()` | `frameBufferActive != nullptr`. False both when lent and when released, and on an S3 while its PSRAM block is lent. |
| `keepsPreviousFrame()` (`HalDisplay`, `GfxRenderer`) | The display still holds its previous frame: true during an S3 PSRAM-block lend, where `hasSecondaryBuffer()` is false. |
| `secondaryHoldsFrameOnScreen()` | The secondary holds the frame on the glass (I1 above). False after a return, a realloc, a window, a canvas push, a mask or an inversion. |
| `syncWriteBufferFromDisplayed()` (`GfxRenderer`) | Copy the secondary into the write buffer (`syncWriteBufferFromActive()`), whether or not it holds the frame on the panel. No-op while the secondary is away. |
| `restoreDisplayedFrame()` (`HalDisplay`, `GfxRenderer`) | Copy the frame on the panel into the write buffer and return true, only where the display tracks which frame that is (`displayedFrame()`). Otherwise nothing, and false. For draws over the panel; screens go through `ActivityManager::ensureWriteBufferShowsPanel()`. |
| `syncRedRamFromFrameBuffer()` | Seed the SSD1677's RED from the displayed frame. No-op on the X3 and on drivers without `seedPreviousFrame()`. |
| `setSingleBufferFastDiff(bool)` | Keep FAST while the secondary is away. |
| `cleanupGrayscaleWithPreviousBuffer()` | Tail of every plane pass: hands the driver `frameBufferActive` as the baseline and copies it back into the write buffer. With the secondary away the driver is told there is no baseline. |
| `releaseFrameBuffers()` / `releaseFrameBuffersWithScratch()` (`GfxRenderer`) | Free both buffers. A reboot must follow. |

There is no public way to tell a lent secondary from a released one on a C3; `_secondaryLent` is private.

---

## 7. Common mistakes

**Freeing `frameBuffer0` or `frameBuffer1` directly.** `swapBuffers()` changes which slot is the write
target. Always go through the API.

**A FAST refresh with the secondary away and no opt-in.** On every board but the X3 it silently
becomes HALF. Call `setSingleBufferFastDiff(true)` when FAST updates are needed during the window.

**Leaving `setSingleBufferFastDiff` on after the return.** Turn it off once the secondary is back.

**Any display call after `releaseFrameBuffers()`.** It is terminal until the reboot.

**Treating a borrowed and a released secondary as the same state.** `hasSecondaryBuffer()` is false in
both. A release seeds the write buffer with the displayed frame; a borrow does not, so the write buffer
then holds the frame from before the last refresh, and `syncWriteBufferFromDisplayed()` cannot rescue
it. Treat "no secondary" conservatively; `ActivityManager::showBusyIndicator()` skips in both cases for
this reason (and, by the code, also during an S3 PSRAM-block lend, where `keepsPreviousFrame()` is true).

**Expecting a grayscale cleanup to restore the write buffer while the secondary is away.** It cannot:
the plane stays in the write buffer, and the driver takes a clean sync on its next push.

**Assuming `displayWindow()` updates `frameBufferActive`.** It does not swap, so after a windowed
refresh the host copy still holds the old content for that rectangle, and the next FAST can leave
those pixels as the window left them. The facade drops its frame-on-screen flag on a window
(`secondaryHoldsFrameOnScreen()` false). Three drivers implement a window: the SSD1677 and PaperMono
ones return silently when x or width is not byte-aligned, and `Uc8279X4Driver` refreshes the whole
panel with FAST then, and also when its differential baseline is not valid. The rest inherit the
base, a whole-panel FAST. Nothing calls `GfxRenderer::displayWindow()` today.

**Reading `redSynced=` in `[FBUF]` lines as a driver fact.** It is the facade's SSD1677 flag.
