# TXT and Markdown: a sliced page index (design, 2026-12-02)

Approved by the user on 2026-12-02, Markdown headings included.

## Why

- Opening a TXT or Markdown book builds its page index inside `render()`, on the render task, holding the render lock
  for the whole build (`TxtReaderActivity::render` -> `initializeReader` -> `buildPageIndex`,
  TxtReaderActivity.cpp:120-184; Markdown the same, MdReaderActivity.cpp:239-258, 803-842).
- Back, Home, sleep and orientation all wait for that lock. On the X3, after #992: 1.2 s for a 24 KB file, 8.4 s for a
  168 KB file (`txt-index-timing-x3` memory), and longer for bigger files.
- Markdown also reads and parses the whole file for its headings on every open, cache hit included
  (`scanHeadings`, MdReaderActivity.cpp:115-209, called at 244-248).
- From reading the code, not reproduced: during a first open the total is 1 (`LineReaderActivity.h:30`) until the
  build ends, so a page-forward press reaches `launchFinishedBookFlow()` (LineReaderActivity.cpp:288-305), whose
  `saveProgress()` reads `pageOffsets` while the render task is still growing it.

The user asked for indexing sliced like EPUB's section builds.

## Goals

- The device stays responsive while a TXT or Markdown index builds: Back, Home, sleep, orientation and page turns
  are never held up for longer than a slice.
- A first open draws page 1 at once, with no popup.
- A cached open does no whole-file pass, Markdown included.
- The finished-book flow starts only once the index is complete.

## Non-goals

- Moving TXT onto the EPUB pipeline (`docs/future_work/txt-pipeline.md` stays parked).
- Making the layout itself faster, or the index smaller.
- Saving a partial index, or resuming a build across opens.
- New navigation (go to page or percent).
- The heap cost of `pageOffsets` on very large files: unchanged.
- Pictures in Markdown (decided with the user, 2026-12-03). The reader shows `![alt](path)` as `[alt]`
  (`lib/Md/MdParser.cpp`) and decodes nothing, so the build has no image lane. Most Markdown pictures are web links:
  showing them would mean a download, a Wi-Fi session from inside the reader. If pictures come later, a page's height
  needs the picture's size before the index can count it.

## Anti-goals (failures even if the code works)

- A partial or stale index saved as complete.
- A page drawn with a different layout than the index it is numbered by.
- The finished-book flow, or a "last page" state, before the index is complete.
- A cached open that is slower than today.

## Approaches

| Approach | Trade-off | Chosen |
|---|---|---|
| A. Slice the build inside the line readers, on the loop task, like EPUB lane C | Covers TXT and Markdown with one mechanism; keeps the index format | **Yes** (user) |
| B. TXT onto the EPUB pipeline (`txt-pipeline.md`) | Slicing and EPUB features for free, but a much larger project, and Markdown would still need A | No |

## Design

### Where the build runs

- The build moves out of `render()`. `LineReaderActivity::loop()` runs it in slices when no input is waiting:
  - under `RenderLock` taken with a try-lock, so a slice never waits for a render pass and render passes never see a
    half-written step;
  - with `HalPowerManager::Lock` for full clock;
  - one slice per loop pass, with EPUB's budget (`BG_BUILD_BUDGET_MS`, 40 ms), checked between pages.
- A page turn waiting for the lock wins over the next slice (EPUB's `InputFirst` rule for the chapter the reader is
  in).
- While a build runs the activity asks for a fast loop (`skipLoopDelay()`) and holds off auto-sleep
  (`preventAutoSleep()`), as EPUB lane C does. Sleep itself still works: it is a transition, not a timeout.
- The step is a function of saved state (the next offset, the page offsets so far, Markdown's carried state and its
  headings so far), so a slice resumes where the last one stopped. It is host-tested.

### What the reader shows

- The reader's position is a byte offset: the saved one, or 0 on a first open.
- The page holding that offset is drawn as soon as the index covers it: page 1 after the first slice of a first open.
  Until then the "Indexing" popup is shown, as today, with Back and sleep working. That happens only when the
  position lies beyond what is laid out: a saved position after a font, margin or orientation change, or a reader
  turning faster than the build.
- While the build runs the status bar shows the total as an estimate with a leading "~" (`pageCountApproximate`, as
  EPUB does mid-build): pages so far scaled by the file size over the bytes laid out.
- Page turns: back always works. Forward works while the next page is laid out; otherwise the turn waits for the
  next slice. The finished-book flow runs only when the build is complete and the reader is on the last page. Jumps of
  ten pages clamp to the pages laid out so far.
- Progress saves, bookmarks and the reading statistics use the page number, which is known for every page laid out.
  The percent uses the estimated total while building.

### The cache

- Written once, when the build completes, as today. Leaving the book mid-build drops the partial build, as EPUB does.
- TXT: the format and `CACHE_VERSION` (2) are unchanged.
- Markdown: the headings move into the cache, so a cached open reads no more of the file than its index. Its version
  goes from 11 to 12.
- Orientation or any layout setting that the cache checks starts a new build, aimed at the page holding the current
  offset.

### Markdown headings

- The heading scan runs inside the same slices as the page layout, so a first open does one pass over the file.
- A cached open reads the headings from the cache.
- The ToC opens with the complete list. Confirm during a build shows the "Indexing" popup until the build completes,
  then opens the ToC (Back cancels).

### Cancellation

- Closing the book, Back, Home, sleep and an orientation change drop the build state in `onExit()` or where the
  orientation is applied. Nothing is written.

### A separate fix: the sleep screen's TXT page count

- `SleepActivity` reads the TXT index's page count at byte 32 (SleepActivity.cpp:834). The writer puts it at byte 26:
  magic 4 + version 1 + file size 4 + four `int32` fields + alignment 1 (TxtReaderActivity.cpp:484-492). So the
  overlay's "page X of Y" uses a garbage total. One commit: the reader and the writer share the offset.

## Constraints

- C3: no new large buffers. Slices reuse today's 8 KB chunk per page. The render task's stack (10 KB) is no longer
  involved; the loop task's is 16 KB.
- The page offsets and headings are touched only on the loop task (slices, page turns, progress saves) and under the
  render lock (render passes), so no new locking is needed.
- Integer maths only: the reader sources are in `FLOAT_FREE` (`scripts/check_no_float.py`).
- `render()` only reads and draws; it never builds.

## Verification

- Host tests:
  - the step function: the result of many small slices equals the result of one unbounded run, for TXT and for
    Markdown (carried code-block and table state, headings), under `host_clock::Ticking`, asserting more than one
    slice;
  - coverage: when the page holding an offset is known, and the estimated total;
  - the sleep screen's page-count offset against the writer's layout.
- Device, X3 (the 24 KB and 168 KB files of the `txt-index-timing-x3` memory):
  - a first open draws page 1 at once; Back, sleep and page turns work during the build; the total firms up and the
    cache is written;
  - a cached open is as fast as before;
  - a font-size change with a saved position deep in the book shows the popup until that page is laid out;
  - a Markdown file: the same, plus the ToC during and after the build, and a cached open without a heading scan;
  - the sleep screen's "page X of Y" for a TXT book.

## Left to the builder

- Names, where the step lives (`lib/Txt/` or next to the readers), and how TXT and Markdown share it.
- Whether to reuse `InputFirst` and `BG_BUILD_BUDGET_MS` as they are or through a small shared header.
- The exact layout of the Markdown headings in the cache.
