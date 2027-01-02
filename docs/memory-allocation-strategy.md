# Memory Allocation Strategy (reader path)

This is the memory reference for the reader: for every allocation on the reader path, where it
comes from and when it goes back. The **RULE** statements in §2 and §3 and the invariants in §6
are normative. §8 holds the measured conclusions the rules rest on; device numbers carry the board
and the date they were taken. §9 describes how the reader applies the rules today.

Code comments cite this file by section number (§4, §8.4, §8.4a, §9.2, §9.3, §9.6) and by rule
number ("rule 4"). Keep those numbers when editing; add new sections at the end. The measurement
logs these conclusions came from (this file before October 2026, `docs/memory-audit-2026-09.md`,
`docs/heap-work-handover-2026-08-10.md`) are in git history.

Scope: the ESP32-C3 boards (X3, X4), which have no PSRAM. The ESP32-S3 boards (X4 Pro, T5S3, Murphy M3,
BOOX Picco, X4 Classic, EEGO A4 and the experimental Sticky) have
8 MB of PSRAM with `CONFIG_SPIRAM_USE_MALLOC` and a 4 KB `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL`
threshold, so large allocations land in PSRAM there and the budget below does not bind. The code
and the rules are shared, so new code must still follow them.

---

## 1. The budget

Boot checkpoints (`Startup[...]` lines in `main.cpp`), X3, 2026-08-09:

| Checkpoint | free | largest block |
|---|---|---|
| `after_hw_init` | 215,300 | 114,676 |
| `after_display_fonts` | 87,432 | 61,428 |
| `after_activity_route` | 68,344 | 42,996 |

Fonts and display init take about 128 KB and never give it back.

The two framebuffers (`frameBuffer0`, `frameBuffer1`) are the largest heap consumers. Each is
sized to the running panel (`FreeInkDisplay::allocFrameBufferStorage`), not to the largest panel
the binary supports:

| Board | Panel | One framebuffer |
|---|---|---|
| X3 | UC8253, 792 × 528 | 52,272 B |
| X4 | SSD1677, 800 × 480 | 48,000 B |

"The framebuffer size" below always means one buffer of the running panel, computed the way the
code computes it: display width in bytes × display height.

While reading, the X3 sits at roughly 30–41 KB free and 17–27 KB contiguous (2026-09-26). §8.1 has
the measured build and reading budget.

Two consequences drive everything else:

1. **Contiguity, not total free heap, is the binding constraint.** A session rarely fails on "out
   of memory". It fails on "cannot get one framebuffer in one piece". The recovery restart
   (`EpubReaderActivity::maybeRestartForFragmentedHeap`) exists only as a defragmenter: it fires
   when free heap is at least the framebuffer size plus 32 KB and still no block holds one
   framebuffer.
2. **There is no compaction and there are no exceptions.** A failed `malloc` returns null. Under
   `-fno-exceptions` a throwing `new`, or a `std::vector` / `std::string` that cannot grow, calls
   `abort()`. Every allocation is a `makeUniqueNoThrow` / `new (std::nothrow)` that is checked, and
   container growth on the build path asks for the block first (`heapHasBlockFor`,
   `ParsedText::addWord`).

---

## 2. Classify every allocation by lifetime

Every allocation on the reader path is exactly one of these:

| Class | Lifetime | Where it must come from |
|---|---|---|
| **A. Permanent** | whole session | heap, allocated once at a stable point, never freed |
| **B. Resident** | one page or one section, survives across `loop()` ticks | heap, bounded and O(1) in book size |
| **C. Phase-scoped** | one phase of one build, strictly nested | an arena |
| **D. Per-item transient** | one image, one line, one paragraph, one row | a scoped arena block, or storage reused across items |

**RULE 1 — Class D never cycles through the heap inside a long pass.** A short-lived allocation
repeated inside a long-running pass is what fragments a heap without compaction. It does not
matter that it is small or that it is freed promptly: freeing it does not undo the fragmentation.

**RULE 2 — Class C and D allocations are LIFO, so a bump arena is enough.** `BuildArena` enforces
it: `reserveBlock()` / `release()` only rewind the newest live block, and an out-of-order release
is refused and counted (`releaseFailures()`). Anything that cannot be expressed as LIFO is
misclassified and is really class B.

---

## 3. The two regions: borrow versus release

`FreeInkDisplay` offers two very different operations on the secondary framebuffer:

- `borrowSecondaryBuffer()` / `returnSecondaryBuffer()`: the block stays owned by the display
  (`_secondaryLent`). It never enters the heap, so nothing else can allocate inside it and
  **giving it back cannot fail**. Only one lend exists at a time (a second borrow returns null),
  and `releaseBuffers()` / `reallocBuffers()` refuse while the block is lent.
- `releaseSecondaryBuffer()` / `reallocSecondaryBuffer()`: the block is freed to the heap. Getting
  it back is an ordinary framebuffer-sized `malloc` that **can and does fail**.

**RULE 3 — Prefer borrow over release. Release only when the heap genuinely needs those bytes as
heap, and say why in a comment.** A borrow is failure-free by construction; a release stakes the
session on winning one framebuffer-sized contiguous block later.

Do not turn a release into a borrow by freeing the block and allocating the same bytes back as a
heap arena. That is the borrow with two allocator round trips added, and it only hopes to get the
same region back.

**RULE 4 — While the secondary buffer is released, nothing may perform repeated allocate/free
cycles.** The released region is the contiguous hole that must be handed back whole. Churn in that
window carves up the block you have promised to give back. The same goes for any allocation that
outlives the window (a task stack, a cache allocated on first use, a path string): it pins the
hole.

The failure this rule was written for (X3, 2026-08-09): the image warm pass ran with the buffer
released, eight decodes each took and returned a 32 KB PNG inflate ring or a 12 KB TJpgDec pool,
and the realloc afterwards found 51,188 contiguous bytes against 52,272 needed. The reader
restarted. That pass now borrows (§9.3).

The largest free block in the logs is rounded down, at this size by up to 2,047 bytes, and the
allocator looks for a request this large only from the next step up. So a hole of 52,484 bytes was
logged as 51,188, and the X3's 52,272 bytes were refused although they fit. The SDK now takes
such a block (`BlockInTightHeap.h` in FreeInkDisplay). A hole that is really too small stays refused.

§9.1 lists who borrows and who still releases.

---

## 4. Where each consumer lands

### Class A — permanent (heap, allocated at a stable point)

- Both framebuffers (`FreeInkDisplay::begin`).
- The font system and display init.
- The scaled-glyph cache (about 4.75 KB, about 9.5 KB for a synthesised body size), allocated at
  reader entry by `GfxRenderer::ensureScaledGlyphCache`, not on the first scaled glyph, so it
  cannot land inside a released hole mid-build. Permanent for the reader's lifetime only: reader
  exit gives it back, with the font page slots, through `GfxRenderer::releaseGlyphCaches`, so the
  screens after a book do not run without those bytes.
- Long-lived task stacks. Create them before anything is released: a stack allocated inside a
  released hole pins it for the session.
- Settings, theme, recent books: small and bounded.

### Class B — resident (heap, O(1) in book size)

- The current `Page` and at most one pre-rendered page. A `Page` costs about 10.5 KB on the X3
  (`Page::deserialize`, 10,504–10,636 B, 2026-08-02).
- `Section` state: the page LUT (4 B a page; read from the file when no block fits, see
  `Section::loadSectionFile`), TOC boundaries, and page-break labels (loaded lazily,
  `Section::ensurePageBreakLabels`). Pages stream to SD and are not resident.
- The CSS selector index on heap-backed builds (8 B a rule, at most 12 KB at `MAX_RULES` = 1500)
  and the bounded hot and negative caches. `reallocSecondaryEvictingCaches` evicts them under
  pressure.
- Font page slots between prewarms (about 9 KB in six blocks on the X3). They are cleared before
  every secondary realloc.
- Image manifest records (12 B each, grown nothrow).
- During a build: the parser's reused `ParsedText` vectors and layout scratch (6–8 KB), given back
  at every slice yield (`ParsedText::releaseLayoutScratch`) because a mid-build page draw can run
  there.
- During a build: the page writer's buffer (`Section::BuildState::pageWriter`, 2 KB on the C3s,
  4 KB on the PSRAM boards), taken when the parse starts (after the note-preview resolve, which can
  be a heap-backed build's peak and writes no page) and freed at its finalize, held across slices.
  The body-size census (~1 KB, measuring builds only) is taken at the same point. On the heap rather
  than in the build arena, so writing the pages does not depend on what the arena is lent from.
  Without the block the pages go out field by field, as before.

### Class C — phase-scoped (arena)

`Section::runBuildParse` splits a build into two phases whose peaks never overlap:

- **(a) extract**: inflate the spine's XHTML to `html_<spine>.bin`. ZIP read buffer, inflate ring
  (at most 32 KB, sized to the entry by `InflateReader::ringSizeFor`) and an 8 KB grow buffer.
  Skipped when the inflated XHTML is already cached.
- **(b) parse**: SAX state (about 9.8 KB), the 1 KB feed chunk, the CSS ruleset, the page block,
  table row blocks, and the font slots and `Page` of mid-build draws.

The extraction ring is released before every parse: every build is two-phase, the blocking one too
(`Section::runBuildParse`), and the reused-HTML path never makes the ring. What phase (b) starts from
is the CSS ruleset, the feed chunk and the SAX state (10,844 B on the X3's shaped Hindi chapter,
§8.2); everything above that is the **parse lane**. Its users, in the order a build meets them:

1. the open page block: every line's `TextBlock` bytes, from a page's first line to `emitPage()`
   (`ChapterHtmlSlimParser::ensurePageBlock`);
2. a shaping call's block above it (`IndicShaper::CallMemory`, about 6.3 KB and 7 B a token byte),
   for one Indic, Arabic or Myanmar (`RunKind::Myanmar`) token's `ot::shape`, released before any of its glyphs is looked up;
3. the TrueType miss scope (§9.7), for one glyph lookup;
4. the bidi workspace (`BidiLine::ArenaWorkspace`, about 7.4 KB), for one line pass of a bidi paragraph. A paragraph that
   shapes (Arabic, or Indic words inside a right-to-left paragraph) shapes all its tokens first and borrows the workspace
   after, so users 2 and 4 are never in the arena at once, which would press the word cache's tail
   (`ParsedText::calculateWordWidths`); the line pass makes no shaping call under its workspace;
5. at a `<table>` tag, the reader that measures its columns ahead of the layout (`measureTable`, about 11 KB: a SAX
   state and a 512 B window; about 6 KB without the attributes, for a build that reads no CSS, or where the 11 KB do
   not fit or would leave the heap less than the style lookup's floor), released before the table's first row;
6. table row blocks, committed into the page scope or released (§8.4a);
7. a mid-build draw (Background-C only, between slices): the page's bytes, the font slots and its
   misses, closed before the render lock is released.

Two more run **mid-parse**, inside `startElement` for `<img>`, from the build arena: the image
manifest's probe (8.7 KB) and its deferred header walk (16.9 KB, a second stage up to 33.3 KB).
Image decodes never run during a build: a mid-build draw uses placeholders, and the warm pass
refuses a live build's arena.

**The free tail.** The word-shaping cache (`WordShapeCache`) keeps the build's shaped Indic, Arabic and Myanmar words,
and the widths of its other words, in the arena's top 16 KB, `[capacity - 16 KB, capacity)`, which the arena still counts as free. It
costs no other user any room:

- every room check is as it would be without it, and any allocation may overwrite the tail;
- `BuildArena::markPeak()` / `peakSinceMark()` say whether an allocation has reached the tail
  since the cache last looked; it checks before every read and every write of a slot and, when
  one has, empties itself. Unmarked (a new arena, or after `reset()`) the watermark reads past
  any tail, so a reset can never leave the cache trusting what the region's next user wrote;
- it arms (at `ChapterHtmlSlimParser::setup()`, after the SAX state) only with 16 KB of room left
  below the tail as well, so the open page block and a shaping call's block rarely reach it; when
  they do, the watermark empties it. An emptied cache arms again once the cursor is back that low,
  as a new page starts;
- it lets go of the arena at the end of `finalize()`, before the section drops the feed-chunk block.

The tail is 128 sets of two 64 B ways. A word's entry (its identity, then its pieces with their
glyph records or reordered form) takes one way, in place of the way of its set used least recently
when both are taken (a recency bit in way 0's flags byte). An entry of 65 to 126 B takes both ways,
evicting both, and a later one-way entry evicts it whole; its second way keeps a two-byte marker
where an entry's header would begin, so it is never read as an entry of its own. Larger entries,
and tokens over 255 bytes, are not stored (counted as `oversize` in the build's log line).

A long-lived block reserved at the parse's start could not do this: `release()` is newest-first, the
open page block sits above it nearly all the time, and so it could never be given back to a walk or
a miss that needs the room. The tail is sound only because of invariant 10 (§6). The owned 10 KB
arena has no room for it, so a released build shapes every word.

Arena instances:

| Instance | Backing | Capacity | Lifetime | Where |
|---|---|---|---|---|
| Build arena, borrowed | lent secondary framebuffer | the framebuffer size | one build | `buildScratch_` in `EpubReaderActivity` (Background-B, Background-C, `compileSectionCache`) |
| Build arena, owned | heap | `SCT_PARSE_ARENA_BYTES` (10 KB) | one build | `Section::BuildState::ownedArena`, only when nothing is lent |
| ZIP-scope arena | heap | `zipArenaBytesFor()`: 1 KB + ring + slack | phase (a) | `BuildState::zipArena`, claimed before setup on owned-arena builds (`Section::startBuild`) |
| Image decode scratch | lent framebuffer | the framebuffer size | one page warm | `image_scratch::ScopedArena` (§9.3) |
| Pre-reboot warm scratch | lent region when idle, else heap | `WARM_PASS_SCRATCH_BYTES` (about 40 KB) on the heap | one pass | `Section::warmAllImageCaches` |
| Image-header walk | lent framebuffer | the framebuffer size | one walk | `resolvePendingImageHeadersFromFramebuffer` |
| Cover and indexing passes | lent framebuffer | the framebuffer size | the pass | `HomeActivity`, `FileBrowserActivity::lendForBackgroundWork`, `ReaderActivity` |
| Library index build | lent framebuffer | the framebuffer size | one build step | `LibraryBuilder::step` (join, publish, author lookup), `LibraryOrder::sortBySeries` |
| Font selector previews | lent framebuffer | the framebuffer size | one preview font | `FontSelectionActivity::lendPreviewArena`, `SdCardFont::useArena` |
| Dictzip lookup | lent framebuffer | the framebuffer size | one dictionary lookup | `LentLookupScratch` (`DictionaryWordSelectActivity`), `Dictionary::useInflateArena` |
| Book search | lent framebuffer | the framebuffer size | one chapter | `BookSearchActivity` (`BookSearch::ChapterSearch`) |
| Bookmark text anchors | lent framebuffer | the framebuffer size | one chapter parse | `ScratchLend` in `EpubReaderActivity`, `StarAnchoring::parse` / `textOffset` (`ChapterXPathIndexer`) |
| TrueType miss memory | a build's arena, lent | the scratch block and page cache (§9.7) | one glyph lookup | `glyph_miss::Scope`: `Section::stepSectionBuild`, `EpubReaderActivity::displayBuildPage`, the ladder's light relief |
| Word-shaping cache | the free tail of a lent build arena | `WordShapeCache::kWordCacheBytes` (16 KB), 128 sets of two 64 B ways; 128 KB on the S3 boards' 256 KB PSRAM arena (`kLargeWordCacheBytes`) | one parse, emptied whenever an allocation reaches it | `WordShapeCache`, owned by `ChapterHtmlSlimParser` |

In the lent region the CSS ruleset is resident in the arena (`CssParser::setIndexArena`), the SAX
state is taken there (`ChapterHtmlSlimParser::setBuildArena`), and the ZIP ring shares the main
arena. On the owned 10 KB arena all three go to the heap. That difference is why the blocking
build borrows when it can (§9.2). §8.2 shows how full the lent region is at each moment of a
build. On the S3 boards a build with nothing lent does not take the 10 KB arena: it takes a
256 KB region (`Section::setOwnedBuildRegionBytes`, set in `main.cpp` behind
`HalCapabilities::keepsSecondaryBuffer()`, `WordShapeCache::kLargeArenaBytes`) and uses it as a
lent one; only when that allocation fails does it fall back to the 10 KB arena. The C3 keeps the
10 KB arena.

Invariants that hold the arena together; new consumers must not break them:

- Declaration order: the arena outlives everything that allocates in it, and `BuildState` tears
  the parser down before it releases the feed-chunk block.
- `BuildArena::release()` rewinds newest-first only.
- `BuildState::initArena()` resets an external arena, so a build never inherits a cursor.
- An arena scope opened for a mid-build draw closes before the render lock is released: a build
  slice can run during the waveform wait and allocate above it.
- Only the build writes a borrowed framebuffer while it holds it, between slices too. Every other
  borrower is refused (`FreeInkDisplay::borrowSecondaryBuffer` returns null while lent), the display
  runs single-buffered, and the reader's own users of the region (a mid-build draw, its font slots
  and misses) allocate in `buildScratch_`. The reader hands the region back only after the build's
  state is gone (`endBackgroundBorrow`, `recoverSecondaryBufferIfNeeded`, the fallbacks, `onExit`).

### Class D — per-item transient

| Allocation | Repeats per | Size | Comes from today |
|---|---|---|---|
| PNG inflate ring and two scanline buffers | PNG decode | ≤ 32 KB + 2 rows | `image_scratch` arena when installed (`PngStreamDecoder::setScratchArena`), else heap |
| TJpgDec work pool or progressive workspace | JPEG decode | 12 KB / about 24 KB | `image_scratch` first (`JpegWorkPool`), else heap |
| ZIP extract ring for an image | lazy extraction | ≤ 32 KB + buffers | the arena passed to `Epub::extractItemToFile`, else heap |
| `PixelCache` band | cached decode | 2–4 KB for a page image, ≤ 24 KB | heap (raw `malloc`) |
| Ditherer rows, JPEG dither band | mono decode | about 3 KB / ≤ 8 KB | heap |
| `PngStreamDecoder` object | PNG decode | about 3 KB + uzlib state | heap |
| `renderFromCache` read buffer | every replay of a cached image | ≤ 4 KB | heap (raw `malloc`) |
| `ParsedText` word vectors and layout scratch | paragraph | 3–4 KB | reused across paragraphs: no allocation per paragraph |
| TrueType scratch block and SD page cache | a glyph the glyph store lacks | 10 KB (20 KB with PSRAM) + 4.2 KB | the lent arena for one lookup, else the heap until `RenderLock` is given back (§9.7) |
| A line's word bytes | laid-out line | small | the page block on arena builds, else heap |
| `TextBlock` object and `PageLine` | laid-out line | 88 B + 24 B (host), 52 B + 12 B (C3) | the page block on arena builds while the image walk's reserve stays free (memory-and-parsing 9b, 9c), else heap; a drop cap's line and a loaded page's lines, heap |
| Table cell objects | grid row | about 160 B a cell (host) | heap (the cells' line bytes are in the arena on arena builds) |

The heap rows are all strictly nested inside one decode, one page or one row, so they fit
`BuildArena`'s LIFO model. They are simply not wired to it yet (§9.5).

---

## 5. Arena versus heap

What a bump arena is for, and what it is not:

- It earns its place on large phase-scoped blocks (inflate ring, CSS ruleset, SAX state, decoder
  work pools) and on blocks scoped to one page or one row (the page block, the table row block):
  their contents die together, which `reserveBlock()` / `release()` expresses exactly.
- It is the wrong tool for a build-lifetime store of small objects. 89 % of build allocations are
  128 B or less (§8.3). An arena that lives for the whole build would only collect them.
- Reuse comes before relocation. The largest churn in a build was vector regrowth, and keeping one
  `ParsedText` across paragraphs removed it with no arena at all (§8.3).
- Never take a large contiguous heap block during a section build. The framebuffer realloc
  threshold is a cliff (§8.4a). Carve the block from the lent region, or do without it.
- Size against the arena's own peaks. Anything held across layout coexists with the 32 KB stage of
  the image-header walk, which leaves 64 B free on the X4 (§8.2). Move a heap block into the arena
  only if it fits beside every peak it coexists with.
- A cache that can be emptied at any moment needs no room of its own: it belongs in the free tail
  (§4, Class C), not in a block that every peak above it must fit beside.
- Judge a permanent allocation by where and when it lands, not by its size (§8.5, row 6).

---

## 6. Invariants

1. No `malloc` / `free` pair inside a loop that runs while the secondary buffer is released
   (rule 4).
2. Every class D allocation names the arena it comes from, or has a comment saying why it cannot.
3. Heap gates go on the producing side, sized by what the producer will actually allocate, and
   checked before the bytes are spent. (The table fix moved the check from the end of the table
   to each row as its cells accumulate.)
4. Any new resident (class B) state is O(1) in book size.
5. Prefer borrow to release, and document the reason whenever release is chosen.
6. A refusal that changes the output is latched, never cached silently: the section status byte
   (`kStatusImageHeaderDegraded`, `kStatusTableRowDegraded`, `kStatusShapingDegraded` and
   `kStatusCssDegraded` earn the spine one rebuild per session; `kStatusSimplified` is deterministic
   and only logged), or
   `PixelCache::PXC_MAGIC_COARSE` in a `.pxc`. `kStatusImageHeaderDegraded` covers every image the
   heap drops, not only a refused header read: an image whose page element (`ImageBlock`, `PageImage`,
   the page) could not be had takes the same latch (`ChapterHtmlSlimParser::noteImageDroppedForHeap`).
7. Every fixed capacity has a defined behaviour past it: provably above any input, with the bound
   written next to it; or logged once at ERR and latched (`ChapterHtmlSlimParser::noteCapOverflow`
   sets `kStatusSimplified`); or replaced by a nothrow-growing or SD-backed structure. The build
   side and the load side apply the same cap (`Page::MAX_ELEMENTS`, `Page::MAX_PAGES_PER_SECTION`).
8. A contiguous-block floor carries `LARGEST_FREE_BLOCK_SLACK` (16 B): the allocator reports its
   largest block a few bytes under round numbers.
9. A table that grows across a whole parse is reserved up front from an estimate, and past it grows
   in nothrow chunks rather than by doubling into one block (§9.6).
10. Nothing writes a build arena's memory except through `alloc()`: bytes are written by the owner
    `alloc()` handed them to, while its block lives. The word cache's free tail depends on it (§4,
    Class C): it tells that its bytes were overwritten from the arena's watermark alone. So
    `BuildArena` gets no accessor for its base or any byte below the tail, and `tail()` is only for
    a user that checks `peakSinceMark()` before each read and write of it.

---

## 7. Measuring memory

**Host.** The host tools run the real section build, so most memory questions can be answered
without a device. Build them with the host suite
([contributing/testing-debugging.md](contributing/testing-debugging.md)).

- `epub_pipeline_dump <book.epub> [cacheDir] --bench [--arena=BYTES]` compiles one book. `--bench`
  adds per-spine time, the whole-run heap peak, an allocation size histogram (`alloc_sizes`) and
  the largest allocation sites (`alloc_site`) to stderr. `--arena=N` lends every build a region of
  N bytes, the way the reader lends the framebuffer: 52272 models the X3, 48000 the X4. Without it
  the run models a build with nothing lent (the owned 10 KB arena, the ring and SAX state on the
  heap). Site names need Linux (`dladdr`); on Windows they print as offsets.
- Run it with `WH_HOST_STDIO_UNBUFFERED=1`. That drops glibc's lazily allocated 4 KB buffer per
  open `FILE*`, which has no device counterpart and once showed up as about 25 KB of peak.
- `epub_build_inventory <book.epub> <cacheDir> <outDir> [--arena=BYTES] [--spines=A,B]
  [--viewport=WxH]` (`test/epub_pipeline/InventoryMain.cpp`) records, per build, every heap site
  with its live bytes at the build's start, heap peak and end, and every arena allocation live at
  the arena's peak and at the heap's peak (`BuildArena` trace hooks, `BUILD_ARENA_TRACE`, host
  only). `inventory_report.py <binary> <outDir>/spine_N.txt` symbolizes the records, on Linux and on
  64-bit Windows (MinGW). Calibrate `--viewport` so the host paginates like the device
  first (X3: 400 × 430 gave 183 / 145 pages against the device's 180 / 147, 2026-09-26).
- `HeapPeakRegression` (ctest, `test/epub_pipeline/heap_peak_check.py`) runs the dump on 13
  fixtures in both modes and fails when a heap-side peak rises more than 8 KB above
  `heap_peak_baseline.txt`. `UPDATE_HEAP_BASELINE=1` re-baselines, on purpose only. The last
  release's figure stands behind each one there.
- The CI job `alloc-counts` (`test/epub_pipeline/alloc_count_report.py`) builds the dump from a pull
  request and from its base and reports each build's allocation count and heap peak, before and
  after, for *moby-dick* and three table and `<br>` fixtures in both modes, in the job's summary. It
  warns on a count that rises more than 5% and never fails a merge: the count is the figure a change
  that moves per-line or per-cell objects into the arena is judged by.
- Fidelity: the host is 64-bit, so objects holding pointers or strings read 1.3–1.6 × their device
  size; byte buffers are exact. The lent arena's high-water matched the device to 4 bytes
  (*Strange Pictures*: host 45,872, X3 45,876, 2026-09-25).

**Device.** What the serial log already carries:

- The periodic `[MEM]` line: `Free`, `Total`, `Min Free`. `Total` moves when `.bss` grows, which is
  the cheapest regression signal there is.
- `Reader mem[...]` lines (free, contig, block counts) and `Watermark DROP` lines that name the
  interval in which the session minimum fell (`DEBUG_MEMORY_CONSUMPTION`, on in the reader).
- `FBUF` release and realloc lines with the contiguous block. A failed realloc dumps one-shot pin
  forensics (`logHeapPinForensics`): the blocks bounding each free span.
- The build summary: `createSectionFile spine=N arena: cap= highWater= lanes(setup= extract=
  resident= parse=) failedAlloc= zipHW=`. `failedAlloc` is the last refused size: non-zero means
  the arena ran out; zero with `highWater` well under `cap` means a failure was on the heap side.

Compile-time switches, off by default (how to set them:
[contributing/testing-debugging.md](contributing/testing-debugging.md)):

- `SCT_HEAP_TRACE=1`: a per-page heap and arena line during every build (`allocBlk`, `freeBlk`,
  `allocBytes`, arena cursor and high-water).
- `HEAP_GATE_TRACE=1`: every reader heap gate prints its arithmetic.
- `EHP_FORCE_BLOCKING_BUILD`: pins every section to the blocking path, for A/B runs (§8.4a).

---

## 8. Conclusions from measurement

### 8.1 The budget during a build and while reading

X3, *Strange Pictures* (78 progressive JPEGs), firmware of 2026-09-25, before the changes in §9.2:

| Moment | free | contig |
|---|---|---|
| Background-C build start | 47.3 KB | — |
| after setup (ruleset, SAX state, chunk in the arena) | 38.1 KB | — |
| after extraction | 38.0 KB | — |
| minimum during the build | 11.3 KB | 8–12 KB |
| reading, after a borrowed build | avg 35.6, min 31.7 KB | avg 27.0, min 22.5 KB |
| reading, after a released (blocking) build | — | 11.8 KB flat |

The last two rows are the same book on the same device: the released build shaped the heap for
the rest of the session. That is why the blocking build now borrows.

After the image-header probe and the footnote resolver's SAX state moved into the arena and the
page-list anchors were packed (X3, 2026-09-26), a borrowed build of the heaviest chapter (180
pages, 27 images) from 44,960 B free bottomed at 23,912 B: a heap cost of 21.0 KB, down from
32.1 KB. The reading state after a page's AA pass had a median of about 37 KB free. With the
build's spike gone, the session minimum came from rendering: 15,320 B during a page turn's image
decode and 17,948 B during a font prewarm.

### 8.2 The arena by moment

A borrowed build of *Strange Pictures*, host model (`epub_build_inventory`), confirmed on the X3
within a fraction of a percent (2026-09-26). The layout is the same on both boards; only the
capacity differs.

| Moment | In use | Free on X3 | Free on X4 | What fills it |
|---|---:|---:|---:|---|
| setup | 3,888 | 48,384 | 44,112 | CSS ruleset 2,861, feed chunk 1,024 |
| extraction | 45,872 | 6,400 | 2,128 | inflate ring 32,768, grow block 8,192, read buffer 1,024 |
| layout, between image walks | about 14,900 | about 37,300 | about 33,100 | + SAX state 9,832, page block 1–2 KB |
| layout, 16 KB walk stage | about 31,800 | about 20,400 | about 16,200 | + ring 16,384 + read 512 |
| layout, 32 KB walk stage | 47,900–48,016 | about 4,300 | **64** | + ring 32,768 + read 512 |

The arena's high water is the extraction phase. During layout, the phase in which the heap is
scarce, most of the region is idle, except during a 32 KB walk stage, which fills it on the X4.
The heap's peak never coincides with a walk.

A shaped chapter: the long Hindi chapter (`make_test_shaped_indic.py --long`, 2,483 Devanagari
tokens), NotoSansDevanagari 14 pt, a cold borrowed build on the X3 (cap 52,272), 2026-11-06. The X4
column is worked out from the same layout with the X4's 48,000 B.

| Moment | In use | Free on X3 | Free on X4 | What fills it |
|---|---:|---:|---:|---|
| setup | 95 | 52,177 | 47,905 | CSS ruleset: 2 rules |
| extraction | 43,116 | 9,156 | 4,884 | + feed chunk 1,024 (13 B padding), and 41,984 above setup: read buffer 1,024, inflate ring 32,768, grow block 8,192 |
| parse start | 10,844 | 41,428 | 37,156 | ring and grow block released; + SAX state 9,712 |
| parse peak | 22,299 | 29,973 | 25,701 | + open page block (about 5.0 KB) + a shaping call's block (about 6.45 KB) |
| 32 KB walk stage | 10,844 + P + 33,312 | — | — | fits only while the open page block P is at most 8,116 B; on the X4, at most 3,844 B |
| word cache tail | 16,384 from 35,888 (X3), 31,616 (X4) | counted free | counted free | `WordShapeCache`: room below it 25,044 (X3) and 20,772 (X4) at the parse's start |

The parse lane's peak stays 13,589 B (X3) and 9,317 B (X4) under the tail, so the measured chapter
never empties the cache. An image probe (8.7 KB) never reaches the tail, and a 16 KB walk stage
does only on the X4, late on a page (10,844 + 5,600 + 16,928 > 31,616). A 32 KB stage always does,
and so does a CFF glyph miss read from the card at a full page (10,844 + 5,600 + 21,628 > 35,888):
each empties the cache, which fills again once the cursor is back at capacity - 32 KB (19,504 on the
X3, 15,232 on the X4). With the cache the book's `ot::shape` calls fall from 2,487 to 531 on the host
(`epub_pipeline_dump --arena=52272`, both chapters), and 1,943 of the long chapter's 2,478 lookups
hit (2,428 of the book's 2,452 shaped words fit one way; the other 24 take both).

The heap side of a shaped build is the paragraph store (`ShapedStore`), and its index more than its chunks: at the
build's heap peak of `test_shaped_arabic`'s landscape stress chapter (`epub_build_inventory --viewport=770x300
--shaping-font=...`, 2026-11-08) the store held 12 KB of 32 B entries and 16 B pieces doubled to 256, against 4 KB
of chunks, with the arena at 11.4 KB of 52 KB. The entry is 16 B now and the index reserved to the pass's count:
5.4 KB. Real prose (the long Hindi chapter, portrait) holds 2 KB of index and 2 KB of chunks at its peak, and costs
under 1 KB more heap shaped than unshaped there. The room the arena has for the rest is in §8.5, rows 17 and 18.

### 8.3 What a build allocates

- **Small objects dominate the count.** Host, `test_kerning_ligature`, 2026-08-09: 89 % of 19,863
  allocations were 128 B or less; 57 were 8 KB or more.
- **Words are not the churn.** 92.3 % of words are 15 bytes or less and live in the `std::string`
  small-string buffer; only 588 of 7,676 words allocated.
- **Regrowth was the churn.** Every paragraph regrew `ParsedText`'s word vectors from 16 to 128
  entries, and the layout pass allocated about ten locals per paragraph. Keeping one `ParsedText`
  across paragraphs, reusing the layout scratch, and taking each line's word bytes from a page
  block cut allocations per build from 84,728 to 27,177 (*Strange Pictures*) and from 204,437 to
  67,342 (*moby-dick*), host, 2026-09-25, with byte-identical section files.
- **What was left per line** then was the `TextBlock` object and the `PageLine` (88 B and 24 B on the
  64-bit host), both on the heap. Both now go into the page block on an arena build while the image
  walk's reserve stays free (memory-and-parsing 9b, 9c): moby-dick lent the X3's 52,272 B, 54,070
  allocations to 30,902 for the `PageLine` alone (host, 2026-11-20).
- **A long line's working set is the next peak** (2026-11-08, `test_shaped_arabic`'s span-per-word paragraph, 126
  tokens a line in landscape). Doubling had taken the word arrays to 256 entries for a block the parser splits at
  175; the bidi fallback copied every token's text into a kept vector of strings; the line's token array (16 B a
  token) was a kept heap vector although only the pass reads it; and all of it, with the paragraph's 10 KB store,
  stayed until the slice's yield, in front of the table that followed. Now the arrays stop at the parser's split
  capacity, the fallback hands views and `computeVisualWordOrder` skips the marks itself, the tokens come with the
  pass's arena workspace, and a paragraph's end releases line buffers over 2 KB and a store over 8 KB. The host
  inventory's peak for that chapter fell from +73.2 to +62.6 KB above the build's base, with layout unchanged, and
  on the X3 the build's heap minimum rose from 5.8 KB to about 19.8 KB (read with 8 KB of ballast held, since the
  build no longer reaches the boot's own minimum; [text-shaping.md](text-shaping.md#the-shaped-stores-heap)).

### 8.4 Where contiguity is lost

The question was whether small-object churn or retention collapses the largest free block during a
parse. Block counts tell them apart (`SCT_HEAP_TRACE`): `allocBlk` flat while `freeBlk` rises is
fragmentation; both rising is retention. The answer is churn plus placement, not retention.

- **Gradual loss is churn.** X3, 2026-08-11: contig fell from 40,948 to 15,348 across one 17-page
  parse while free heap oscillated between 20 and 40 KB and `freeBlk` rose from 16 to 35. Removing
  the regrowth (§8.3) took most of it. A later variant that shrank the word vectors at every slice
  yield brought it back, because each slice then regrew them: the lowest block a parse saw fell to
  3,956 B, and keeping their capacity mid-paragraph restored 12,788 B on the same chapter (X3,
  2026-09-26).
- **Cliffs are placement.** A page drawn from the partial build while the build's working set was
  resident split the largest block from 30,708 to 8,692 in one page (X3, 2026-08-11). One draw
  broke down as page load −6,144, font slots −9,216, scaled-glyph cache −5,120. Releasing the slots
  afterwards returned every byte and contig did not move: bytes coming back is not contiguity
  coming back. Allocating the scaled-glyph cache at reader entry and taking the slots from the
  build arena (`FontCacheManager::ScopedSlotArena`) raised post-build contig from 22,516 to
  40,948. The draw's `Page` now comes from the arena too (`Section::loadPageFromActiveBuild`).
- **Tables cost count, not bytes.** X3, 2026-08-22: table pages allocated 130–215 extra blocks and
  contig dropped from 26,612 to 20,468 for the rest of the build, although nothing was retained.
  At about 95 KB free the same tables did no lasting damage: how much a burst of churn costs
  depends on how tight the heap already is.
- **Anything that outlives a release window pins it.** Task stacks, manifest path strings and
  build-time path strings were each found bounding the freed hole (X3, 2026-09-25 and 26).

### 8.4a Table layout, and the A/B harness

Pooling table line storage on the heap (`TextBlockLinePool`) cut a table page's block churn by
about a fifth, but the pool's own 6 KB reservation cost about 4 KB of contig and took it from
53,236 to 49,140, below the 52,272-byte framebuffer: 51 realloc failures against 0, and every later
page turn became a HALF refresh (X3, 2026-08-22). Reverted. Most of a table page's excess is the
per-cell objects (`TableCell::lines`, `TableRow::cells`, the `TextBlock` objects), not word
storage. On arena builds the cells' line bytes now come from a row block in the lent region
(`ChapterHtmlSlimParser::layoutTableRow`), and so do their lines' `TextBlock` objects where the walk reserve allows
(§9.5); the cells' own objects and lists are still on the heap. A row that stays on its page has its block committed
into the page block, so the packed rows live until their page is emitted: while they wait for their fragment, nothing
in the table may emit the page or move its flow. A TOC anchor in a later row takes no page break and an `<hr>` in a
table draws no rule (they did, and an emit rewound the rows' bytes under them: heap corruption when their lines were
destroyed); `emitPage` drops the rows and stops an arena build that still gets there.

The A/B method that measured it: build with `-DSCT_HEAP_TRACE=1 -DEHP_FORCE_BLOCKING_BUILD` so both
arms take the same path, clear the cache between arms, and compare each arm's excess over its own
prose baseline (the baselines differed by 30 blocks between arms). The contig a run starts from
varies more between runs than many of the effects measured, so compare deltas across one step,
not end-to-end values.

### 8.5 Eliminated approaches

Each was tried or measured and disproved. Re-proposing one costs the same time again.

| # | Hypothesis | What killed it |
|---|---|---|
| 1 | Adaptive tone mapping leaks memory | Free heap flat across the pass. |
| 2 | The image warm pass is the fragmenter; run it before the realloc | Reordered on device (X3, 2026-08-09): the section build alone took contig from 53,236 to 25,588 with no image decoded. The failure only moved earlier. Reverted. |
| 3 | Per-word `std::string` is the parse churn | 92.3 % of words fit the small-string buffer. The churn was vector regrowth (§8.3). |
| 4 | Arena-back `ParsedText`'s line-breaking scratch | Bounded (a block splits at about 96 words). Reuse across paragraphs removed its churn without an arena. |
| 5 | Lower the heap gates so the X3 builds more | No gate fired on the X3. The `Epub` object pinning the framebuffer's block was the cause. |
| 6 | A fixed 16 KB font group scratch removes the prewarm churn | Halved contig, 34,804 to 13,300 (X3, 2026-08-10). Allocated lazily mid-session, it pinned the largest free region; its `.bss` fallback slots also cost 3,712 B of heap ceiling. |
| 7 | Prune footnote pass B by fragment existence | 0 pruned: the "markers" were page-number links whose targets exist. |
| 8 | Tighten `isMarkerText` to cut false positives | `test_inline_footnotes.epub` deliberately has a bare `<a href="notes.xhtml#n3">[3]</a>` with no `epub:type`. |
| 9 | Run footnote pass A inside the section build | No whole-book parse exists, and the build consumes the previews: circular. |
| 10 | Move the section LUT into the build arena | It outlives the arena: it becomes the reader's LUT. |
| 11 | Give every page render an arena | An ordinary render has nothing to lend (the secondary buffer is the AA target). Only a mid-build draw can borrow, from the build's region. |
| 12 | Shrink the font groups to cut the inflate transient | Works, but an 8 KB cap costs 8.6 % more font flash (measured by re-deflating every chunk; an earlier +37.7 % came from a model). Bounding the decode ring instead gave a 4 KB peak for +2.1 % (`bf39ecfcd`). |
| 13 | Delete the table byte budget once rows stream | True per table, false per row: eight 9,200-byte cells are about 72 KB in one row. The 12 KB budget moved to the row (`MAX_TABLE_ROW_BUFFER_BYTES`). |
| 14 | Pool table line storage on the heap | §8.4a: less churn, but the reservation pushed contig below the framebuffer. |
| 15 | Skip the font prewarm for pages drawn mid-build | The fallback costs 5,642 µs a glyph against about 1 µs prewarmed (X3, 2026-08-11): the page would draw slower than the popup it replaces. |
| 16 | The image manifest's `ZipFile`, held open for the build, causes the mid-build cliff | 220 B, contig unchanged (X3, 2026-08-11). |
| 17 | Reserve the shaped store a slab of the lent arena at the parse lane's start | Worked out from §8.2 (2026-11-08, not built): a slab of S bytes moves everything above it up by S. The word cache arms only with 32 KB free (`kRoomBelow` + its tail): 41,428 - S on the X3 allows S up to 8.6 KB, 37,156 - S on the X4 up to 4.3 KB. The 32 KB walk stage fits while the open page block is at most 8,116 - S (X3) and 3,844 - S (X4): gone from the X4 for any slab, from the X3 past 8 KB. The tail moves down by S, so a TrueType miss at a full page (10,844 + 5,000 + 14,700 B) empties the cache from S = 5.3 KB (X3) and 1.1 KB (X4), and it re-arms only between pages. The stress chapter's store is 10 KB; real prose's 4 KB. |
| 18 | Keep the shaped store in the free tail, under the word cache, as the cache is | The tail holds data that may be lost; the store's records are the paragraph's layout. A CFF miss at a full page reaches 30.5 KB, above a store tail at 27.7 KB (X3) or 23.6 KB (X4), so every such miss would throw the records of the paragraph in progress away mid-pass and shape it again. Chunks above the page block, rehomed below it at each page end, would work (they grow only while a shaped paragraph is in flight), but need chunk offsets, a rehome at `releasePageBlock()` before any other allocation, the line's piece views re-derived after `beforeLine_`, and every live `ParsedText` told (the repeat header's cells), for the 4 KB of chunks unless the index moves too. |

### 8.6 Principles

- **Judge a permanent allocation by placement and timing, not by size.** "Allocated once" is not
  "harmless". Row 6 checked that the size was constant and never checked where it would land.
- **`.bss` growth costs the heap ceiling.** Changing a static array's size moves `Total` in the
  `[MEM]` line. Check it.
- **A cache that records a negative result must prove it looked.** A footnote gather that opened
  zero spines once wrote "this book has no footnotes" as a permanent answer.
- **Verify the premise with a measurement before building on it.** The changes that survived were
  each preceded by a measurement that disproved the first theory.
- **A guard with no fixture is a guess.** A table fallback once shipped strictly worse than the bug
  it replaced, with a green suite, because no fixture reached it. Write the fixture that enters the
  branch first.
- **A green suite only covers what the dump prints.** Check that the pipeline dump can see the
  subsystem you changed; anchors, for example, are covered by `AnchorMapTest` and
  `AnchorPageAccuracyTest`, not by the goldens.
- **A probe that samples between units cannot see a spike inside one.** The per-page and per-chunk
  heap samples missed a 9 KB transient inside one chunk; only the allocator's minimum showed it.

---

## 9. How the reader applies the rules

### 9.1 Who borrows and who still releases

Borrow (the lent region becomes an arena):

- Background-B builds only in the borrowed buffer (`EpubReaderActivity::beginBackgroundBorrow`);
  with nothing to lend, it waits. A B build the reader reaches is handed to Background-C together
  with the borrow, without a return and re-borrow.
- Background-C and the blocking build (`compileSectionCache`), §9.2.
- The per-page image warm in `renderContents`, the image lane (`warmPageForImageLane`) and the
  image-header walk, §9.3.
- First-open indexing (`ReaderActivity`): the inflate rings of `Epub::load`'s stream reads, the
  window of each ZIP lookup by name, the OPF's spine idref table (beside the OPF read's own block,
  one pass over `.items.bin` per table-full) and `buildBookBin`'s spine size table (one ZIP
  directory walk per table-full). Both tables are `PassTable`s, 16 B a spine item; with nothing
  lent they take the heap's largest block, and at least 2 KB.
- Home's cover pass and frame cache (`HomeActivity`), and the Library's title parses and cover work
  (`FileBrowserActivity::lendForBackgroundWork`).
- The Library's book-index build (`LibraryBuilder`): every phase but the card walk works in the lent
  region and resets it at each step (`LibraryJoin`, `LibraryPublish`, the author lookups), and an
  author's books are sorted there (`LibraryOrder::sortBySeries`). With nothing to lend, the build is
  abandoned for that visit and tried again on the next.
- The font selector's previews (`FontSelectionActivity::lendPreviewArena`): each uncached preview
  loads its SD font into the lent region (`SdCardFont::useArena`), one block per font, rewound
  after the font is unloaded. With nothing to lend, previews load on the heap.
- The word screen's lookups in a `.dict.dz` (`DictionaryWordSelectActivity`, `LentLookupScratch`):
  the 32 KB inflate window, its working state and the chunk table (`DictZip::Scratch` in arena
  mode), lent once the busy popup is drawn and given back before the definition draws. The chunk
  table is parsed again for every lookup. With nothing to lend, or a region too small for the
  table, they take the heap for the dictionary session as before.
- Book search (`BookSearchActivity`): each chapter's pass, its inflate window and parser state
  (`BookSearch::ChapterSearch`), under the render lock, given back before the list draws. With
  nothing to lend, the chapter is searched on the heap.
- The bookmarks' text anchors (`StarAnchoring`, `EpubReaderActivity::stepStarredPages`): the
  KOReader XPath mappers (`ChapterXPathIndexer`) parse a chapter in the lent region (`ScratchLend`),
  at most one chapter per idle step. The mappers take the region as an option; KOReader sync's own
  push and pull still map on the heap.

Release (the block goes back to the heap):

- The blocking build after a failed Background-C build, and any build with nothing to lend (§9.2).
- On the X4, an in-place build that failed retries released.
- The per-page image warm when nothing can be lent.
- Session-ending paths: sleep (`SleepActivity`), the network memory trim (`NetworkMemoryTrim`),
  serial transfer.
- The pre-reboot pass of `maybeRestartForFragmentedHeap`, which frees both framebuffers
  (`GfxRenderer::releaseFrameBuffersWithScratch`). See
  [contributing/temporary-memory-increase.md](contributing/temporary-memory-increase.md).

### 9.2 The blocking build and the release fallback

`compileSectionCache` lends the secondary buffer to the build as its arena. A released build runs
on the owned 10 KB arena, puts the CSS index, the SAX state and the inflate ring on the heap, and
builds out of the very hole it has to hand back. Measured on the X4 (2026-08-11): the owned arena
ran at 9,224 of 10,240 bytes while a borrowed build of the same book used 28,652 of 48,000. On the
X3 the reader read at 11.8 KB contig after a released build and about 27 KB after a borrowed one
(§8.1).

The build is still released in two cases:

- **The Background-C failure latch** (`forceBlockingBuildSpine_`). C already ran borrowed and
  failed on the heap, so borrowing again would repeat it; the extra framebuffer of general heap is
  the cure. `fallbackToReleasedRebuild` also escalates on purpose when a borrowed build came out
  truncated, CSS-degraded or with a table row demoted, so that layout is not cached. A blocking
  build that ran in the lent buffer goes on to the released one for the same reason where it had to
  leave out the book's style.
- **Nothing to lend**: no secondary buffer, or one already lent elsewhere.

A released build on the owned arena claims its inflate ring first, before the arena and before
setup (`Section::startBuild`). The released hole is often the only block that size, and setup
allocations made first once left the ring nowhere to go: the chapter came up empty and the pins
kept the framebuffer from coming back (X3, 2026-09-26).

Before tearing a failed borrowed build down, `fallbackToReleasedRebuild` logs the arena's
`highWater`, capacity and `failedAllocSize`, plus free and contig. `failedAlloc != 0`: the arena
ran out and the release is earned. `failedAlloc == 0` with `highWater` well under capacity: the
failure was on the heap side.

### 9.3 `image_scratch` and the borrowed region

`image_scratch` (`ImageBlock.h`) is a process-wide decode arena, installed for the length of a pass
with `image_scratch::ScopedArena`. Three places install it:

- the per-page warm in `EpubReaderActivity::renderContents`, which borrows the secondary buffer and
  falls back to releasing it only when nothing can be lent;
- the image lane (`EpubReaderActivity::warmPageForImageLane`), which borrows it between page turns
  and writes caches only (`GfxRenderer::ScopedCacheOnlyImageWrites`);
- `Section::warmAllImageCaches`, now only the pre-reboot pass, which uses the lent region when no
  build is live and a heap arena of `WARM_PASS_SCRATCH_BYTES` otherwise.

There is no eager decode after a build any more: a section needs only image dimensions, and an
image decodes when its page is drawn or the lane reaches it.

The decoders draw their large blocks from the arena and fall back to the heap: the PNG ring and
scanlines (`PngStreamDecoder::setScratchArena`) and the JPEG work pool or progressive workspace
(`JpegWorkPool`).

The heap gates must discount what the arena serves (`image_scratch::canServe`). Borrowing leaves
the decoder a framebuffer's worth less free heap than releasing did, so gates that still charged
for the ring or the pool refused decodes the heap could serve, and every image skipped its `.pxc`
and decoded again on every visit. `minFreeHeapForJpeg()` drops the pool term and the PNG floor
drops to `PNG_DECODE_HEAP_FLOOR_WITH_ARENA` when the arena can serve them. A PNG whose inflated
stream is shorter than the 32 KB window (an icon) is gated on its own need instead
(`PngToFramebufferConverter::decodeHeapNeed`): its rows and ring (on the heap only when the arena
cannot serve them), the decoder object, the ditherer rows and cache bands, 1 KB of small blocks and
8 KB of headroom, never more than the floor. A PNG that fills the window keeps the floors. The gate fix and the
borrow only make sense together. Measured on both panels (2026-08-11): every borrow returned
cleanly, contig stayed flat across the render, and every decode wrote its `.pxc`.

`shouldEnableJpegCache()` charges what caching adds: the band (`PixelCache::bandBytesFor`, 2–4 KB
for a page image), the decode's remaining working set (12 KB) and an 8 KB floor.

### 9.4 Font prewarm transients

- A compressed glyph group streams through a ring sized to its longest back-reference
  (`EpdFontGroup::ringBytes`, at most 4 KB, set by `fontconvert.py`), so the group itself is never
  in memory (`bf39ecfcd`, 2026-08-19). Inflating whole groups had needed up to 32 KB at large
  reader sizes, and capping the group size cost flash (§8.5, row 12).
- The page slots (a buffer and a glyph table per prewarmed font and style, up to
  `FontDecompressor::MAX_PAGE_SLOTS`) are class B between prewarms. During a mid-build draw they
  come from the build arena (`FontCacheManager::ScopedSlotArena`).
- The prewarm's text scan grows in 512-byte steps up to 4 KB per style and asks for each block
  first (`FontCacheManager::recordText`). It used to reserve 4 KB per style up front, and on a
  fragmented heap that reserve aborted the device.
- A page render lends the secondary buffer to its prewarm, as it lends it to an image decode. A TrueType miss takes
  its scratch block and SD page cache from that region per miss (§9.7), and what a miss still made on the heap is
  freed before the black-and-white render (`releaseTtfMissMemory()` in `EpubReaderActivity::renderContents`), not when
  `RenderLock` goes back (#515). Every prewarm lends, not only one with a TrueType set, and `FontDecompressor` takes a
  group's ring from its slot arena, else from the region lent to the misses (`ringArena`, `glyph_miss::Scope`),
  giving it back before the next group; the page slots stay on the heap (#519). On the host the prewarm's heap peak
  loses its largest ring (3,036 B for a Noto Sans 14 sample); on the X3 the prewarm's free low median went from
  43,434 to 45,832 B.
- So the prewarm no longer sets the session's heap minimum (§8.1). Re-measured on the X3 after #515 (Build Through
  test book, `[MEM]` and the per-phase lows of `renderContents`): the session's low sat at about 33 KB, inside
  Background-B's build, and a page render's phases stayed within 1-2 KB of their start:

  | Page render, X3 | start | prewarm low | BW render low |
  |---|---|---|---|
  | TrueType body (BookerlyTTF), glyphs in the store | 50.5 KB | 48.6 KB | 50.3 KB |
  | the same, first page after the glyph store was installed again, before | 50.3 KB | 38.7 KB | 39.9 KB |
  | the same, after | 50.5 KB | 48.7 KB | 50.3 KB |
  | built-in Bookerly | 53.0 KB | 45.0 KB | 49.4 KB |

- Two prewarms cannot lend, because the buffer holds a frame the display needs: a pre-render (the page on screen) and,
  on the C3s, a page that goes out composed one-pass (`prewarmKeepsFrameOnScreen`). Their transients stay on the
  heap; see [two font prewarm transients stay on the
  heap](future_work/memory-and-parsing/two-font-prewarm-transients-stay-on-the-heap.md).

### 9.5 Class D still on the heap

`PixelCache`'s band and `renderFromCache`'s read buffer (both raw `malloc`), the ditherer rows, the
`PngStreamDecoder` object, and the table cell objects (§4, class D). All are strictly nested, so each
could take a scoped arena block. The per-cell objects are the larger lever left; see [per-line and per-cell objects
are still on the heap](future_work/memory-and-parsing/per-line-and-per-cell-objects-are-still-on-the-heap.md).

The per-line objects were the first moved (memory-and-parsing triage §9):

- **A cell's line list is one allocation** (9a, #841). `layoutTableRow` collects a grid cell's lines in one parser
  member, `cellLineScratch_` (`MAX_CELL_LINES` pointers, 256 B on the C3, reserved at the table's first grid row and
  freed at `</table>`), then gives `cell.lines` its exact size. A four-line cell had allocated three times and freed
  twice inside one row's layout. A refusal of either sends the row out as paragraphs, every word kept.
- **A line's `TextBlock` goes where its bytes go** (9b, #851). `TextBlock::make` builds the object in the line arena
  (the page block for prose, the row block for a cell) when the line's room allows, else nothrow on the heap. A
  class-scoped destroying `operator delete` frees only an object the heap made, so `std::unique_ptr<TextBlock>` keeps
  its type at every user.
- **The `PageLine` follows it** (9c, #856). `PageLine::make`, called from `addLineToPage`, places through the same
  rule (`TextBlock::ArenaRoom::placeObject`). `PageElement` has the destroying `operator delete`; the flag it needs
  rides a spare bit of the line's `TextBlock` (`TextBlock::holderInArena`), because a flag in `PageElement` would
  grow every element of a resident page from 8 to 12 B on the C3 (measured with the C3 and S3 compilers).
  `static_assert`s in `Page.cpp` hold `PageElement` at 8 B and `PageLine` at 12 B, and `TextBlock.cpp` holds
  `TextBlock` at 52 B.
- **The walk reserve.** An object in the page block takes room from whatever a page allocates above it later, and
  the image-header walk's 32 KB stage leaves 64 B of the X4's lent region (§8.2). So on a C3-sized region (below
  `WordShapeCache::kLargeArenaBytes`) with an image manifest, an object goes there only while the region keeps
  `EpubImageManifest::kWalkArenaReserve` (34 KB) free after it. While a page's objects hold room their line bytes have
  not given back, line bytes that would cross the reserve go to the heap and give it back (`TextBlock::ArenaRoom`),
  and a grid row whose block is released takes its share of that count with it. A bound on a page's text instead was
  not derivable: up to 16.8 KB with TrueType at 8 pt, and none for SD fonts. The S3's 256 KB region always has room.
- **Stays on the heap:** a drop cap's line (the page block opens with the page's first line, so on a new page it is
  not open when the cap is placed), and every page loaded to be read (`Page::deserialize`): a mid-build draw loads
  its page from the section file (`Section::loadPageFromActiveBuild`), so no live page of a build is ever drawn.
- **Lifetime.** The parser's teardown and `finalize()` destroy the open page's and a table's lines before the page
  block is rewound. On the host `BUILD_ARENA_TRACE` fills a rewound block, and a `PageElement` destroyed after its
  block was rewound aborts; the golden corpus is laid out in a lent region too (every lent case at 52,272 B, 15 books
  at 48,000 B).
- **Measured.** Allocations of one moby-dick build on the host (Windows): 78,775 to 51,452 lent the X3's 52,272 B
  for 9b (78,917 to 51,594 on CI's Linux, `alloc-counts`), then 54,070 to 30,902 for 9c. Lent the X4's 48,000 B,
  where the line bytes give back most of what the objects take: 78,775 to 78,720 for 9b, and 81,338 to 75,341 for 9c
  (each pair against the master of its PR). Heap builds are unchanged, and every golden is byte-identical. On the X3
  (*Through the Brazilian Wilderness*, appendix B, 68 pages, three tables, the method of §8.4a), before and after 9b:
  heap blocks at a page's end, median 348 to 329 on the prose pages and 536 to 471 on the table pages; the build's
  lowest largest free block 23,540 to 28,660 B; no row degraded. The X3 run for 9c and an X4 image-heavy chapter are still to run (see the item above).

### 9.6 Pre-size and chunk the per-page build tables

`st.lut` (4 B a page) and the parser's `paragraphLutPerPage` (8 B a page) grow by one entry per page
for the whole parse. Both reserve `estimatePagesForSpine(inflatedSize)` up front (512 bytes of XHTML
a page, at most 512 pages), so a chapter within the estimate takes one block at setup instead of a
run of allocations interleaved with the parse. Err high: at the old estimate of 1,024 bytes a page,
a chapter of 634 bytes a page doubled both LUTs at page 112 (X3, 2026-09-26).

Past the reserve both grow in chunks (`ChunkedVector`, `lib/Memory`) of at most 1 KB, allocated
nothrow and never copied; the page LUT then moves into the `Section` as it is. As `std::vector`s
they doubled into one block, 8 KB and 4 KB past 512 pages and 16 KB and 8 KB past 1,024, through
the throwing `operator new`: a chapter of a book that is one XHTML file aborted the reader mid-build,
and again at the same page on every reopen (crosspoint-reader PR #3027, a 1,300-page chapter). A
refused chunk stops the build at that page (`ChapterHtmlSlimParser::stopOnFullPageTable`) and the
pages before it are kept as a truncated section, the same exit as a low-heap stop.

The page itself is taken the same way: every parser site gets its `Page` from
`ChapterHtmlSlimParser::ensurePage()`, a nothrow `new`, and a refusal stops the build through
`stopForHeap()` (`streamFailed`, `layoutFailed`, the parser stopped), the pages so far kept and the
section truncated. A bare `new Page()` aborted mid-build, and the next open of the chapter rebuilt
into the same abort.

The other tables a build grows from data take the same exit (memory-and-parsing triage §10). Each asks the heap first
(`heapReserveFor`, `makeUniqueNoThrow`). A refusal during the parse stops the build through `stopForHeap()` with its
pages kept; one at setup keeps the build from starting:

- A page's element table grows through one helper, `ChapterHtmlSlimParser::addPageElement()` (#829). Once the build
  has stopped it refuses every later add (`layoutFailed`), so no line lands behind a refused one. Worst case one
  doubling, 32 to 64 pointers: 256 B on the C3.
- The parser object is made nothrow (`makeUniqueNoThrow` in `Section.cpp`); refused, the build does not start and the
  open section file is removed (#836). The spine's TOC anchors, a `std::vector<std::string>` whose length the book
  decides (a one-file book puts every TOC entry in one spine), are one packed pool `id\0id\0...`, sized in a first
  pass over the TOC and filled in a second (`BuildState::tocAnchorPool`). On the C3s it is one heap block: in the
  lent region a 200-entry pool pushed the X4's 33,792 B inflate ring onto the heap (host, `--arena=48000`). On a
  PSRAM board (`kPoolInRegion`) it takes the build region when it is under a quarter of it. A refusal of both means
  the build does not start: a TOC anchor drives a page break and navigation, so it is never dropped. In front of the
  ids the block has the page each anchor starts on, 2 B an entry. In a book whose headings start no page (Markdown) the
  pool only names the chapter of a page during the build: a refusal does not stop it. `MdScan` cuts a file at 128
  headings, which is 1.8 KB at most.
- The parser's per-element stacks (`inlineStyleStack`, `listStack`, `containerWidthStack_`, `backgroundImageScopes_`,
  `heldBottomSpacing_`, `blockInsetStack_`, `anchorsAwaitingLine_`) grow through one helper,
  `ChapterHtmlSlimParser::pushOrStop` (#842). They are not reserved at setup: that added about 2 KB to every build's
  heap peak and failed `HeapPeakRegression`. After a refusal no pop runs, because `stopForHeap` latches `streamFailed`
  and the element callbacks return at their top.
- A table's growing lists (#845): a row's cells (refused, the row is degraded and its cells go out as paragraphs with
  their text; refused again, the build stops), a laid-out row's cells (refused, the row's paragraph exit), and a
  fragment's packed rows, asked for the exact count the next push needs (refused, the fragment is flushed and the
  heap asked once more). A lost fragment allocation, which used to drop the packed rows silently, stops the build.
- A cell laid out as the page's paragraphs (a nested table's cell, a cell's rest after one, a degraded row's cell):
  no row budget bounds it, as nothing waits for it. It goes out in parts at the main block's split threshold, its last
  line kept for the words to come (`ChapterHtmlSlimParser::layOutParagraphCell`, as `splitLongBlock`), and each block
  in it ends its paragraph. A layout table that nests a chapter built the whole chapter up in one cell text, until the
  C3 refused it a word growth and the build stopped there, everything after the table lost (#832).

Each has a fault-injection host test that walks a refusal over a fixture and checks that nothing aborts and that a
stopped build keeps its pages, marked truncated, or a refused setup leaves no section file
(`ELEMENT_FAULT_INJECTION`, `SECTION_SETUP_FAULT_INJECTION`, `STACK_FAULT_INJECTION`, `TABLE_CELL_FAULT_INJECTION`).
What is left, the parser's `std::string` growth, is the item [throwing allocations left on the section-build path](future_work/memory-and-parsing/throwing-allocations-left-on-the-section-build-path.md).
A line whose `TextBlock` or `PageLine` the allocators refuse stops the build too: `ParsedText::layoutAndExtractLines`
returns false at a refused line, and its callers call `stopForHeap`. Both used to drop the line and go on, and the
chapter was kept without it.

What would otherwise grow without bound is not held in memory: a chapter's ids and printed pages
stream to a file on the card during the parse (`Section::getMarkSpillPath`), from which the section
file's two maps are made at the end, and the book's page list is looked up on the card
(`ChapterPageList`). At most 16 marks wait in memory for the text or the picture behind them.

### 9.7 TrueType miss memory

A TrueType set (`TtfFontSet`) draws a glyph the glyph store does not hold in a scratch block (10,240 B at most, for every
family, and 20,480 B on the boards with PSRAM; 10.4–21.5 KB by the font until 2027-01-01,
[design/large-outlines.md](design/large-outlines.md)) and, in SD mode,
through a 4,204-byte page cache. Every other lookup reads the mapped store, and a section build stores the chapter's
glyphs as it measures them, so a page drawn after its build needs neither. They used to be made at load and held for the
whole book: 10.5–18.7 KB of a reading heap of 28–34 KB on the X3 with a book's fonts loaded, which kept the next-page
pre-render under its floor on nearly every turn.

They are made for a miss now (`TtfFontSet::beginMiss`, spec 5.3 and 8.3):

- in the arena lent to the misses (`glyph_miss::Scope`, `GlyphProvider.h`), for one lookup: a section build's slices
  lend its external arena, a page drawn mid-build the same, the memory ladder's light relief the image-warm arena. The
  lookup reserves a block above whatever the arena's owner holds and releases it before it returns (rule 2), and only
  asks when the arena has room for both, so a refusal never lands in the owner's `failedAllocSize()`;
- else on the heap, held for the misses that follow and freed as `RenderLock` is given back
  (`RenderLock::setReleaseHook`): one allocation per pass, not per glyph (rule 1). A Background-B slice whose arena has
  no room is the exception: it makes the block again in each slice that misses. During layout the lent region has
  about 37 KB free on the X3 (§8.2), so this is rare;
- else not at all: the app frees the built-in fonts' page caches once and the lookup asks again, then the glyph is
  drawn as missing and counted (`glyph_miss::starvedCount`). A build slice that saw one fails the build rather than
  keep a layout with a glyph measured as missing.

Measured on the X3 (2026-10-19, four TrueType families with three of them in SD mode): the reading heap at the
pre-render's gate rose from 28.2–30.1 KB free (13.3 KB largest) to 43.2–45.1 KB (27.6 KB), and Background-B's lowest
heap during a build from 12.9–17.0 KB to 27.8–32.0 KB, with the scratch block and page cache in its arena (high water
12 KB to 27 KB of 52 KB).

A resident build, the X4's in-place build that keeps the secondary buffer and runs on the owned 10 KB arena (§9.2),
lends the misses nothing, so each slice that misses makes at least the scratch block, and in SD mode the page cache,
on the heap. A book whose language is written with the CJK repertoire (`TypographyProfile::cjkRepertoire`) or a shaped
script (`TypographyProfile::shapedScript`: Indic, Arabic, Myanmar) and whose
fonts are a TrueType set therefore never builds in place (`InPlaceBuildGate::admitsResident`, `cjkTrueType` and
`shapedTrueType`): it borrows the buffer from the start, so glyph misses and shaping calls/plans draw in the lent
region rather than the heap. Measured on the X4 (2026-10-23, chapters of 1.5–9.6 KB admitted
at about 67.7 KB free): with the glyph store empty, the first miss took 22,792 B of heap for a CFF family's 17,408 +
4,204 B (the block takes 10,240 B now; not measured again), the heap-backed SAX state held another 9.7 KB, and every build fell to 8–20 KB, under the parser's hard floor
or the between-slice guard (`RESIDENT_BUILD_ABORT_*`), and was thrown away for a borrowed rebuild, once or twice per
chapter; with every glyph stored, a Japanese chapter still fell to 28.9 KB at the guard. Such a build would need about
79–89 KB free at its start, more than the reading heap reaches. Every other book keeps its floors: built-in and .cpfont
fonts make no miss memory, and single-slice Latin chapters in two TrueType families built in place and finished with
the store empty and full, without the indexing popup a borrowed build draws first (about 0.54 s).

---

## 10. IRAM is heap

On the C3, code linked into IRAM (`.iram0.text`) is carved from the same internal SRAM as the heap: the heap starts
where IRAM ends, rounded up to 512 B. Every kilobyte of IRAM is a kilobyte of heap at boot.

**What the C3 links into IRAM.** Up to ESP-IDF 5.5 the stock Arduino libraries' `sections.ld` kept all of FreeRTOS,
the ring buffers and the (unused) RMT interrupt handlers there; from ESP-IDF 6 on only the RMT handlers. C3
environments now rebuild the Arduino core's ESP-IDF libraries from source via `[firmware_tuned]` `custom_sdkconfig`
(`platformio.ini`, see [design/c3-core-rebuild.md](design/c3-core-rebuild.md)), and link with
`ld/esp32c3-iram-budget/sections.ld` patched onto that rebuilt core, which moves:

| Code | IRAM before | after |
|---|---|---|
| FreeRTOS: task create/delete, timers, event groups, queue create/delete, the scheduler's start | 14,298 B | 7,504 B |
| Ring buffers: all but the FromISR functions | 4,792 B | 3,026 B |
| RMT interrupt handlers (no RMT channel is ever created) | 2,698 B | 360 B |

`.iram0.text` 72,076 → 61,198 B; X3 boot heap 68,624 → 79,744 B (2026-11-09). Moving all of FreeRTOS's non-ISR
functions freed 4 KB more, and made every chapter build 2.4-4% slower: the calls this firmware makes on every SD
access, render and loop turn (queue send/receive, semaphores and recursive mutexes, task notifications, scheduler
suspend/resume) stay in IRAM through `tools/iram-budget/keep_in_iram.lf`.

**How it is made.** `tools/iram-budget/gen_sections_ld.py` runs ESP-IDF's own ldgen against the C3 core's libraries
(rebuilt from source under `[firmware_tuned]` `custom_sdkconfig`), with the linker-only Kconfig options of
`tools/iram-budget/options.txt` flipped and the keep list added as a fragment of its own. Since ESP-IDF 6 the core
itself puts the FreeRTOS and ring buffer functions in flash, so the options left are the two for the RMT handlers. The
generated script is checked in; `scripts/iram_budget.py` (a post: script, C3 envs only) swaps it into the link in place
of the rebuilt core's `sections.ld`.

**After a platform or `custom_sdkconfig` update.** The generated script records the sha256 of the core's `sections.ld` it was derived
from, and `scripts/iram_budget.py` stops the build when the installed one differs (or the flash mode is not DIO).
Regenerate: update the IDF commit in `tools/iram-budget/fetch_idf.sh` to the one in
`framework-arduinoespressif32-libs/versions.txt`, fetch, run `gen_sections_ld.py --check` (it must reproduce the
platform's file line for line, its build path and empty lines left out), then `gen_sections_ld.py`, and re-check that
every option is still linker-only.

**The safety rule.** While a flash erase or write runs (glyph store installs, OTA, NVS), the cache is off and only
IRAM code runs: the flash driver, and interrupts registered with `ESP_INTR_FLAG_IRAM` with everything they call. Code
that may run then must stay in IRAM; code that never does may leave. None of this firmware's interrupts is
IRAM-flagged; a new one that is, and calls into FreeRTOS, may call only FromISR functions. `tools/iram-budget/SAFETY.md`
lists the interrupts, their callees' placement, and every remaining IRAM call into flash.
