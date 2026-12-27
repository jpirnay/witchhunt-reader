# Section Indexing Workflow

A "section" is one spine item (typically one chapter) laid out into pages for a specific set of rendering parameters. The section cache is the heaviest computation in the reader — parsing EPUB XHTML, applying CSS, measuring glyphs, breaking lines and pages, and writing all of that to SD takes several seconds. Getting it right once and reusing it on every subsequent open is what keeps page turns fast.

## Cache identity: the property hash

The section cache filename is `{cachePath}/spines/{spineIndex / 32}/{spineIndex}_{propertyHash:08x}.bin` (`Epub::spineCacheDir`). The per-spine caches sit in buckets of 32 spine items because a FAT open scans its directory linearly: the single flat `sections/` directory older firmware used held two files per spine item, 3400+ entries on a book with 1700 spine items, all scanned on every section open. The book-keyed inflated XHTML (`html_{spineIndex}.bin`) and the build's anchor spill share the bucket.

The property hash (`Section::calculatePropertyHash`) is 32-bit FNV-1a over a packed buffer of the rendering parameters in `Section::BuildParams` that affect layout. These twelve are always in it:

| Parameter | Type | Effect on layout |
|---|---|---|
| `fontId` | `int` | Glyph metrics, advance widths |
| `lineCompression` | `TextScale` | Line-height multiplier |
| `extraParagraphSpacing` | `bool` | Extra gap between paragraphs |
| `paragraphAlignment` | `u8` | Justify / left / center / right |
| `viewportWidth` | `u16` | Line break positions |
| `viewportHeight` | `u16` | Page break positions |
| `hyphenationEnabled` | `bool` | Hyphenation at line end |
| `fontSizeNormalization` | `bool` | Near-body font sizes (within ±10 %) render as body text |
| `embeddedStyle` | `bool` | Whether book CSS is applied |
| `bionicReadingEnabled` | `bool` | Bold-prefix word transform |
| `inlineFootnotePreviews` | `bool` | Footnote text expanded inline; when on, `INLINE_FOOTNOTE_PREVIEW_LAYOUT_VERSION` is hashed too |
| `imageRendering` | `u8` | Image scaling policy |

The others go in only when they differ from their default, so a layout made before the parameter existed keeps its hash: widow and orphan control when off, the book's line-height floor, the book's font families (with its style on), the vertical-text request when not Off, the hyphenation patterns' key, the body size (with normalisation and the book's style on, when not 100 %) and the paragraph indent when not Book's Style. `calculatePropertyHash` is the list.

Any change to a parameter produces a different hash and a new cache file. Old variants are kept up to `MAX_VARIANTS = 5` per chapter (see Variant eviction below).

### HeadingCarry

Under horizontal layout (`VerticalText::Off`), some EPUBs split a chapter's heading into its own tiny spine item immediately before the body spine item. `Section` detects and folds these via `HeadingCarry` (`Section::carriedAwayOf()`, `Section::carriesPreviousOf()`):

- **Carried spine item (`carriedAwayOf`):** holds only its chapter's heading. Both `loadSectionFile()` and `stepSectionBuild()` call `becomeCarried()`, producing no section cache file and zero pages of its own (recording the spine as carried in `SpinePageIndex`).
- **Carrying spine item (`carriesPreviousOf`):** before parsing, `prepareCarry()` banks the preceding heading file's XHTML (4 KB max), finds its `<body>` content range, and merges its linked stylesheets into `scopeStylesheets()`. The parser splices the heading's body content ahead of the chapter's body, and the resulting cache file (and `layoutFingerprint()`) is keyed under `carryingHash(propertyHash)` rather than `propertyHash`, so layouts with a carried heading never collide with caches built without HeadingCarry.

## Cache load path

`Section::loadSectionFile` opens the candidate file and validates the version byte (`SECTION_FILE_VERSION`, defined at the top of `lib/Epub/Epub/Section.cpp` — it is bumped on every layout change, so read it there rather than trusting a number quoted here) and the twelve render parameters the header stores (the vertical-text request among them). `fontSizeNormalization` and `inlineFootnotePreviews` are not in the header; the hash in the filename is what keys them. Then it:

1. Reads the status byte. `kStatusParseComplete` clear means the cache was truncated (a low-memory partial parse), and the reader shows a hint. The other bits record a degraded build (an image dropped to alt text, a table row demoted to paragraphs, skipped CSS lookups) that earns the spine one rebuild per session, or a fixed capacity that changed the output (`kStatusSimplified`, logged only).
2. Reads `pageCount` and the page LUT offset.
3. Loads the LUT into `lut` (`Section::PageLut`, a `ChunkedVector<uint32_t>`) — one file offset per page. When no heap block can hold it, pages read their offset from the file instead (`lutFileOffset_`).
4. Builds the TOC boundaries from the anchor map. The page-break labels are read on first use (`Section::ensurePageBreakLabels`) and the paragraph LUT on demand.
5. Leaves the file **open** so `loadPageFromSectionFile()` can seek within the same handle without reopening.

If the exact variant is not found but `embeddedStyle=true`, the loader tries the same hash with `embeddedStyle=false` as a fallback (a cache built without CSS). If that loads, `isEmbeddedStyleFallback()` returns true and the reader immediately schedules a rebuild with CSS enabled. The same goes for a variant the card does not give (a refused read or seek in the header or the LUT). That file stays; one that was read and is wrong is removed. A build judges the files there are by the same reads (`keptLayoutAt()`, `readPageTable()`).

## Cache creation path

A build is **sliceable**. `Section::stepSectionBuild(params, budgetMs)` advances it by about `budgetMs` of work and returns `More` until it reaches `Done` or `Failed`; the build state lives in the `Section` between calls. It yields between 1 KB feed chunks, so a slice never interrupts a page's SD write. `Section::createSectionFile` is the run-to-completion form: it pumps the same steps with no budget.

Who builds:

| Caller | When | Memory |
|---|---|---|
| Background-B | look-ahead: the next section, while the reader is idle | borrows the secondary buffer (on PSRAM boards, the dedicated 256 KB PSRAM arena) |
| Background-C | the current section, in slices, while mid-build pages are drawn | borrows the buffer (on PSRAM boards, the 256 KB PSRAM arena or an owned PSRAM build region via `setOwnedBuildRegionBytes()`, keeping the secondary framebuffer untouched); on the X4 may keep it resident in place |
| `EpubReaderActivity::compileSectionCache` | blocking: CSS-fallback rebuild, Background-C failure escalation, no buffer for C | borrows the buffer unless escalated or nothing to lend (on PSRAM boards, `HalCapabilities::buildsInPsram()` uses the 256 KB PSRAM arena or owned PSRAM region and never releases the secondary framebuffer) |

On PSRAM boards (`HalCapabilities::buildsInPsram()` / `HalCapabilities::keepsSecondaryBuffer()`), `main.cpp` calls `Section::setOwnedBuildRegionBytes(WordShapeCache::kLargeArenaBytes)` so even a build given no external scratch allocates a large PSRAM build region rather than falling back to the 10 KB parse arena, and `borrowSecondaryBuffer()` supplies a dedicated 256 KB PSRAM arena without disturbing the display's secondary framebuffer.

[Background rendering](../background-rendering.md) describes the scheduling, and [Temporary Memory Increase Logic](./temporary-memory-increase.md) the buffer handling.

**Embedded style gate.** Before a heap-backed build with `embeddedStyle=true`, `Section::startBuild` checks `Section::heapAllowsEmbeddedStyle`: free heap against `SCT_EMBEDDED_STYLE_MIN_FREE_HEAP_BYTES` (44 KB), and the largest block against `SCT_EMBEDDED_STYLE_MIN_CONTIG_HEAP_BYTES` (12 KB) or 8 B per CSS rule plus 8 KB, whichever is larger. A build in the borrowed buffer is exempt, because its ruleset lives in the build arena. If the gate refuses, the build continues with `embeddedStyle=false`, writing the no-CSS variant with `kStatusCssDegraded` set, rather than failing.

**Two phases.** Phase (a) inflates the spine's XHTML into `html_{spineIndex}.bin`, keyed on the book and spine only, so a settings change or a rebuild skips the inflate. Phase (b) streams that file through `ChapterHtmlSlimParser`. The parser calls `onPageComplete(page)` for each finished page; the callback serialises the page immediately to the section file and records its byte offset. Peak memory is proportional to one page, not the whole chapter. Before the parse reads its first style, `Section::scopeStylesheets` reads the chapter's head from that file and limits the book's CSS to the stylesheets the chapter links ([Stylesheet scope](../design/stylesheet-scope.md)).

**Ids and printed pages go to the card as they are found.** The parser writes a mark for each to a temp file (`marks_{spineIndex}.tmp`, `Section::getMarkSpillPath`), so nothing in memory scales with how many a chapter has. The finalizer makes the section file's anchor map and its map of printed pages from them and deletes the file. How a mark finds its page: [epub-toc-navigation.md](../epub-toc-navigation.md).

**Partial cache.** If the parse stops early (a heap gate in the parser fires, the stream read fails), the build writes the pages it completed, clears `kStatusParseComplete`, and succeeds. The truncated cache is reused on the next open — the reader shows a hint but the chapter remains readable up to the truncation point. A background build that comes out truncated is not kept: Background-B discards it, and Background-C rebuilds the section on the blocking path.

### On-disk file structure

```
[Header: 40 bytes]
  u8   version (= SECTION_FILE_VERSION, see Section.cpp)
  i32  fontId
  u32  lineCompression     // TextScale, 2^-20ths of 1 (a float before v131)
  bool extraParagraphSpacing
  u8   paragraphAlignment
  u16  viewportWidth
  u16  viewportHeight
  bool hyphenationEnabled
  bool embeddedStyle
  bool bionicReadingEnabled
  u8   imageRendering
  u8   verticalText        // the request the section was built with
  bool codeStyle
  u8   status              // kStatusParseComplete | ...ImageHeaderDegraded | ...TableRowDegraded
                           //   | ...CssDegraded | ...Simplified | ...Vertical | ...ShapingDegraded
  u16  pageCount
  u32  pageLutOffset
  u32  anchorMapOffset
  u32  pageBreakMapOffset
  u32  paragraphLutOffset

[Page data — serialised Page objects, written during the parse]

[Page LUT — at pageLutOffset]
  u32 offsets[pageCount]   // file offset of each serialised Page

[Anchor map — at anchorMapOffset]
  u16 count
  { u32 idLength, idLength bytes, u16 pageIndex } × count

[Pagebreak label map — at pageBreakMapOffset]
  u16 count
  { u16 pageIndex, u32 labelLength, labelLength bytes } × count   // doc-pagebreak / NCX / page-map

[Paragraph LUT — at paragraphLutOffset]
  u16 count
  { u32 visibleTextOffset, u16 paragraphIndex, u16 listItemIndex } × count
```

The byte offsets of the header fields are in the `header` namespace in `Section.cpp`. The status byte, the page count and the four offsets are written as placeholders when the file is opened and patched in place after the parse completes.

### Paragraph LUT

One 8-byte entry per page. `visibleTextOffset` is the number of visible bytes of the chapter's source text before the page's first element, counted by the layout parser with the rule in `lib/Epub/Epub/VisibleText.h`, the same rule the KOReader XPath mappers count with; it is what a KOReader sync pushes for the page and how a pulled position becomes a page (`Section::getPageForVisibleTextOffset`). `paragraphIndex` is the 1-based `<p>` sibling count; `listItemIndex` is the running `<li>` count. They let incoming KOReader XPath strings (`p[N]`, `li[N]`) snap to a page when no offset could be resolved, and (`paragraphIndex` of a page and of the page before it) tell the sync whether a remote paragraph opens on the current page.

## Images

A build needs only image dimensions. They come from the image headers through the book's image manifest (`EpubImageManifest`); a header that cannot be read for lack of memory is deferred, walked later from the borrowed framebuffer, and the section rebuilt once. Images are decoded when their page is drawn, or ahead of the reader by the image lane, and written to `.pxc` pixel caches on SD. Nothing decodes images right after a build. See [Memory Allocation Strategy §9.3](../memory-allocation-strategy.md#93-image_scratch-and-the-borrowed-region).

## Variant eviction

`Section::evictOldVariants` keeps up to `MAX_VARIANTS = 5` variants per spine index. It walks the spine's bucket directory for files whose names start with `{spineIndex}_`, sorts them by SD modification timestamp (newest first), and deletes any beyond the fifth. Extracted images and their caches are keyed by content, not by layout, and are shared across variants, so they are not deleted with a variant; the function only sweeps up image files in the old layout-keyed naming (`img_{spineIndex}_{hash}_*`) that older firmware left behind.

Eviction runs when a fresh build starts (`createSectionFile` and `stepSectionBuild`), unless the caller passes `skipEviction=true`.
