# EPUB TOC Anchor Navigation

This document describes how the reader handles EPUB Table of Contents (TOC) entries that use fragment anchors to point into spine files, enabling navigation to sub-chapters within a single XHTML file.

## Background: EPUB spine and TOC structure

An EPUB's **spine** is an ordered list of XHTML files that define reading order. The **TOC** (table of contents) maps chapter names to positions in the spine, optionally with fragment anchors (e.g. `chapter1.xhtml#section-5`).

Two layouts are relevant here:

- **1:1** -- one TOC entry per spine item (most common, no anchors needed)
- **Multi-TOC-per-spine** -- multiple TOC entries point into a single spine file using fragment anchors (e.g. Moby Dick from Project Gutenberg packs 3-9 chapters per file)

Spine items before the first TOC entry (cover pages) and after the last (appendices, copyright) have no TOC entry of their own.

## BookMetadataCache and TOC-to-spine mapping

`BookMetadataCache` builds the mapping between spine items and TOC entries at epub open time. Key details:

- Each `SpineEntry` has a `tocIndex` field set during cache building. For spines with no matching TOC entry, `tocIndex` inherits the previous spine's value (`lastSpineTocIndex`). This means orphan spines (cover pages, appendices) are treated as continuations of the nearest preceding chapter.
- `getTocIndexForSpineIndex(i)` returns the stored `tocIndex` for spine `i` -- a file seek into BookMetadataCache, not computed on the fly.
- `getTocItem(i)` returns the TOC entry (title, spineIndex, anchor) for TOC index `i` -- also a file seek per call, not cached in memory. Code that queries TOC metadata in a loop should cache the results locally first.
- `getSpineIndexForTocIndex(i)` does the reverse lookup (TOC index to spine index).

### Cached TOC reliability flag

`hasReliableToc()` answers whether the TOC has enough spine coverage (>=25% of spines referenced) to drive chapter UX, with short-circuits for `tocCount <= 0` and the "large book with one TOC entry" pathology.

The result is computed once during `buildBookBin` (folded into the existing `spineIndex->tocIndex` scan, so no extra disk pass) and persisted as a single byte in book.bin's header A. `Epub::hasReliableToc()` reads `BookMetadataCache::isTocReliable()` and caches the answer in `tocReliability` (a `TocReliability`: Unknown, Reliable or Unreliable).

This matters because the check used to recompute the answer on demand by calling `getTocEntry(i)` for every TOC entry, which does two SD-card seeks per call. On a 2858-entry web-novel TOC that was ~5700 seeks (~7 seconds) added to first-page latency. `BOOK_CACHE_VERSION` was bumped for this layout change; an older cache is rebuilt on next open.

## Section cache file format

The section cache (`.bin`) stores pre-rendered page data for a spine item. The file layout:

```
[header: version, render parameters, status byte (parse complete + degraded flags), pageCount,
         pageLut / anchorMap / pageBreakMap / paragraphLut offsets]
[serialized pages...]
[page LUT: array of uint32_t file offsets, one per page]
[anchor map: uint16_t count, then (string, uint16_t) pairs]
[page break map: uint16_t count, then (uint16_t pageIndex, string label) pairs]
[paragraph LUT: uint16_t count, then per page uint32 visibleTextOffset, uint16 paragraphIndex, uint16 listItemIndex]
```

[file-formats.md](file-formats.md#sectionbin) has the field-by-field header table.

The header size is defined by `header::kSize` (computed from the per-field `header::*` offsets) and validated with a `static_assert` in `Section::writeSectionFileHeader`. Several functions read the header independently and must stay in sync:

- `loadSectionFile` -- full section load, reads header + builds TOC boundaries from anchor map
- `getPageForAnchor` -- seeks directly to anchor map offset from header
- the page-break-map and paragraph-LUT readers -- seek to their own header offsets
- `writeSectionFileHeader` -- writes the header during cache creation

When modifying the header layout, bump `SECTION_FILE_VERSION` to invalidate stale caches and update all read paths.

## Anchor-to-page mapping

### Recording anchors during parsing

`ChapterHtmlSlimParser` records every HTML `id` attribute and its corresponding page number into `anchorData` (a flat `std::vector<std::pair<std::string, uint16_t>>`). Recording is deferred via `pendingAnchors_` until `startNewTextBlock()` (a table row's until its start tag), after the previous text block is flushed to pages via `makePages()`. This ensures `completedPageCount` reflects the correct page. All ids that stand before one block wait together (`<section id="c3"><h2 id="t3">`), and each names that block's page.

On the normal path the records are spilled to a scratch file on the SD card as they are recorded, and `Section::createSectionFile` copies them into the section cache when the build ends (`copySpill`). The resident vector only holds them if the spill file cannot be opened. The serialized map is the same either way.

For TOC anchors specifically, `startNewTextBlock` also forces a page break before recording (`breakPageBeforeTocAnchor`), so chapters start on fresh pages rather than mid-page. A page that shows nothing yet (empty, or lines of no-break spaces) counts as fresh. Not while a table's rows wait in its fragment packer: they were laid out for the page in progress (on an arena build in its arena block, which emitting the page rewinds), and a table is placed by its rows, as a CSS page break inside one is not taken either. A TOC anchor in a later row (a `<tr>`'s or `<td>`'s id, or the id of a block in a cell) then names the page its row is placed on (`commitPendingRow`); one before the table's first row still starts the table on a fresh page. The parser receives the spine's TOC anchors packed into one pool (`tocAnchorPool`, `"id\0id\0..."`) from the section build's setup.

### On-disk format

The anchor data is serialized at the end of the section cache file (`.bin`), after the page LUT. The header stores the anchor map offset. Format:

```
[uint16_t count]
[string anchor_1][uint16_t page_1]
[string anchor_2][uint16_t page_2]
...
```

This data serves two purposes:
- **Footnote navigation** (`getPageForAnchor`): on-demand linear scan for a single anchor
- **TOC boundary resolution** (`buildTocBoundariesFromFile`): scan matching only TOC anchors

### Data structure choices

All anchor storage uses flat vectors, not `std::map` or `std::set`. On the ESP32-C3, each `std::map`/`std::set` node requires its own heap allocation, causing fragmentation. Vectors use a single contiguous allocation. The entry counts are small enough (typically 1-10 TOC anchors per spine, dozens to hundreds of total anchors) that linear scans are faster than tree lookups at these sizes.

## TOC boundaries in Section

When a section is loaded or created, `Section` builds an in-memory `tocBoundaries` vector mapping each TOC entry in that spine to its start page. This is a small vector (1-3 entries typically) that enables O(1) lookups without file I/O.

### Two build paths

**From in-memory anchors** (`buildTocBoundaries`): Called after `createSectionFile` when the parser's anchor vector is still in memory. Iterates TOC entries and does linear scans against the anchor vector.

**From disk** (`buildTocBoundariesFromFile`): Called from `loadSectionFile` when loading a cached section. Takes the hashes of the TOC anchors first (8 bytes an entry in one block, as a book in one file has hundreds of them; `getTocItem()` does file I/O to `BookMetadataCache`), then streams through on-disk anchors matching only those, stopping early once all are resolved. Uses a reusable `std::string` buffer to avoid per-entry heap allocation.

The two functions are kept separate because their iteration patterns differ fundamentally: in-memory iterates TOC entries with inner scans of anchors, while the disk path iterates disk entries with inner scans of the small TOC anchor set.

### Early exit optimization

If no TOC entries in the spine have anchors (`unresolvedCount == 0`), both functions return immediately without storing any boundaries. `getTocIndexForPage` falls back to `epub->getTocIndexForSpineIndex`, which gives the correct answer for the common 1:1 case.

### Entries without a place of their own

An entry whose place the file does not have (a wrong link, or a build that stopped before it) gets no boundary. Only the
file's first entry is always there, at page 0 if need be, as what stands before the others needs a name. The boundaries
are in the order of the pages, not of the TOC: the entry after or before is the one that starts on a later or an earlier
page.

### Query methods

- `getTocIndexForPage(page)` -- binary search on sorted `tocBoundaries` to find which chapter a page belongs to
- `getPageForTocIndex(tocIndex)` -- linear scan to find a chapter's start page
- `findPageForTocIndex(tocIndex)` -- the same for a jump: without boundaries (no heap for them) it looks in the anchor map on the card
- `getPageRangeForTocIndex(tocIndex)` -- returns `[startPage, endPage)` range for a chapter within this spine

All but `findPageForTocIndex` are in-memory, no file I/O.

### While the chapter is being laid out

There are no boundaries yet, and the pages laid out so far are already on screen. The parser notes the page of each
contents-list anchor as it records it (`ChapterHtmlSlimParser::setTocStarts`: two bytes an entry, in the block of the
packed anchor ids), and `getTocIndexForPage` names a page after the last one up to it (`lastTocAnchorUpTo`), without a
read of the card for the anchors. A Markdown book is laid out without that list where the heap has no room for it, as
its headings start no page: a page then has the name of the file's first entry until the file is laid out.

## Chapter navigation in EpubReaderActivity

### Chapter skip (long-press)

Navigates by TOC index, not spine index. `ChapterJump` works the jump out and `jumpToChapter()` carries it out:
`entryAt()` says which entry the reader is in, `toNeighbour()` where the one after or before it is.

- **Same-spine skip**: Resolves the target page via `getPageForTocIndex` entirely in memory
- **Same spine, still being laid out**: goes to the entry's page if the build has it. Else the target is the entry
  (`EpubNavigationTarget::makeTocIndex`), the build goes on, and `stepCurrentSectionBuild()` finds the page. The reader
  is in that entry from the press on, so a second press leads one further.
- **Same spine, the file cut short for want of memory**: goes to the entry's page only where the file is sure to have it
  (`EpubNavigationTarget::isIn()`). Else the file is entered anew, as for any other target, and laid out first if it is
  still to be (`docs/background-rendering.md`, *A cache that is less than the chapter*). Meanwhile a skip forward does
  not pass the entries behind the cut (`restToCome`). If that layout stops before the entry too, the jump ends on the
  file's last page, where its text stops, and the next skip forward goes on in the next file.
- **Cross-spine skip**: the target is the entry, resolved after the target section loads in `render()`
- **Forward past last TOC entry**: Jumps to end-of-book (spine index clamped in `render()`)
- **Backward before first TOC entry**: Jumps to the spine before the current chapter's first spine (clamped to 0 in `render()`)
- **No TOC entry for spine**: Falls back to spine-level skip
- **Forward from a page before the file's first entry** (a title page, a preface): to that entry, not past it
- **An entry that names no file of the book** (spine index -1, in the contents of a sample): passed over
- **The entry is not known**: the press does nothing, as a page turn then. That is a file of several entries, being laid
  out, with a target the build has not come to (a place in the text after a change of size, a link).

### Chapter selector

The chapter selection activity receives `currentTocIndex` (per-page, not per-spine) so it highlights the correct sub-chapter. Returns `ChapterResult` with the entry chosen, and the reader goes there as by a skip (`ChapterJump::toEntry()`).

### Footnote navigation

Uses the existing `pendingAnchor` mechanism from the footnote anchor navigation commit (4d222567). `getPageForAnchor` does an on-demand linear scan of the on-disk anchor data. This is separate from TOC boundaries -- it reads all anchors (not just TOC ones) and is only called for footnote jumps.

### Status bar

Uses `getTocIndexForPage()` for the chapter title, so the status bar shows the correct sub-chapter name when reading a multi-TOC-per-spine file.

## Orphan spine handling

Spine items without a TOC entry inherit the previous spine's `tocIndex` in `BookMetadataCache`. This means:

- Pre-TOC spines (cover pages) may have `tocIndex == -1` if they're before any chapter
- Post-TOC spines (appendices, copyright) inherit the last chapter's `tocIndex`

The chapter skip logic guards against `curTocIndex < 0` and falls back to spine-level navigation.

## Implementation pitfalls and edge cases

### Anchor recording timing

The `pendingAnchorId` deferred recording pattern is critical for correctness. Anchors must be recorded *after* `makePages()` flushes the previous text block (so `completedPageCount` reflects the right page) but the TOC page break must happen *before* recording (so the anchor lands on the new page). Both of these happen inside `startNewTextBlock()`. An earlier design used a `recordAnchor` lambda called at various points in `startElement()`, but this had wrong timing for headings and block elements -- `startNewTextBlock` would consume `pendingAnchorId` before `recordAnchor` could force the page break. Moving all page-break logic into `startNewTextBlock` fixed this.

### pendingAnchorId overwrite on consecutive elements

If two elements with `id` attributes appear before any `startNewTextBlock` call (e.g. nested divs), the second `id` overwrites `pendingAnchorId` and the first anchor is never recorded. This is a known limitation inherited from the footnote anchor navigation commit (4d222567) on master. In practice, TOC anchors are on chapter headings which trigger `startNewTextBlock`, so this doesn't affect TOC navigation.

### wordsExtractedInBlock reset on empty block reuse

When `startNewTextBlock` reuses an empty text block (the early-return path), `wordsExtractedInBlock` must be reset to 0. Without this, footnotes in the reused block could be assigned to wrong pages based on stale word counts from a prior block.

The count is stale before that reset, too: a grid table, an `<hr>`, a box's close and a background picture lay the block before them out (`makePages`) without starting a new one, and the count of its tokens stands until the next block resets it. An inline id queued in between (`<table>..</table><span id="x"/><p>..`) therefore waits at index 0, the next line, whenever the block holds no token and no partial word (`inlineAnchorWordIndex`); counted on from the stale count it waited for that many tokens more of the next paragraph, a page or more into a long one (#846).

### getTocItem() does file I/O

`epub->getTocItem()` reads from `BookMetadataCache` via file seek on every call. This is why `buildTocBoundariesFromFile` caches the TOC anchor strings into a small vector before entering the disk scan loop -- otherwise the inner loop would do file I/O (BookMetadataCache) for every on-disk anchor entry.

### Defensive sort on tocBoundaries

`tocBoundaries` is sorted by `startPage` after building. In well-formed EPUBs, entries are already in order (TOC follows document order). The sort is a safety net for malformed EPUBs where TOC entries might be out of document order. With 1-3 entries it has no measurable cost.

## Test epub

`scripts/generate_spine_toc_edges_epub.py` generates `test/epubs/test_spine_toc_edges.epub`, a purpose-built epub that exercises spine/TOC relationship patterns. See the script header for the full list of edge cases covered.

## Printed-page labels (status bar hint)

The status bar can show the printed-book page number for the current rendered page in addition to the device-relative `currentPage/pageCount` counter, e.g. `(42) 137/305  18%`. The printed-page label is sourced from the EPUB itself; the device counter remains authoritative for spine pagination.

### Three input formats

The reader accepts printed-page data from three places, in priority order:

1. **Inline `doc-pagebreak` markers** in the XHTML (EPUB 3 accessibility convention): any element with `role="doc-pagebreak"` or `epub:type="pagebreak"`. The visible label is read from `aria-label`, falling back to `title`, falling back to the label the NCX/nav/page-map gives the marker's `id`. An element that only the list calls a page break takes the list's label, whatever its `title` says.
2. **EPUB 3 `<nav epub:type="page-list">`** in the nav document (`TocNavParser`).
3. **NCX `<pageList>`** (EPUB 2 extension) and **`page-map.xml`** (EPUB 2.01, a separate top-level manifest item with media-type `application/oebps-page-map+xml`), both parsed by `TocNcxParser` / `PageMapParser`.

Only one of (2), (3a), or (3b) writes the cache file `<book-cache>/pagelist.bin`. The nav parser runs first; the NCX page-list is written only if the nav parser found nothing. The NCX is read only where the nav is missing or lists under half of the chapters: a full nav without a page list next to an NCX with one gives the book no page list. The page-map parser runs last and is skipped if `pagelist.bin` already exists. Inline `doc-pagebreak` markers always take effect in addition to the cache file (they are matched at chapter parse time, independent of the cache).

### pagelist.bin format

Written once per book at index time; consumed once per section build. Format:

```text
[uint16_t entryCount]
[String href][String anchor][String label]    // repeated entryCount times
```

`href` is the normalised spine href (e.g. `OEBPS/c9_split_000.xhtml`). `anchor` is the fragment id (empty for "start of file"). `label` is the visible printed-page label (e.g. `"42"`, `"iv"`).

### Section parse path

When a section build sets up its parser (`Section::runBuildSetup`), it opens `pagelist.bin` for the chapter (`ChapterPageList`). One pass over the list finds the entries whose `href` is the current spine item's, and keeps where they stand in the file and a filter of their ids (2 KB at most); the entries themselves stay on the card, because a book that is one file brings its whole list. During parsing, an element whose `id=` passes the filter is looked for in the list, from where the last one was found on; one that is there is treated as if it carried an inline `doc-pagebreak` marker. The NCX/nav/page-map "start of file" entries (empty anchor) emit their label on the very first element of the chapter.

A printed page starts with what follows its mark. So the mark's number and id wait (`addPrintedPage()`) for the next text the page shows, past any the book hides, or for the next picture. Text gives the mark its place in the chapter, counted in visible bytes (`VisibleText.h`); a picture has no such place and gives it the page it is put on. The marks go to `labels_<spine>.tmp` one by one, in the text's order; what waits in memory is the few with nothing after them yet, 16 at most. When the chapter is laid out, `Section::copyPrintedPages()` walks them along the pages' starts and writes each number, and each id, with the page that holds the mark's place. A jump to a mark's id during the build asks the same file. The ids of marks do not count against the 1,024 a chapter keeps of other elements. Up to section version 162 number and id named the page reached when the mark was parsed, the page before wherever the text after it began a new one.

### Section cache storage

The section cache file (`section.bin`) gained a `pageBreakMap` block: `uint16_t count`, then for each entry `uint16_t pageIndex` + `String label`. The header carries a `pageBreakMapOffset` between `anchorMapOffset` and `paragraphLutOffset`. While the chapter is laid out the entries go to a scratch file (`labels_<spine>.tmp`), which is copied into the block at the end. The block is not loaded: `Section` keeps where it is and how many entries it has.

### Status bar lookup

Both queries read the block through a small window, once for a page: what they found is kept for the last two pages asked about. A failed read shows no label and is not kept.

`Section::getPrintedPageLabelForPage(devicePage)` returns the parenthesised label (e.g. `"(42)"`) for the rendered device page if one or more printed-page anchors land on it. When several labels co-occur on a single device page (short page contains both `page_7` and `page_8`), the result collapses to `"(7/8)"`. Returns `nullopt` when no printed-page anchor falls on this exact device page — in that case the status bar shows only the device counter.

### Sleep overlay lookup

`Section::getPrintedPageLabelFromCache(bookCachePath, spineIndex, page)` is a standalone helper used by `SleepActivity` — it reads the printed-page label directly from `section.bin`'s page-break map without instantiating a `Section` or supplying render parameters. It looks in that spine's bucket of the sections cache (`Epub::spineCacheDir`), finds any cache variant for `spineIndex` (all variants share the same printed-page anchors since those are content-derived), reads its `pageBreakMap` block, and returns the same `"(42)"` formatting as the in-memory query. The function is version-guarded against `SECTION_FILE_VERSION` so a cache from a different layout is skipped silently. Cost: one extra `section.bin` open per sleep entry, skipped when no cache exists.

### "Jump to printed page" navigation

The reader menu exposes a `STR_GO_TO_PRINTED_PAGE` entry, gated on the book having at least one integer-parseable label in `pagelist.bin` (roman-only or empty page lists hide the menu item). Selecting it opens `EpubReaderPrintedPageInputActivity`, a numeric input dialog:

- Up/Down adjust the digit under the cursor by ±1 (with carry). PageBack/PageForward mirror Up/Down so the physical page-turn buttons still work.
- Left/Right move the cursor between digits.
- Confirm returns a `PrintedPageResult { std::string label }`; Back cancels.
- Pre-fills with the printed-page label currently shown on the status bar (stripped of parens), falling back to the lowest integer label in the book.
- Shows the valid integer range underneath ("Range: 1 - 305") and a step hint.

On confirmation, `EpubReaderActivity` resolves the typed label by linear scan through the loaded `pagelist.bin` entries to recover `(href, anchor)`, calls `Epub::resolveHrefToSpineIndex` to get the target spine, and sets `navTarget = NavigationTarget::makeAnchor(anchor)` (or `makePage(0)` for top-of-file entries). The existing anchor-jump infrastructure in the renderer then handles the actual page-resolution and section load. Labels that exist in the dialog's integer range but skip in the book's `pagelist.bin` (e.g. publisher omitted page 17) are logged at DBG and the reader stays put — no navigation happens.

## Performance characteristics

- **Per page turn**: All in-memory. `getTocIndexForPage` (binary search on 1-3 entries), `getTocItem` for title (one file seek to BookMetadataCache -- noted as a future optimization opportunity).
- **Section load**: One file open for the section cache. `buildTocBoundariesFromFile` scans the anchor map for a few TOC entries with early exit.
- **Footnote navigation**: One additional file open to scan the anchor map for a single anchor.
- **1:1 TOC-to-spine (common case)**: No overhead. `unresolvedCount == 0`, `tocBoundaries` stays empty, all queries fall back to spine-level methods.
