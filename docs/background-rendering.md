# Background work in the EPUB reader (A / B / C)

How the reader hides latency behind three cooperative background mechanisms. This is the
**current-state reference**. Code is in `src/activities/reader/EpubReaderActivity.cpp` unless named
otherwise.

For the memory model these mechanisms operate under — the borrow-vs-release distinction in
particular, which is what shapes B's and C's gates — see
[memory-allocation-strategy.md](memory-allocation-strategy.md). For what the borrowed buffer holds
and what lending it does to the display, see
[secondary-buffer-management.md](secondary-buffer-management.md). For the priority order all of
this follows (the complete page, then its pictures, then the rest), its rules and what each panel
controller needs from the framebuffers, see
[design/reader-priority-scheme.md](design/reader-priority-scheme.md).

## Task model

Two FreeRTOS tasks, serialised by one `RenderLock` (the `renderingMutex`):

- **Render task** (`ActivityManager::renderTaskLoop`) — the *only* task that draws. It is
  notification-driven: it takes the `RenderLock`, calls `Activity::render()`, releases the lock,
  and waits for the next `requestUpdate()`. `render()` dispatches to one pass per call via
  `classifyRenderPass()`, checked in this order: `FinishedBook`, `SectionBuilding`,
  `BufferDisplay`, `PreRender`, `BuildSection`, `Normal`.
- **Loop task** (the main Arduino `loopTask`) — input handling, plus idle-time background work
  via `serviceBackgroundWork()` when no input/page-turn is pending.

`renderContents()` releases the lock *before* the (blocking) e-ink waveform wait, so the loop
task gets the CPU during the ~0.5 s refresh — that window is when background work actually runs.

**Loop-task reads of render-owned state.** `section`, and the metadata cache inside `epub`, belong
to whichever task holds the lock; the render task replaces `section` under it. Loop-task code
therefore reads them only with the lock held. The background steps (`runDeferredGrayscalePass()`,
`stepBackgroundSectionBuild()`) skip the tick while `RenderLock::peek()` reports the mutex held, then
take it blocking. The build slices of C start through `ReaderBuildSlice::run`, which tries the lock
after the peek and skips the tick when a pass took it in between. Code that must never wait uses `RenderLock(RenderLock::Mode::Try)` and checks `ownsLock()`. A Try answers "is the mutex free", not
"is a pass in flight": it can succeed during the waveform window above.

- `skipLoopDelay()` / `preventAutoSleep()`, polled by `main.cpp` every loop, read the build state
  through `refreshLoopHints()`. It caches the last reading taken under a try-lock and keeps it
  while a pass holds the lock. `skipLoopDelay()` is true while C or B is building,
  `preventAutoSleep()` while C is. A `Blocking` build runs whole inside one locked pass, so the
  hints keep their pre-pass reading through it, and such a build does not hold off auto-sleep.
- `shouldSkipPeriodicUpdate()` (the clock-minute status-bar tick, polled by `ActivityManager::loop()`)
  answers "don't skip" when the lock is busy: at worst one redundant status refresh.
- KOReader auto-sync (`serviceAutoSync()`, `EpubReaderAutoSync.cpp`) skips the tick when the lock
  is busy.

## The three mechanisms at a glance

| | What it hides | Runs on | Secondary buffer | When |
|---|---|---|---|---|
| **A** — next-page pre-render | per-page-turn render compute (~90 ms) | render task (`PreRender` pass) | resident | next page needs no image decode & heap ok |
| **B** — next-section pre-build | the "Indexing…" parse when you cross a chapter | loop task | **borrowed** as a build arena; B waits when there is none to lend | idle, lookahead window, reader settled |
| **C** — current-section build | the freeze when you *land* on an uncached section | loop task (build) + render task (draw only) | **borrowed**; released only when there is none to lend | on entry to an uncached section |

A and B are *look-ahead* for a section that's already on screen. C is for the section you just
navigated to and have nothing to read yet — so it has the highest priority.

## Priority — `serviceBackgroundWork()`

```
runDeferredGrayscalePass();                   // 1. AA of the page just shown (visible quality)
if (pendingGrayscale_.active) return;         //    AA still owed → nothing else runs
if (serviceBuildThroughGray()) return;        //    gray for a page left BW by a build-through
if (section && section->hasActiveBuild()) {   // 2. the page on screen's gray and images, then Background C
  if (!InputFirst::mayRunSlice(chapterWork(askedPageDrawn), press)) return;
  if (saveChangedStars()) return;             //    a star made or removed meanwhile goes to the card
  if (!askBuildPageGray() && !stepImageLaneDuringBuild()) stepCurrentSectionBuild(work, press);
  return;
}
if (!InputFirst::mayRunSlice(LookAhead, press)) return;
if (stepGlyphStoreRoom()) return;             // 3. room in the TrueType glyph store
if (saveChangedStars()) return;               // 4. a star made or removed goes to the card (below)
if (stepStarredPages()) return;               // 5. starred pages' upkeep (below)
stepBackgroundSectionBuild();                 // 6. Background A re-arm, the image lane, then Background B
```

Rationale: deferred AA finishes the current page's quality; **C** unblocks reading (you can't
read until it produces pages); **A**, the image lane and **B** are speculative look-ahead that only
matter once the current page/section is settled. Of those, the pictures a few pages ahead come
before a chapter fifty pages away: the image lane runs before B, and B takes the secondary buffer only
once the lane has nothing left to decode (`LaneBeforeBuild.h`, see the image lane below).

**Input first** (`InputFirst.h`): `loop()` gets here on every pass that found no input *event*, and a press is no
event until it is released and read. While one is on its way (an edge the loop has not taken in, a button held, a
release waiting out its double-press window) steps 3 to 6 do not run. Each slice of B's build held the loop for 40 ms
and a parse chunk, so the press was read three to four slices late: on the X4 the turn was seen 363 ms after the press
with B building, against 111 ms without (2026-11-16), and the build those slices fed was thrown away by the turn. C
slices through a press while the page the reader asked for is not drawn yet (it may be one C has not laid out), and
is held like B once that page is up: a key held on a page pauses the layout of the pages behind it. While a press
holds the slices, `skipLoopDelay()` is false, so the loop reads the key at its usual 10 ms instead of spinning. X3,
the test API's press 0.6 s after a cold open's first page: turn seen after 374-446 ms before, 265-274 ms held
(2026-11-17); what remains over the 110 ms of an idle reader is two slices that run before the key's edge reaches
the loop. The slices themselves: 40 ms and the parse chunk that crosses them, 58 ms on average, 3 to 6 in 105 over
100 ms, 184 ms the longest.

**Starred pages** (`stepStarredPages()`, `StarAnchoring`): a star keeps the KOReader XPath of its page's first text,
that text's visible-text offset with the section format it was counted under, and the layout its page number was
counted in. Once the chapter on screen is complete, its stars counted in another layout move onto the page holding
their text: by the offset, with no parse, while the format stands; else by resolving the XPath, which counts the
offset again. A new bookmark's text gets its XPath once, in the session it is made; so does an older bookmark's (one from firmware
before the anchors), the first time its chapter is shown complete, its page taken as counted in that layout. A parse is one pass over the chapter by
the KOReader sync's mappers, which cannot be aborted: the step waits for what the glyph-store step waits for (the
look-ahead gates and `BG_BUILD_BORROW_QUIET_MS` since the last page landed) and for no gesture in flight, parses at
most once a tick, and does it in the lent secondary framebuffer, never on the heap. A star-marker change found while
input waits is redrawn only once input is idle and the page is still on screen (`starMarkerRedraw_`). A jump goes by
the offset; without one it resolves the XPath on the spot. Each parse logs `STAR` at INF with its time.

The bookmarks are on the card and nowhere else (`BookmarkStore`): in memory there is the star set or taken off last,
until it is saved, and the numbers of up to 128 starred pages around the one on screen. So a step that has something to
move walks through `bookmarks.bin` and writes it anew, once for all stars of the chapter whose offset is known
(`settleSome()`) and once for each parse. Finding their pages stops after 500 ms and leaves the rest for the next step;
writing the file comes on top of that (600 bookmarks 155 ms together, 5,000 about 1.1 s, on the Murphy). A star whose
text is on no page of the chapter costs no file and holds up no other. A step with nothing to move reads the file once
per chapter shown.

A star set or taken off is written one step before (`saveChangedStars()`), without the quiet period, and between two
slices of the chapter's own layout too, which can take minutes (`LookAheadGate::StarSave`: all look-ahead waits for the
end of that layout, a save does not; one refused beside it is tried once more after it). It used to wait for the book to
close, and a restart, a crash or an empty battery took every star of the session. The same step writes a damaged
`bookmarks.bin` anew ([file-formats.md](file-formats.md#per-book)). A restart and a screen opened over the reader save it
too (`saveStateForRestart()`, `settleForScreen()`), because neither is sure to pass `onExit()`. A save the card refuses
is told on the screen, is due again only with the next change (`BookmarkStore::isSaveDue()`), and is tried once more when
the book closes. The list of all books' bookmarks (`global_bookmarks.bin`) follows at the close. Until then a note names the book (`bookmarks-due.bin`, `GlobalBookmarkIndex::noteChange()`): after a crash or an empty
battery the list takes the book's bookmarks at its first use.

Accepted: one slower page turn per relayout. When a star settles onto the page on screen, or off it, the reader redraws
that page for the status bar's star. If that redraw has already started when a turn is pressed, the turn waits for its
refresh: +0.4-0.5 s on the Picco (2 of 4 trials), once per relayout and only when a bookmark lands on the page on
screen. It is one of the two redraws that break rule R7 of
[design/reader-priority-scheme.md](design/reader-priority-scheme.md) (a complete page is not drawn again for class 3
reasons).

---

## A — next-page pre-render

Renders the *next* logical page into the inactive framebuffer so a forward turn is a near-instant
`BufferDisplay` instead of a fresh render.

- **Scheduled** after every page display: `renderContents()` and `renderBufferDisplayPass()` set
  `pendingPreRender` and `requestUpdate()` (while a deferred AA is owed, `runDeferredGrayscalePass()`
  makes the request once the AA has run; see the ordering below). **Re-armed** once per
  `(spine, page)` by `stepBackgroundSectionBuild()` after the deferred-AA frees its memory, and once
  more by the image lane (`warmPageForImageLane()`) when it finishes warming the page after the one
  on screen (the earlier attempts skipped it for its uncached images). Both re-arms key on the page
  actually on screen (`lastRenderedSpineIndex_` / `lastRenderedPageIndex_`), never on `currentPage`:
  a navigation dispatched from `main.cpp` moves `currentPage` before its render runs, and arming
  then would turn that render into a `PreRender` pass that never shows the new page. For the same
  reason neither arms while a redraw of the page on screen is asked for and not drawn (Refresh Screen,
  the panel at rest): `PreRenderGate::mayArm()`.
- **Runs** as the `PreRender` pass (`renderPreRenderPass`) on the render task.
- **Gate:** free heap ≥ the floor `PreRenderGate.h` derives from what the passes cost: a 21 KB trough
  plus half again the most a pass cost in the book (13 KB until one is measured), and while the page
  drawn last drew TrueType glyphs the store did not hold yet, at least the most a pass with such
  misses cost; an image page only once **every image replays from
  its pixel cache**: `.1bit.pxc` always (`.bw.pxc` under Images: Black & White), plus `.bayer.pxc`
  wherever AA replays it (AA on and the secondary buffer resident, the image lane's `warmGrayscale`
  rule). The image lane has usually
  written them pages ahead. The pass never decodes — that is seconds, unabortable, under the render
  lock. Image pages are not pre-rendered on a single-push panel (`supportsGrayFrame()`, T5S3): its
  capture rides the glyph blit and records no image greys. A refusal logs `PreRender skipped: ...`
  at DBG.
  No pre-render while B is building through page turns (see B). It never crosses a section
  boundary: a chapter's first page always renders fresh (open, see
  [future_work/display-and-refresh.md](future_work/display-and-refresh.md)).
- **Incomplete draws:** the draw runs under `ImageBlock::PlaceholderOnlyScope`, which counts the
  placeholders it draws: a cache that exists can still fail to replay (a stale one is deleted on
  read, a width mismatch is refused), and the draw then shows a placeholder instead of decoding. A
  page with any placeholder, or with glyphs the font decompressor dropped for lack of memory, is
  marked `incomplete`. It keeps `ready` (the framebuffer does hold it) but is never shown: the turn
  (`pageTurn()`) renders that page fresh.
- **Display:** a forward turn onto the pre-rendered page sets `usePreRenderedBuffer`, and the
  `BufferDisplay` pass (`renderBufferDisplayPass()` → `displayPreRenderedPage()`) draws the live
  status bar over it and flushes it. AA then replays the text planes plus the images' grey levels
  (`renderImagesFromGrayscaleCache`); on a single-push panel the planes the pre-render staged go
  out with the flush instead. It does the image-page bookkeeping a fresh render does: clears
  `pageHasPlaceholders` and arms `pendingHalfRefreshAfterImagePage` when the page has images (see
  the refresh notes under "On X3 specifically").
- **Note on X3:** a page turn is *waveform-bound* (~0.5 s), so A only saves the ~90 ms of
  prewarm+BW compute. Its benefit is modest on X3; the panel, not the CPU, sets page-turn speed.
  With a book's fonts loaded the X3 now clears the floor on every turn (2026-10-19, spec 8.3 of
  [the TTF design](superpowers/specs/2026-10-13-ttf-fonts-design.md)): about 60-75 ms a turn, the
  pass's render, and 0.3-0.9 s on a CJK page.

### Ordering: the deferred AA pass runs before the pre-render

On the deferred-AA path, A is re-armed only *after* the AA pass has freed its memory, because the
planes and the pre-rendered page compete for the same heap. A quick turn inside the AA window
therefore pays a full render. The measured cost and the candidate reordering are in
[future_work/display-and-refresh.md](future_work/display-and-refresh.md) under "Pre-render before the
deferred AA pass".

## Image lane — pixel caches ahead of the reader

Decodes the images of the next few pages into their `.pxc` pixel caches between page turns, so the
turn that reaches them replays a cache instead of running a 1-4 s decode, and A can pre-render
them. `stepImageWarmLocked()`, called from `stepBackgroundSectionBuild()` after A's re-arm and
before B; one page per tick.

- **Window:** the page on screen, then the next `kImageWarmLookahead` (5) pages, continuing into the
  next section's first pages when that section's cache exists (not a CSS-fallback cache, which the
  reader rebuilds on entry). A window found clean is remembered (`imageWarmCleanSpine_` /
  `imageWarmCleanPage_`) until the position moves or B completes a section the window reaches into.
- **A picture that will not decode:** the reader keeps the hashes of the pictures whose decode failed
  for the file's own fault this session (`imageDecodeFailures_`, `DecodeFailures`: 8 x 4 B, cleared in
  `onExit`, nothing on the card). `ImageBlock::render` draws such a picture's frame without decoding it,
  in the foreground render; the lane, which draws nothing, skips the decode (also the gray8 warm). A card error, a refusal for memory and a preemption
  are not failures of the file and are decoded again. This is apart from `imageWarmMisses_`, which
  bounds the lane's tries per page.
- **Gates:** no C build active; a secondary buffer to lend, or B holding it (below); no queued input
  and no gesture in flight; `IMAGE_LANE_SETTLE_MS` (300 ms) since the last turn, the last page on
  screen, or the last preempted decode. The scheduler already runs nothing while the deferred AA is
  owed.
- **A key during it:** the lane holds the render lock for the whole page, so a key waits until it ends. The JPEG and
  GIF decoders ask for one as they go and stop midway; the PNG decoder does not. The lane also asks before each decode
  (`Page::warmImageCaches()`, `stopForInput`), so a key waits for one PNG at most, not for the page's. What is left is
  decoded after the next settle. A page being drawn decodes all its pictures: the draw would decode what is missing, on
  the heap.
- **Before B** (`LaneBeforeBuild.h`): the lane reports what it found (`LaneBeforeBuild::Window`), and
  B borrows the buffer only when the lane has looked at the window for the page on screen and found
  nothing to decode (`Clean`), or cannot run at all (`Closed`). While the lane waits for its settle
  or has not looked yet (`Unknown`) B waits too, building through or not. When the lane finds a page
  to decode while B builds in the buffer, B gives the buffer back first (a *yield*,
  `yieldBackgroundBorrowToImages()`): the live build is discarded, its inflated XHTML stays on the
  card, and B starts again once the window is clean. A yield is not one of B's preemptions; B
  allows `LaneBeforeBuild::kMaxYields` (4) per target, shared with the page render's (see B), and
  past them the lane waits for B as it used to. While B holds the buffer the window is looked at as
  its pages will be drawn once the buffer is home, grey caches included.
  Why the lane goes first (#515; X3, Build Through test book, `make_test_font_families.py --build-through`): the
  conflict happened at build-through, not in a mid-chapter B build. With anti-aliasing off B took the buffer on a
  chapter's last pages 0.6 s after the page appeared, before the lane's settle, and the three picture pages decoded
  on the heap beside its build (11,780 and 15,672 B free at the JPEGs' lows, the PNG drawn as a low-memory box). With
  anti-aliasing on, the deferred AA pass delayed B past the lane's settle, so the lane already won. With the lane
  first, the pictures are decoded in the lent buffer before B starts, B builds through without meeting a decode, and
  it still finished the next chapter before the reader reached it (the turn onto the next chapter was a cache hit,
  1.5 s to a settled screen, as before). A page render that decodes in the buffer B gave back reached 32-34 KB free
  at its low.
- **Progress:** B never waits for the lane for long. The window has a few pages, and each one is
  decoded, given up on after `kImageWarmMaxTries`, or, when a press cuts its decode short, decoded by
  the render that shows it, so by a chapter's last page at the latest the lane finds nothing left.
- **Warm:** `warmPageForImageLane()` borrows the secondary buffer as the decoders' scratch and writes
  caches only (`GfxRenderer::ScopedCacheOnlyImageWrites`), so the framebuffer, and a pre-rendered
  page in it, is untouched. It decodes at the offsets the page render uses, because the ordered
  dither baked into a `.pxc` follows screen position. It warms the `.bayer.pxc` too wherever AA
  replays it, and large images whatever the placeholder setting says: once its cache exists an
  image is never a placeholder (`ImageBlock::wouldShowPlaceholder()` checks the cache with a stat
  before it probes the image's size).
- **Preemption and misses:** input, a waiting tap included (`TapStopsJob`), aborts the decode (`CooperativeAbort`); the page is retried after
  the next settle. A JPEG parks instead: its caches keep their finished rows in `.part` files, a checkpoint
  (`ImageBlock::checkpointPath()`) holds the decoder's state, and a resume decodes one band (progressive) or
  `kResumeMinRows` (4) MCU rows (baseline) before it polls again, so a resume always makes progress (#837). A page that comes back incomplete without input (an unsupported or corrupt
  image, a decode refused for heap) gets `kImageWarmMaxTries` (2) attempts per session.
- **After a warm:** if the page on screen showed those images as placeholders, it is redrawn from
  the cache unless input is waiting. If the warmed page is the one after the page on screen, the
  lane arms A (see A, *Scheduled*).

### During a C build — the page on screen

The lane does not stop for C: a page drawn mid-build would keep its placeholder until the whole chapter is laid out. It
is the same `stepImageWarmLocked()`, called between two slices by `stepImageLaneDuringBuild()`, and three things differ:

- **The list** is the page on screen alone, read from the live build (`loadPageFromActiveBuild`), looked at once a page.
- **The scratch** is the lent buffer as ever when it is free. Where C holds it, as an X3 build always does, the lane
  works in what the build leaves free above its cursor (`BuildArena::freeTail`) and is gone before the next slice:
  35,844 of 52,272 B on the X3, which holds the 33 KB inflate ring of an extract and a JPEG's 12 KB work pool in turn.
- **Short of memory** the picture waits for the lane after the build, which has the whole buffer. There is no relief
  step (the build needs its fonts), no coarse picture (nothing would decode it again), no inflate ring on the heap
  (`image_scratch::canWait`: on the X3 that left 5 KB free), and no try counted against the page (`kImageWarmMaxTries`).
  The X3's inflate ring fits the tail with about 2 KB to spare, and a C build is not preempted for a picture.

The redraw comes from the build's own pass (`displayBuildPage`), which draws cached images. Where nothing the decode
needs is on the bus a refresh holds (`HalCapabilities::decodesThroughRefresh`: a native SDMMC card and a PSRAM arena), the
lane does not wait for the refresh that shows the page, a 1.5 s HALF on a new chapter. That shows on the X4 Pro, and
on the Picco since its SE0400 driver defers a refresh (freeink-sdk `Ssd2677Driver::displayStart`): there the chapter
build runs through its first page's refresh as well. The same holds on the Murphy since its UC8253 driver defers
(`Uc8253MurphyDriver::displayStart`): there a 277x390 JPEG on a chapter's first page was decoded and its two caches
written, 0.35 s, inside the 0.97 s HALF waveform that showed the page, which was redrawn with the picture 60 ms after
the waveform's end. The T5S3 does not qualify,
its card being on SPI; with the wait and without it, its lane started 72 and 74 ms after the refresh ended.

| Board | Scratch beside the build | Picture on screen | Chapter built |
|---|---|---|---|
| X4 Pro | PSRAM arena, lent | 5.2 s | 10 s |
| Murphy | PSRAM arena, lent | 5.0 s | 9.6 s |
| X3 | the build's free tail | 4.5 s | 8.0 s |
| T5S3 | PSRAM arena, lent | 8.4 s | 13.9 s |

## B — next-section pre-build (look-ahead)

Builds the **next consecutive** sections' caches during idle so crossing a chapter boundary is a
cache hit, not a blocking parse. `stepBackgroundSectionBuild()`, one bounded slice per idle tick.

- **Lookahead:** a *page budget*, not a spine count — `BG_BUILD_LOOKAHEAD_PAGES` (50) of runway
  ahead of the reading position, counting the current section's unread tail plus the sections
  built so far. Whole spines are built until the budget is covered, so many tiny front-matter
  spines get several built while one big chapter covers it alone. The cursor walks forward as each
  settles and re-anchors on any navigation. A spine item that holds only its chapter's heading
  (HeadingCarry) settles in `Probe` as a section of no pages: the next item's build lays it out.
  Where B, build-through and the image lane mean "the next chapter" they go by
  `nextReadingSpine()`, which steps over such an item.
- **State machine:** `Probe` (cache check; a cached spine settles at once) → `WaitHeap` (gates,
  re-checked at most once a second) → `Building` (`BG_BUILD_BUDGET_MS` = 40 ms slices) → `Settled`.
- **Builds only inside the borrowed secondary buffer.** `beginBackgroundBorrow()` lends the block as
  the build's arena: the parse working set, the inflate ring and the CSS index bump-allocate inside
  it. The block never enters the heap, so returning it cannot fail. There is no heap-backed B: with
  no buffer to lend (a C build holds it, or a release never came back) B waits, and C builds the
  section when the reader arrives. The one exception is the second try below, which may release it.
  - **Gates:** the image lane is done with its window (see the image lane, *Before B*); the reader
    has been settled for `BG_BUILD_BORROW_QUIET_MS` (**1.5 s**), measured from
    the last page reaching the screen (`lastPageOnScreenMs_`), not the last turn; no button edge is
    queued (`CooperativeAbort::shouldAbortLongTask()`); free ≥ `BG_BUILD_BORROW_MIN_FREE_HEAP_BYTES`
    (14 KB, plus `BG_BUILD_RESOLVE_EXTRA_HEAP_BYTES`, currently 0, for a spine that still owes the
    footnote resolve); contig ≥ `BG_BUILD_BORROW_MIN_CONTIG_HEAP_BYTES` (12 KB). The floor only has to
    get a build started: once running, a build protects itself (the parser stops below 9 KB and
    leaves a truncated section, CSS lookups degrade, an image header that does not fit is refused),
    and B discards every such result. 1.5 s is sized against a cheap retry (setup + parse ~950 ms on
    an X3).
  - **Cost:** while B holds the block the reader has no AA (`secondaryBufferDegraded_`). On the X4
    the borrow first seeds RED from the block while it still holds the frame on screen
    (`beginBackgroundBorrow()`, `BuildThroughGate::seedsRed()`, #805); elsewhere it seeds nothing.
    B opts into no single-buffer fast differential: every render takes the block back
    first (`recoverSecondaryBufferIfNeeded()`), so no refresh happens while B holds it. On the C3s,
    where the block is the secondary framebuffer, the turn after a borrow loses its one-pass
    refresh: the block held the frame on screen (open work in
    [future_work/reader-priority-scheme.md](future_work/reader-priority-scheme.md)). For that
    reason a clock-minute status-bar tick waits while B holds the block (`shouldSkipPeriodicUpdate()`
    sets `statusRefreshDeferred_`, and `endBackgroundBorrow()` requests the refresh when the block
    comes back); a page turn still renders at once.
  - **Build-through (X3, X4):** on a chapter's last pages, B's build of the next chapter starts
    without the quiet period and keeps the block across page turns. The window is the page with
    `BG_BUILD_THROUGH_PAGES` (3) pages after it and the pages after that, so the last four
    (`nearChapterEndForBuildThrough()`). If the reader gets to the next chapter first, C adopts the
    live build.
    - *When it happens:* only when the next chapter is not laid out yet once the reader is in the
      window. B starts on it as soon as fewer than `BG_BUILD_LOOKAHEAD_PAGES` (50) pages of runway
      are left and a page has stayed up for the quiet period, so at a steady pace it is cached long
      before and the last pages draw like any other, with AA and a pre-render. It is not cached when
      the reader lands in the window (opens the book there, follows a link or a contents entry,
      jumps there, or the chapter has four pages or fewer), when B lost the chapter to page turns
      earlier in it (*Preemption* below) and retries it here, or when B was held back (the image
      lane first, or a pause after a build that ran short of memory).
    - *What it costs:* a page turned to while the build runs draws in B/W with the normal refresh,
      without AA or a pre-render. A text chapter builds in 1–2 s (X4, 2026-11-17: 31 pages in 1.3 s,
      54 in 2.1 s), so a reader who stays on a page for longer than that turns to none during it:
      the page the build starts on has had its gray, which runs before B (`serviceBackgroundWork()`).
      Turning faster leaves B/W pages, and so does a turn into the window while a quiet-period B
      build is running, which then goes on as a build-through (`recoverSecondaryBufferIfNeeded()`).
      The page still on screen when the block comes back gets its gray then
      (`serviceBuildThroughGray()`, `BuildThroughGate::owedGray()`): the deferred pass over a page of
      text, a redraw for one with pictures, nothing for one with placeholders, which the image lane
      redraws. Before, it stayed B/W until the next turn (X4, 2.53 bench: page 71 of 74, build done
      0.3 s after it went out, next press 1.3 s later). 2026-12-08: the deferred AA 0.4 s after the
      build ended on the X3 and 0.58 s after it on the X4, where the old code drew none.
    - *The panel:* the X3's controller keeps the displayed frame as its own baseline. The X4 diffs
      against RED, so its build-through starts only while RED is still the frame B's borrow seeded,
      and keeps its pages FAST in single-buffer fast differential (`BuildThroughGate`, #805). Not
      where B lends a PSRAM arena: there the display loses no buffer, and a build-through would only
      give up AA and the pre-render.
  - **No decode beside the build:** a page render that finds an image to decode while B keeps the
    buffer (`renderContents()`) has B yield it first, and renders as if B had never held it. It
    used to decode on the heap beside the build (X3, 2026-10-19, anti-aliasing off: a JPEG at
    11,780 B free, a PNG refused its 32 KB ring and drawn as a low-memory box). Past B's yields the
    images are drawn as "indexing" placeholders, and the lane decodes them and redraws the page once
    B is done. With the lane before B these yields are the exception: B builds through only once the
    lane has decoded the pictures of the chapter's last pages.
  - **Preemption:** otherwise a page turn ends the borrow, and `endBackgroundBorrow()` tears the live
    build down *before* handing the block back (the build allocates inside it). The parse is lost,
    but the inflated XHTML from phase (a) stays on the card (`Section::abortSectionBuild()` keys on
    `extractDone`), so the retry is the cheap one. After `BG_BUILD_MAX_PREEMPTIONS` (2) the spine is
    left to C; a next-chapter spine abandoned mid-chapter is retried on the chapter's last pages.
  - **After an abandon the look-ahead stops** (`LookAheadPause.h`): the reader turns faster than a chapter
    builds, so B does not walk on to the spines after it. Each would lose the same race, and every borrow
    that a turn takes back costs that turn its one-pass refresh (X4, a page every 2.5 s: 20 spines abandoned
    and 45 builds thrown away in half a chapter, 43 of 71 turns in two passes). The abandoned spine stays
    the target until the reader pauses or enters another chapter. A pause is a page that stays up longer, by
    the quiet period, than the longest-standing page whose turn took a build of that spine away; the spine
    then has its two attempts again. While it waits B counts as pending for `CMD:IDLE`.
    Neither an overlay opening nor a yield to an image decode counts (`endBackgroundBorrow(false)`):
    they say nothing about whether the parse fits between two turns.
- **The second try of the chapter on screen comes first.** A chapter opened from a cache that has less than the book
  (*A cache that is less than the chapter*, below) shows its page at once, and the build it is due is B's first target
  (`secondTryDue()`, `SecondTry` in `ChapterRebuilds.h`): it took 2.6 to 4.2 s before the page was there (X3,
  2026-12-27), and now the page is there after 1.0 to 1.2 s. On the chapter's last pages the next chapter goes first,
  unless this one is cut short.
  - **Memory:** with the buffer lent, as any B build. *Released* instead, the most memory there is, where the chapter is
    cut short or without the book's style, and where the lent try came out short, on a board that ever releases it
    (`HalCapabilities::keepsSecondaryBuffer()`). Same quiet period, no build-through, and no pre-render beside it: the
    page staged before is given up. A page turn or any other render ends it as it ends a borrow
    (`recoverSecondaryBufferIfNeeded()`): the build goes, the mark in the file is taken back (`Section::takeBackTry()`),
    and the chapter is tried again after the next pause.
  - **The Bluetooth radio's buffer** (C3, a page turner connected) is asked back first (`SecondTry::memoryNow()`): with
    neither the lent buffer nor the room a released one leaves, the try would come to nothing, and a cut chapter would
    count as one that no memory helps. The page turner is away meanwhile, as during any other build the radio steps
    aside for, and comes back by itself.
  - **The buffer may stay away** after a release, when something small lies in the hole. The reader then goes on without
    AA and asks again at each render, as after any build with the buffer released, but does not restart for it in that
    chapter (`noRestartSpine_`): the reader has asked for nothing.
  - **The page does not change under the reader.** A better layout waits beside the file (`heldLayout_`,
    `Section::holdBeside()`) until the next page turn, entry or the way out of the book, and takes its place then
    (`settleHeldLayout()`). The turn goes by the text: to the page of the new layout that begins with what the page on
    screen did not have yet, or ends where it began (`turnIntoNewLayout()`, `NavigationTarget::turnOffPage()`). The
    place is saved by its text as soon as the new layout is there.
    If the card refuses the move, or did not let the file there be read (`Held::stays`: which has more of the book is
    not known then), the chapter is built once more before its page: the file there was may be cut short, and a turn
    past its end would leave the chapter.
  - **A turn off the last page of a chapter cut short,** before the try is through, waits for the build as before: the
    page after it is not there yet.
- **Lean CSS resolver:** every build uses the disk-backed resolver (`setLeanResolve`). The hot-rule
  LRU it gives up cannot hit during a build anyway: the parser memoises on `tag|class|id`, so the
  resolver only sees first occurrences.
- **Discards and pauses:** B aborts as soon as a slice starts skipping CSS lookups or goes without the book's style
  (`Section::activeBuildCssDegraded()`), and discards a finished build that another one can better
  (`ChapterRebuilds::canComeOutBetter()`: cut short for want of memory or by a failed read, CSS-degraded,
  with an image header refused, with a table row demoted or a script unshaped) or whose footnote previews
  are unresolved (`clearCache()`). A chapter that its own markup cuts short is kept, by C too: every build
  ends it at the same place. After such a discard, or a failed build, it pauses until the reader
  enters the next chapter (`backgroundPausedForChapter_`); the foreground or C rebuilds that section
  with more headroom.
- **Adoption:** when you cross into a B section, `buildSection()` adopts `backgroundSection_` — a
  completed build is a cache hit; a still-partial build is finished by C.

## C — current-section build (build-while-you-read)

For the section you just entered that has **no cache** (first open, a jump / TOC / percent target,
a settings/orientation change that invalidated caches, or one B was heap-gated off). Closes the
gap B doesn't cover. The render task **only draws**; the build runs on the loop task.

- **Start:** `buildSection()` detects the cache miss, picks a mode (below), draws the "Indexing"
  popup, kicks off the build so `hasActiveBuild()` is true, and returns — handing off.
- **The Indexing popup** (`IndexingPopupGate.h`): the work it announces starts while it paints, where the card can be
  read during the refresh (a card on its own bus; the X4, the X3 and the T5S3, `refreshLeavesBusToCard`) and the output
  is not inverted. A build that starts with its popup (a released build, or one adopted from Background-B) ships it async and
  slices on the render task until the waveform ends; its lend waits for nothing: the C3s lend the frame not being
  painted (`borrowSecondaryBufferDuringRefresh`; on the X4 RED is seeded from the popup after its finish), the S3s the
  PSRAM arena. The SectionBuilding pass's popup (a resident build's, a turn ahead of the build, a percent target)
  ships async where the loop task's slice can run through it (the S3s with the card on SDMMC, the X4 and the X3
  waiting off the bus) and is waited for as a build page is (`waitForBuildRefreshUnlocked`). The first open indexes through its popup
  on every board. Blocking still: Dark Mode, the T5S3's chapter popup (card traffic beside its waveform not tried
  for a build), `compileSectionCache()`'s
  (the blocking fallback build). The first page of a chapter still
  goes out after the popup's waveform: one refresh at a time. What the overlap buys is the build's head start.

  | n=3, medians, s from the action, before / after | First open: work starts | Page | Chapter laid out |
  |---|---|---|---|
  | X4, cold open | 0.67 / 0.13 | 4.17 / 3.69 | 4.92 / 4.47 |
  | X4, crossing (B's build adopted) | | 1.13 / 1.17 (page out) | 2.36 / 1.93 |
  | X4, percent jump | | 5.32 / 4.82 | 3.49 / 2.99 |
  | X4 Pro, crossing | | 1.86 / 1.83 (page on panel) | 2.61 / 2.05 |
  | X4 Pro, percent jump | | 4.48 / 3.93 | 2.73 / 2.18 |
  | Picco, percent jump | | 2.50 / 2.01 | 1.71 / 1.21 |
  | Murphy (Bitter 8 pt), crossing | | 2.05 / 2.00 (page on panel) | 2.87 / 2.41 |
  | Murphy, percent jump | | 3.92 / 3.47 | 2.57 / 2.12 |
  | TXT, 40 KB, first open: X4 / X4 Pro / Picco / Murphy | | 6.80 / 6.25, 6.22 / 5.72, 3.56 / 3.40, 7.32 / 6.84 | |

  AA off, the 2.53 bench book and profile (the Murphy at its owner's settings). The files the work wrote (book.bin, the
  chapters, the TXT index) are byte-identical to master's on the X4, whose card shares the panel's bus, and the X4 Pro.
- **Build:** `stepCurrentSectionBuild()` on the loop task, 40 ms slices, highest reader-build
  priority. On a newly-written target page it `requestUpdate()`s so the render task draws it.
- **Draw:** the `SectionBuilding` pass (`renderSectionBuildingPass`) shows the requested page from
  the in-progress LUT (`Section::loadPageFromActiveBuild`) or the "Indexing" popup until it's built.
  The page is drawn in BW by `displayBuildPage()` under `ImageBlock::PlaceholderOnlyScope`: an image
  with a pixel cache replays it, any other is drawn as an "indexing" placeholder, so no decode runs
  on the build's heap. The `Normal` render after the build draws the images. Page reads flush the
  writer first so a second handle sees committed bytes.
- **Through the page's refresh:** `displayBuildPage()` starts the refresh, releases the render lock and waits for the
  waveform, and the slices go on meanwhile: the HALF a new chapter opens with is 1.7 s on the X4. Where the card has
  its own bus and the build's arena is PSRAM (`HalCapabilities::decodesThroughRefresh`: the X4 Pro, and the Picco and
  the Murphy since their drivers return from `triggerDisplay` with the waveform running, and the UC8179 boards, whose
  driver sends a clean page's gray at the finish) nothing more is needed.
  Where the card shares the panel's SPI bus the wait itself was in the way: `HalDisplay::completeDisplay()` holds the
  bus lock for the whole waveform, the build reads the chapter from the card, and the slice therefore sat out every
  pending refresh. On a panel that needs the bus only to start and to finish a refresh
  (`HalDisplay::refreshLeavesBusToCard()`: the X4, the X3 and the T5S3) the waveform is waited for without the lock
  (`waitRefreshOffBus()`) and the slice runs through that one refresh (`BuildDuringRefresh.h`). The T5S3's panel
  has no BUSY pin; the wait asks the task that clocks its waveform out (`PanelDriver::waveformRunning()`).
  The EEGO A4 puts a clean page up in two waveforms, B/W and then its gray. The wait starts the second one itself, with
  the lock for its planes alone (`PanelDriver::startNextWaveform()`): the A4's card has a bus of its own, but its
  accesses take the same lock, and a finish that ran the gray under it stopped the build again.
  X4, *The Odyssey*, cold open of a 45 KB chapter, n=3, medians, before / after: the chapter laid out 6.57 / 4.97 s
  after the open, the screen settled 7.23 / 5.63 s (two-pass; One-Pass 7.26 / 5.64, AA off 6.97 / 5.36), the page
  itself on the panel 4.15 / 4.20 s, the lowest free heap unchanged. The page the build drew is freed before the
  wait, as its font slots are: left alive it was heap the slices no longer had.
  X3, *Pride and Prejudice* chapter XXIV (72 pages), first open, n=4, before / after: the chapter laid out
  5,606-5,759 / 5,035-5,061 ms after the open; the next build line 1,383-1,387 / 139-148 ms after the first page's
  HALF was triggered; the section file and the book's other cache files byte-identical. The X3's finish still runs
  under the bus lock (a full sync's conditioning passes), and a slice that reaches the card then waits for it. The
  200 ms the X3 keeps the panel free of commands after a HALF's waveform is not in it: `refreshBusy()` reports it
  (`PanelDriver::settlingAfterWaveform()`), so the off-bus wait sleeps through it and the finish waits only what is
  left. X3, the same opens, n=4, before / after: the chapter laid out in 3,912-3,976 / 3,762-3,782 ms, its files
  byte-identical.
  *Pride and Prejudice*, spine item 8, first open, before / after: the T5S3 6.78-6.87 / 4.78 s (n=2; its processor also
  drives the panel, so the build's own time doubles during the refresh), the X4 Classic 3.79-4.04 / 1.80-1.97 s (n=3),
  the EEGO A4 2.93 / 2.11-2.13 s (n=3; 2.72 s with the gray left to the finish). The section files are byte-identical.
- **Its gray** (`BuildPageGray.h`): a page of text with nothing over it gets its AA while the build goes on, by one
  of two passes. Where the build leaves the frame buffers alone (`HalCapabilities::buildsInPsram()`, the S3s: the
  build lays out in PSRAM, in its own region or in the arena lent in place of the secondary buffer, and the frame on
  screen stays in that buffer) it is `Restore`: on a panel that puts a page and its gray up in one push (Text
  Anti-Aliasing set to `Fast` — vs `Two-Pass` or `Off` — or the T5S3) it goes up with the page's own push, its planes captured by the draw as `renderContents()`
  captures a turn's, or composed in the frame buffers after it (an SSD1677 X4 Pro or X4 Classic); elsewhere `askBuildPageGray()` arms the deferred gray pass once the page's refresh is over, and
  `runDeferredGrayscalePass()` runs it ahead of the next slice. Where the build holds the secondary buffer as its
  arena (the X3, the X4's borrowed builds) it is `Redraw` (`runBuildPageGrayRedraw()`), between two slices once the
  page's refresh is over: the page, its glyph slots and the status bar's pixels go into a block of the build's arena,
  the planes are rendered over the write buffer (the page's only copy), the page is drawn there again with the status
  bar put back as kept, not drawn again (its battery, clock and "~" count may have moved since the push), and the
  write buffer goes to the cleanup (`GfxRenderer::beginGrayscalePlanesOverFrame()`, `endGrayscalePlanesOverFrame()`).
  A digest of the frame before and after says whether the redraw is the pushed frame (`frame=same` in the log); if
  not, the driver is told it has no baseline and the next push is a clean one. The build waits for either pass, except
  through the X3's gray waveform: its panel reads no frame buffer for it, so the waveform is left running
  (`HalDisplay::displayGrayBufferAsync()`), the page is drawn again during it, its block goes back to the arena, and
  the build's slices run until the waveform ends (`slices=` in the log); the cleanup then finishes the gray. A press
  stops the slices. X3, P&P chapter XXIV, first open, n=4, before / after: 4 slices in the 228 ms waveform, the
  chapter laid out in 3,762-3,782 / 3,505-3,527 ms, `frame=same`, its files byte-identical. A turn drops or preempts
  it as it
  does a turn's pass; a preempted one, or a `Redraw` that found no room in the arena, is asked for again at the
  build's end. The X4's resident build keeps the gray for the build's end: it runs on the heap its low-heap guard
  watches, which the page and its glyphs would come from. The loop's ticks read a hint (`buildPageGrayDue_`) before
  they take the render lock for this; the lock on every tick made the Picco's build 53-66 ms slower.

  | Picco, *The Odyssey*, n=3, medians, s, before / after | Gray on the panel | Chapter laid out | Settled |
  |---|---|---|---|
  | Cold open, two passes | 3.27 / 1.98 | 2.90 / 3.43 | 3.73 / 3.75 |
  | Cold open, One-Pass | 3.26 / 1.97 | 2.89 / 3.42 | 3.79 / 3.80 |
  | Turn into a chapter not laid out, two passes | 2.09 / 1.37 | 1.73 / 2.26 | 2.59 / 2.59 |
  | Turn into a chapter not laid out, One-Pass | 2.10 / 0.86, with the page | 1.74 / 1.76 | 2.65 / 2.19 |
  | A turn 0.6 s after the first page, two passes (gray: the page turned to) | 4.01 / 3.74 | 3.63 / 4.71 | 4.48 / 5.03 |

  The page itself is on the panel when it was before (1.47 s on a cold open; One-Pass 0.05 s later, the capture). The
  build waits for each pass: a page left before the build ends has cost it one, as the last row shows.

  | X3, *The Odyssey* BOOK IV (66 pages), n=3, medians, s, before / after | Gray on the panel | Chapter laid out | Settled |
  |---|---|---|---|
  | Cold open, two passes | 6.58 / 4.08 | 6.14 / 6.65 | 7.23 / 7.05 |
  | Cold open, One-Pass | 6.56 / 4.10 | 6.12 / 6.66 | 7.22 / 7.05 |
  | A turn 0.6 s after the first page, two passes (from the press: the page turned to) | 2.97 / 1.19 | 6.82 / 7.83 | 7.92 / 8.22 |

  Master d81e79e07 against the `Redraw` pass, 2026-11-17, from the open (the last row's gray from the press). The page
  itself on the panel at 3.43-3.45 s both. The pass: planes 119 ms, gray 228 ms, redraw and cleanup 78 ms, `frame=same`
  in every run; 3,168 bytes of status bar kept, 38.9 KB of the arena free. The lowest free heap of a chapter build
  (8 KB held, `CMD:HEAP:HOLD`) 43,084-43,112 against 43,112 bytes; 30 turns at 2.5 s 1,368 / 1,360 ms median.
- **Navigation during the build:** only for an explicit `Page` target — forward advances
  optimistically (shows the page once C reaches it, popup until then), back works, back past page 0
  leaves the chapter. A chapter-list, anchor or saved-text target resolves as soon as the build has
  laid out a page past it, and is then a `Page` target; paragraph, percent and last-page targets
  resolve at completion.
- **Finalize (`Done`):** the on-disk LUT is written, the nav target is resolved (a Page target's
  running position is kept; past-the-end crosses to the next spine), then `READING` resumes and the
  `Normal` pass renders the page with AA. When the build ends on the page `displayBuildPage()` last drew, a page of
  text with nothing over it (`buildPageOnScreen_`), that page stays on the panel as drawn, its page count still the
  build's "~" estimate, until the next turn (`keepBuildPageOnScreen()`): its AA comes as the deferred gray pass, which
  then asks for the next page's pre-render; a page that got its gray during the build (above) asks for the pre-render
  at once. A page with pictures is drawn again, with them.
- **Failure (failed / cut short for want of memory / css-degraded):** latch `forceBlockingBuildSpine_`, owe the chapter
  a build (`ChapterRebuilds::owe()`), and fall back to the **blocking** path (which builds with the buffer released for ~52 KB
  headroom). A build that goes without the book's style (`Section::activeBuildLeavesStyleOut()`) is known for
  it before its first page: it is given up there, in the kickoff slices too, and none of it is
  shown. Of any other the reader may have read pages, and the second layout can break them
  elsewhere: the target becomes the text of the page they are on (`acrossRebuild()`). Under the open
  bars the reader goes back to the layout before instead, whether a slice or the kickoff failed, and
  the chapter waits for the bars to close. Only where that layout is no longer on the card does the
  blocking build start there.
- **A build costs no pages:** while the chapter has a file under the name a build is to write, the build writes
  beside it (`.new`), and takes its place when it is done and no worse (`Section::keepBuild()`): a whole chapter
  before one cut short, one cut further on before one cut earlier, and never one without pictures, a table or styles
  the file has. A build that fails, is given up, comes out worse or loses its power leaves the file as it was, and
  the caller loads it again. Between the layout with the book's style and the one without it only the one with more
  text is kept, as the one with it is always loaded first; where the style does not fit and the file without it
  lacks nothing else, no build is begun. A file the card does not give stays too, for `loadSectionFile()` as for a
  build: only a whole chapter takes its place, and what a lesser build has is read from beside it, as is a file the
  card does not move. Where it is the file with the book's style that is not given, the load goes on to the one without
  it. A chapter without any file writes straight to its name: the look through its folder before the build
  (`evictOldVariants()`) has said that there is none. That look also clears up. A finished `.new` takes the place of a
  file that is missing, as its move was cut short, and of one the card still does not give, so that the chapter is not
  built at every entry. Any other `.new` goes, and then a file left set aside (`.old`) is put back.
- **A cache that is less than the chapter:** what the blocking path still had to cut short or lay out plainer is kept,
  with its status bits. When the reader opens such a chapter from its cache, it is built again, once per spine while
  the book is open (`ChapterRebuilds`), and once more after a build that was walked out of or came to nothing. The page
  the reader comes for is shown first and the build runs behind it (B, *The second try*), if the file has that page
  (`NavigationTarget::isIn()`). Where it has not, as for a place past the cut, or cannot be told, as for a link to the
  cut file's last page (the ids of text that was read but is not in the file are on it too), `buildSection()` builds
  before the page. A jump inside the loaded chapter asks the same (`ChapterJump::toEntry()`). How it builds then:
  one whose style did not fit goes straight to the released blocking build, and so does a chapter cut off where the heap
  ran out. So it does too where the style was switched on since, as the page would come up without it. A chapter cut
  off is tried once per cut file, not per session: the file is marked before the build starts (`Section::noteCutTry()`,
  `beginTry()`), and one that gets no further, crashes or is cut by a power loss leaves a chapter that opens at once. A
  page that twice does not load marks its file too (`noteUnreadablePage()`).
  What ended the pages is `Section::cut()`. A turn on from the last page of any cut chapter first draws that page again
  with the note (`holdTurnAtCut()`). Where the text goes on after it (`Section::endsBeforeItsText()`: memory or the
  page limit, not an error in the book), the last chapter's last page is not the book's end: the turn stays there, no
  finished-book screen comes, and the page reports at most 99 % (`BookEnd`).
- **No build and no file:** only then the page area says that there is not enough memory, or that the card refused
  the file (`Section::cardRefused()`). A page turn leaves the chapter, and it is built again when the reader comes
  back. "Empty chapter" is for one the book has nothing in.

### Build mode — `chooseSectionBuildMode()`

| Mode | When | Buffer |
|---|---|---|
| `IncrementalReleased` | **X3** (always), another board that misses the in-place floors, a spine whose resident build already aborted on low heap, or the buffer is already lent | **borrowed** as the build arena; *released* only when there is none to lend. Restored via `recoverSecondaryBufferIfNeeded()` |
| `IncrementalResident` | a non-X3 board that fits the in-place floors of `heapAllowsInPlaceBuild()` (`IN_PLACE_BUILD_MIN_FREE_HEAP_BYTES` 60 KB / `IN_PLACE_BUILD_MIN_CONTIG_HEAP_BYTES` 28 KB; a CSS book uses the `IN_PLACE_BUILD_CSS_*` pair, 56 KB / 32 KB; both raised for a large spine's inflate ring; never a CJK or shaped-script — Indic, Arabic, Myanmar — book in a TrueType set, whose glyph misses or shaping allocations would take their memory from the heap, `InPlaceBuildGate.h`) | kept resident |
| `Blocking` | `forceBlockingBuildSpine_` latch, no secondary buffer, or a CSS-fallback rebuild | resident if the in-place floors fit (non-X3), else borrowed; released only for the C-failure latch (to gain the ~52 KB a failed borrowed build lacked) or when nothing can be lent; realloc'd at the end |

The mode name is historical: `IncrementalReleased` *borrows* first and only releases as a fallback,
because the lent block never enters the heap and returning it cannot fail.

Device rationale (see [secondary-buffer-management.md](secondary-buffer-management.md)):

- **X3** keeps the differential baseline in the controller's **DTM1**, so giving up the RAM buffer
  costs no display benefit (fast refresh still works), and building out of it keeps CSS parses
  above the resolve floor. So X3 **never builds resident**: it always takes the buffer, in practice
  by borrowing it. Mid-build draws are plain BW off the DTM1 baseline; AA returns once the buffer
  is back. Device-confirmed on X3, 2026-08-11: `Background-C: building spine 1 incrementally,
  secondary buffer BORROWED`, `CSS RESIDENT in arena`, `cap=52272 highWater=28656 failedAlloc=0`.
- **Other boards** decide by heap: builds that clear the in-place floors keep the buffer resident
  (AA stays live, and on the SSD1677 the fast-refresh baseline is still the host copy). The rest
  take it; C opts into single-buffer fast differential so mid-build draws stay FAST.

Both incremental variants set `secondaryBufferDegraded_`; `recoverSecondaryBufferIfNeeded()` (top
of every `render()`, guarded to skip while a build is active) returns or reallocates the buffer on
the first render after the build ends. `onExit()` restores it too if the reader is left mid-build.

---

## Diagnostics

- **Per-page** (`DBG`): `Page summary: … refresh=<fast|half|full> mode=0x.. renderMs=… …`. The
  refresh mode/byte are captured at the page's own `triggerDisplay` (before the deferred-AA display
  call would overwrite the renderer's live last-mode), so they reflect the page, not the AA pass.
- **A** (`DBG`): `Pre-rendered page N/M in X ms (heap … at start, … lowest, cost …)`, with
  `; incomplete, will not be shown` appended for an incomplete draw (plus an `INF` line for images
  that did not replay, an `ERR` line for dropped glyphs); `PreRender skipped: …` for each refusal;
  `PreRender deferred: AA owed` when the pass waits behind the deferred AA.
- **Image lane** (`INF`): `Image lane: spine N page P warmed in X ms[ -- note] (free=… contig=…)`;
  the note says whether the warm was preempted, incomplete, redrew the page on screen or armed A.
- **Background work** (`INF`, every ~5 s under `DEBUG_BACKGROUND_WORK`): `BG work: A runs=…
  completes=… | B runs=… completes=… | C runs=… completes=… state=<probe|waitheap|building|settled>
  spine=… css=… borrow=… preempt=… | preReady=… buildPct=… free=… contig=…`. A `preempt=` count
  climbing toward `BG_BUILD_MAX_PREEMPTIONS` means B is losing races to page turns.
- **C lifecycle** (`INF`): `Background-C: building spine N incrementally, …` (buffer resident,
  already BORROWED, or the borrow/release outcome), `Background-C spine=N complete: M pages`, and
  `Background-C declined for spine N (…); blocking build` when it cannot start. A borrowed buffer is
  the healthy case; a release means there was none to lend.
- **B borrow** (`INF`): `Background-B: borrowed secondary buffer for spine N …` /
  `Background-B: returned secondary buffer (spine N, build discarded|no build live,
  preemptions=K; heap … at start, … lowest)`. `build discarded` at `preemptions=2` means B lost the
  race to page turns on that spine twice: `Background build spine=N abandoned after 2 preemptions;
  look-ahead stopped until a page stays up M ms or the chapter changes` follows, once a chapter at a
  steady pace, and `Background-B: page up for M ms, trying spine N again` when the reader has paused.
  A `released` in place of `borrowed` is a second try with the most memory, and `ended without the secondary buffer`
  one after which it did not come back.
  `Background-B: giving the buffer back to the image lane|the page render (spine N, yield K of 4)`
  precedes a discard that is a yield; `Page N: images drawn as placeholders until Background-B's
  build is done` means B had no yields left.
- **Second try** (`INF`): `Section N: has less than the book (cut=… styled=…); its page first, the second try behind
  it`, then `Section N: second try behind page P of Q, secondary buffer lent|released` and `Section N: second try
  done|failed, R pages (had Q); shown from the next turn on|better, not whole|what there is stays`. The turn that takes
  it: `the turn off page P of Q goes into the second try's layout` and `the second try's layout takes its place`.
- **Heap gates** (`INF`, off by default — build `-DHEAP_GATE_TRACE=1`): one
  `gate=<name> PASS|REJECT free=…(floor=…) contig=…(floor=…)` line per decision. Several floors
  reject *silently* otherwise, so this is the only way to see which one decided a build's path.
- **Render-task stack** (`ERR`, always on): `Render task stack LOW: N bytes free` if the high-water
  margin drops below 1536 B — the render task runs the deepest chains (build parse + image decode +
  dither) and its stack abuts the heap, so an overflow corrupts the heap.

## On X3 specifically (the common device)

- The borrow is what carries look-ahead here: B builds only inside the lent buffer, so on the X3's
  reading heap every next chapter is either a B cache hit or a C build on arrival. Near the end of a
  chapter, build-through lets B finish the next chapter even while the reader turns pages quickly.
- X3 has no resident build mode at all (`chooseSectionBuildMode` returns `IncrementalReleased`
  unconditionally), so on this device C is *always* the borrow-or-release path and the in-place
  floors never apply.
- Page turns are fast (`refresh=fast`) except the scheduled anti-ghost **half** every
  `refreshFrequencyPages` (default 15) turns, and the **half** owed to the page after an image page
  (`halfRefreshAfterImagePage`, on by default; armed by both the fresh and the pre-rendered display
  path). A redraw of the image page itself (a status-bar tick, an overlay return) leaves that half
  pending and takes the normal FAST refresh: `renderContents()` recognises the redraw by
  `lastRenderedSpineIndex_` / `lastRenderedPageIndex_`, read before it overwrites them. Under the same
  setting the live bars, the footnote sheet and a search's strip go out as a half the first time they
  cover a picture whose gray pass is on the glass (`pictureGrayOnGlass_`, `overlayRefreshMode()`): the
  frame the panel diffs against holds the picture as its 1-bit dither, and a FAST leaves the gray where
  both frames are white, so the overlay's white showed the cover. Their later passes stay FAST. On X3 a
  "fast" request is never silently turned into a half — it's honoured, or escalated to a *full*
  only when the driver's baseline isn't synced (which the clean build/restore paths avoid).
