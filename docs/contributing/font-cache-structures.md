# Font Cache Structures

`SdCardFont` is the single class that represents a loaded `.cpfont` file regardless of whether it came from the SD card or from the flash partition. The two load paths (`load` and `loadFromMmap`) produce an identical external interface but different internal ownership arrangements. This document explains the `PerStyle` struct, the ownership flags, and the multi-tier caching lifecycle.

## PerStyle — the per-style metadata record

Each `SdCardFont` holds up to `MAX_STYLES` (currently 4) `PerStyle` entries, one per glyph style (regular, bold, italic, bold-italic). A `PerStyle` has three tiers of data:

**1. Permanent metadata** — loaded once, lives for the font's lifetime:

| Field | Type | Source |
|---|---|---|
| `header` | `CpFontHeader` | Read from TOC entry |
| `fullIntervals` | `EpdUnicodeInterval*` | Heap (always; shared across styles with identical coverage) |
| `intervalsOwner` | `int8_t` | Index of an earlier style whose `fullIntervals` this style borrows, or `-1` when owned; survives `unloadMetadata()` so `reloadMetadata()` re-points borrowers |
| `kernLeftClasses` | `EpdKernClassEntry*` | Heap (SD) or flash alias (mmap) |
| `kernRightClasses` | `EpdKernClassEntry*` | Heap (SD) or flash alias (mmap) |
| `ligaturePairs` | `EpdLigaturePair*` | Heap (always) |
| `*FileOffset` fields | `uint32_t` | Computed from TOC, always present |

**2. Section-scoped mini prewarm buffers** — rebuilt at the start of each chapter, freed at chapter boundary:

| Field | Type | Notes |
|---|---|---|
| `miniIntervals` | `EpdUnicodeInterval*` | Subset of `fullIntervals` for this chapter's codepoints |
| `miniGlyphs` | `EpdGlyph*` | Metric-only glyph records for layout |
| `miniBitmap` | `uint8_t*` | Glyph bitmaps for render passes |
| `miniBitmapBytes` | `uint32_t` | Heap bytes held by `miniBitmap` (`0` when served from flash mmap or a caller's arena) |
| `measuredBytesPerGlyph` | `uint32_t` | Rounded-up bitmap bytes per glyph of the last requested set, used to size the bitmap-arena retry |
| `miniInkOnly` | `bool` | Whether `miniBitmap` holds 1-bit ink masks (set under `SdCardFont::inkOnlyPrewarm_` via `setInkOnlyPrewarm()` for BW-only draws such as pre-renders, halving 2-bit bitmap memory; misses pack to 1-bit while active) |
| `miniMode` | `MiniMode` | NONE → METADATA → FULL |

**3. Page-scoped mini kern matrix** — rebuilt per page render, freed after each page:

| Field | Type | Notes |
|---|---|---|
| `miniKernMatrix` | `int8_t*` | Compressed kern matrix for codepoints on this page |
| `miniKernLeftClasses` / `miniKernRightClasses` | `EpdKernClassEntry*` | Index arrays into the mini matrix |

## Ownership flags

### `metadataOwned_` (bool, always true)

This flag gates `delete[]` calls in the free functions. It is always `true` for both SD and mmap load paths. The name is historical — it was introduced to guard against double-free in edge cases and to make ownership explicit, not to distinguish between SD and mmap.

### `mmapDataBase_` (const uint8_t*)

Non-null only after `loadFromMmap`. Points to the base of the mmap'd flash region. Two things depend on it:

- **`freeStyleKernLigatureData`**: when `mmapDataBase_` is non-null, `kernLeftClasses` and `kernRightClasses` are flash aliases — they must **not** be `delete[]`'d. `ligaturePairs` is always heap-owned and always freed.
- **`buildMiniKernMatrix`**: when `mmapDataBase_` is non-null, the kern matrix is read via direct pointer arithmetic into flash. When null, the SD chunked read path is used.

## Why fullIntervals and ligaturePairs are always heap-copied

Flash on the ESP32-C3 is byte-addressable via the instruction/data cache, but only for naturally-aligned accesses. `EpdUnicodeInterval` and `EpdLigaturePair` both contain `uint32_t` fields. Their layout within the `.cpfont` binary is not guaranteed to fall on a 4-byte boundary relative to the mmap base pointer. Rather than sprinkling `__attribute__((packed))` reads everywhere in the glyph lookup hot path, we copy these arrays to heap once at load time and access them normally.

`EpdKernClassEntry` is explicitly `__attribute__((packed))` throughout the codebase — all its fields are byte-granular — so aliasing it directly from flash is safe.

## Free function hierarchy

```
freeAll()
  └─ freeStyleAll(s)  ×MAX_STYLES
       ├─ freeStyleMiniData(s)
       │    ├─ freeArray(miniIntervals), freeArray(miniGlyphs), freeArray(miniBitmap)
       │    └─ freeStyleMiniKern(s)
       │         └─ freeArray(miniKernMatrix), freeArray(miniKernLeftClasses), freeArray(miniKernRightClasses)
       ├─ if metadataOwned_ && s.intervalsOwner < 0: freeArray(fullIntervals)
       └─ freeStyleKernLigatureData(s)
            ├─ if metadataOwned_ && !mmapDataBase_: freeArray(kernLeftClasses), freeArray(kernRightClasses)
            └─ if metadataOwned_: freeArray(ligaturePairs)
```

`freeStyleMiniData` deliberately does **not** reset `reportedMissCount` — that counter accumulates across all paragraphs of a section and is cleared by `clearAccumulation()` at section boundary and by `freeStyleAll()` at font teardown. This lets the renderer log a single summary of SD misses per chapter without re-spamming on every paragraph swap.

Every `delete[]` above goes through `freeArray`, which does nothing in arena mode (next section).

## Arena mode (`useArena`)

`SdCardFont::useArena(BuildArena*)`, called before `load` or `loadFromMmap`, makes every array the font allocates come from the caller's arena instead of the heap (`allocArray` / `freeArray` / `makeScratch`). Arena arrays are never freed one at a time; the caller rewinds the arena after the font is destroyed. The prewarm's bitmap retry sizes itself from the arena's free room (`maxAllocatable`) instead of the heap's largest block. Without an arena every call is the plain heap call.

One exception: the glyph-miss ring's bitmaps (`OverflowEntry::bitmap`) stay on the heap even in arena mode, because the ring frees one slot at a time, which a bump arena cannot.

Only the font selector's previews use it: `FontSelectionActivity::loadPreviewFont` passes a block of the lent secondary framebuffer through `SdCardFontSystem::ensureLoadedForPreview` and `SdCardFontManager::loadFamily`, and rewinds the block after unloading the font. If the font does not load into the arena, it is loaded again on the heap. The reader never uses an arena.

## Metadata unload/reload

Font metadata (interval tables, kern/lig tables) can be temporarily released between chapters to make room for `createSectionFile`. This is owned by `GfxRenderer`: `GfxRenderer::dropFontMetadata()` and `GfxRenderer::restoreFontMetadata()` iterate `sdCardFonts_` and call `unloadMetadata()` / `reloadMetadata()` around each blocking build, invoked from `EpubReaderActivity::compileSectionCache()`.

**`unloadMetadata()`**:
- No-op for mmap fonts — the data is in flash address space and always accessible.
- For SD fonts: frees `fullIntervals` only on owning styles (`s.intervalsOwner < 0`, preserving `intervalsOwner` on borrowers); calls `freeStyleKernLigatureData`. File offsets (`intervalsFileOffset` etc.) are preserved so reload can re-read from the right position.

**`reloadMetadata()`**:
- No-op for mmap fonts.
- For SD fonts: reopens `filePath_`, re-points borrowing styles (`s.intervalsOwner >= 0`) at their owner's newly reloaded `fullIntervals`, and seeks to `intervalsFileOffset` to re-read owned `fullIntervals`. Kern/lig tables are **not** reloaded eagerly — they lazy-load on the next prewarm call via `loadStyleKernLigatureData`, which checks `kernClassesLoaded` and `ligLoaded` flags.

## Mini prewarm lifecycle

The mini prewarm cache exists because the full glyph tables for a section's codepoints are too large to keep resident for every paragraph. Instead, a two-stage process is used:

**METADATA mode** — accumulated across paragraphs during layout (pagination):

Each call to `renderer.ensureFontReady(fontId, text)` (formerly `ensureSdCardFontReady`) merges the text's codepoints into the mini cache if they are not already present. Only metric data (advance widths) is loaded at this stage — no bitmaps. This mode can be entered and extended incrementally.

**FULL mode** — built once per page before rendering:

`prewarm(utf8Text, styleMask=0x0F)` replaces the METADATA-mode mini cache with a complete mini cache including bitmaps for all codepoints on the page. Because glyph indices change when new codepoints are added, FULL mode cannot be extended incrementally; it is rebuilt wholesale for each page. The mini kern matrix is also built at this point (see below).

**Clearing**:
- `clearAccumulation()` — discards METADATA-mode data and resets `reportedMissCount` between sections (called via `GfxRenderer::clearFontAccumulation()` from `EpubReaderActivity::compileSectionCache()` and around background section builds).
- `freeStyleMiniData` — called by `freeStyleAll` at font unload.

## Mini kern matrix construction

Building the full kern matrix per page from the compact kern class tables is expensive. `buildMiniKernMatrix` constructs a small `numLeft × numRight` integer matrix covering only the left/right class pairs that appear in the current page's codepoints.

**Sort-then-sweep**: The used left classes are sorted in ascending file-row order. The matrix source is then read in a single forward pass (either via flash pointer arithmetic or a 4 KB SD chunk buffer), extracting only the needed rows and columns. This avoids random-access reads across the full matrix (~28 KB for Literata).

The resulting `miniKernMatrix` is `numLeft × numRight` `int8_t` values in compact row-major order, indexed by the mini left/right class remapping tables. Typical size for a page: 10–20 left classes × 10–20 right classes = 100–400 bytes.

A `.cpfont` is a user-supplied file, so the build guards against two malformed cases:

- A class ID above the class count in the style's header counts as unkerned. Every step that reads the class tables goes through the same range-checked lookup, so they agree on which codepoints carry a class. The check sits on the lookup rather than at load time because the class tables can point straight into the read-only flash mapping.
- `numLeft`, `numRight` and their loop counters are `uint16_t`, so a page that uses all 255 classes terminates.

## SdCardFontManager: selecting the load path

`SdCardFontManager` manages both pre-rendered `.cpfont` families (`SdCardFont`) and TrueType/OpenType families (`TtfFont` / `TtfFontSet`).

### `.cpfont` families

`SdCardFontManager::loadFamily` loads one file of a `.cpfont` family, the one closest to the requested size (`SdCardFontFamilyInfo::pickClosestSize`, ties to the smaller), and decides whether to read it from flash or SD:

1. Unmap any previous mapping, then check `FlashFontPartition::hasEntry(family, size)`.
2. On a miss with `FlashCachePolicy::ReadWrite` (the reader), write the family into the partition first (`writeFamily`). With `FlashCachePolicy::ReadOnly` (the font preview), skip the write.
3. If the entry is now in the partition: `FlashFontPartition::mmap(...)`, then `font.loadFromMmap(ptr, sz, sdPath)`. If that fails, unmap.
4. Otherwise, or if the mapped load failed: `font.load(sdPath)` (SD-based read).

After either path, the font is in the same usable state from the caller's perspective. A mapped font reads through the mapping for as long as it is loaded, so the mapping stays active until the next `loadFamily` or `unloadAll` (see [Flash Font Partition](./flash-font-partition.md#lifetime-and-mmap-validity)).

### TrueType / OpenType (TTF/OTF) families

TrueType/OpenType families rasterize glyphs on demand into `FlashGlyphStore` inside the same flash font area (accessed through `FlashAreaRegion`, mutually exclusive with `FlashFontPartition`) and are managed together as a `TtfFontSet` of up to `kMaxTtfFamilies = 4` families (the body family first, plus book accent families):

- `loadFamily()` delegates a single TTF family to the TTF path at `targetPtSize` itself (never scaled); `FlashCachePolicy::ReadOnly` (preview loads) is refused for TTF families.
- `loadTtfFamilies()` loads up to `kMaxTtfFamilies` families together into one `TtfFontSet`, dropping trailing accent families if the set does not fit the font area or store style blocks (never dropping the first/body family).
- `openTtfFamiliesReadOnly()` opens the exact set only if `FlashGlyphStore` already holds it, without installing, wiping, or dropping families (used outside the reader to draw book text).
- `setTtfBodySize()` switches the loaded set's body size natively, and `ttfNativeSizes()` exposes the per-family native pixel-size window used by the renderer's on-demand resolver for headings, CSS sizes, and drop caps.
- `suspendTtf()` / `resumeTtf()` temporarily tear down the `TtfFontSet`, its open files, and its registered font IDs to reclaim memory for heavy image decodes, then reopen the existing store (`Install::Never`) with the exact same font IDs so nothing has to be re-laid out.
- Outline rasterization passes through the stem fitter (`lib/EpdFont/ttf/TtfStemFit.{h,cpp}`, `kStemFitVersion = 2`; see [stem-fitter.md](../design/stem-fitter.md)) to sharpen vertical/horizontal stems on e-ink panels.

## Reader sizes and size aliases

Reader sizes are stored as point sizes: `CrossPointSettings::fontPointSize`, `txtFontPointSize` and a book's `fontSizeOverride` (the JSON keys are still `fontSize`, `txtFontSize` and `fontSizeOverride`). Files stamped before `FIRST_POINT_SIZE_VERSION` stored a `FONT_SIZE` enum value instead; `fontPointSizeFromStored` converts those on load. That is why the `FONT_SIZE` values are frozen: a new rung goes on top of `FONT_SIZE_RUNGS`, never in the middle.

`ReaderSizeList` (`src/ReaderFontSizes.h`) holds the sizes one family offers:

- a built-in family (`ReaderSizeList::builtin()`): the ladder, `FONT_SIZE_RUNGS` (10–26 pt);
- a TrueType/OpenType family (`ReaderSizeList::native()`): every whole point in 1 pt steps from `kNativeSmallestPoints = 8` pt to 26 pt, all drawn natively from outlines (no scaled aliases);
- an SD `.cpfont` family (`ReaderSizeList::forFamily()`): every size it ships a file for, then the ladder sizes above its largest file. A ladder size below the largest file is never offered, because it would be drawn by shrinking a bigger face.

A stored size need not be one the active family offers, so everything that shows, steps or draws it goes through `ReaderSizeList::snap` (the nearest offered size, ties to the smaller). The stored value is never rewritten, so switching back to the family it was chosen under brings it back. The settings rows read the list when asked (`SettingInfo::withDynamicOptions`), so it follows a family chosen in the same submenu.

An SD `.cpfont` size that has a file loads that file unscaled. A ladder size above the largest file is an alias (`SdCardFontManager::ensureSizeAlias`): a second font ID bound to the loaded face with a base scale of target / loaded (`GfxRenderer::insertScaledFont`). One alias exists at a time. `SdCardFontManager::getFontId` returns the face, the alias or 0, never a nearby size.

The font selector caches each rendered preview strip on the SD card (`FontPreviewCache`), keyed by the point size drawn, not by the file it was drawn from.
