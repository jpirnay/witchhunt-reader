# Flash Font Partition (FlashFontPartition)

The firmware's raw flash area (`FlashArea`, `lib/hal/FlashArea.h`; see [Flash Area](../design/flash-area.md)) is accessed through the `NorFlash` abstraction rather than direct `esp_partition_*` calls. Depending on the board and partition table, `FlashArea::backend()` selects one of three backends:

- `Backend::Partition`: the `spiffs` partition (`0x360000` = 3,538,944 bytes at flash address `0xc90000` in `partitions.csv`), repurposed as raw storage — nothing mounts SPIFFS on it.
- `Backend::PsramImage`: a 3.47 MB PSRAM-backed image persisted to `/.crosspoint/flash-area.img` on the SD card, used on PSRAM boards whose partition table lacks a usable `spiffs` partition (for example a stock-table BOOX Picco or X4 Pro). `FlashArea::sync()` flushes changed sectors to the card before sleep, restarts, USB Drive handoff, and book close.
- `Backend::None`: no flash area is available; UI strings and `.cpfont` fonts are read from the SD card and TrueType/OpenType families cannot load.

`FlashFontPartition` (`lib/hal/FlashFontPartition.h`) copies `.cpfont` files into the font portion of this area and memory-maps them via `NorFlash::map()`, so an SD-card font's tables are read from flash (or the PSRAM image) instead of being loaded into SRAM.

**The tail of the area is not the font cache's.** Two regions sit at the end of the flash area and are subtracted from `FlashFontPartition::fontUsableSize()`:

- **Language slot (`LANG_RESERVED_BYTES` = 128 KB):** the last 128 KB belong to `FlashLangPartition`, which stores the active UI language strings plus the optional extension for CJK UI faces (`src/CjkUiFonts.cpp`). 128 KB is a multiple of the 64 KB `esp_partition_mmap` alignment; non-CJK languages stay under 64 KB (mapping 1 MMU page), while CJK languages (up to ~88 KB for Chinese) map 2 pages.
- **Hyphenation trie region (`HYPH_RESERVED_BYTES` = 384 KB on non-PSRAM/C3 boards, `0` on PSRAM boards):** sits directly below the 128 KB language slot (`FlashFontPartition::hyphRegionOffset()`), holding downloaded hyphenation tries mapped in place via `FlashAreaRegion::beginRegion()` (PSRAM boards load hyphenation tries directly into PSRAM and keep that 384 KB for fonts).

Every font write is budgeted against `fontUsableSize()` (`area->size() - LANG_RESERVED_BYTES - HYPH_RESERVED_BYTES`).

**Mutual exclusion with the TTF/OTF glyph store.** The usable font area below those reservations is shared between `FlashFontPartition` (`.cpfont` families) and `FlashGlyphStore` / `TtfFontSet` (TrueType/OpenType families), which opens the same range through `FlashAreaRegion::begin()` (`lib/hal/FlashAreaRegion.h`). The two exclude each other: `FlashFontPartition::beginWrite()` and `mmap()` refuse while `FlashAreaRegion::liveFontAreaMappings() > 0`, and `FlashAreaRegion::program()` / `erase()` on the font area refuse while a `.cpfont` is mapped or being written. Hyphenation mappings opened via `FlashAreaRegion::beginRegion()` do not overlap the font area and are not counted in `liveFontAreaMappings()`.

## Why flash storage for fonts

Loading an SD-card font the plain way reads its metric and kerning tables into heap arrays. For a large family the kern and interval tables alone can exceed 100 KB. A mapped font reads most of that straight from flash through the cache:

- glyph records, the kern class tables and the kern matrix are read in place;
- glyph bitmaps for a page prewarm are read from the mapping too, so the per-page glyph arena is not allocated (glyphs the prewarm missed still load from SD);
- only the interval table and the ligature pairs are copied to the heap, because they contain `uint32_t` fields that need natural alignment.

The copy happens on demand. `SdCardFontManager::loadFamily` writes a family into the partition the first time the reader loads it and the partition does not already hold it (`writeFamily`), then maps it. A transient load, such as the font preview, passes `FlashCachePolicy::ReadOnly` and reads the file from SD without touching the partition. The flash copy is only a cache: the `.cpfont` files on the SD card are the originals.

## Partition layout

```
[4 B]  Magic: "CPFC"
[1 B]  Entry count (1..MAX_ENTRIES=16)
[3 B]  Reserved (zero)
[16 × 48 B = 768 B]  Index entries (unused entries left erased)
--- HEADER_BYTES = 776 bytes total ---

[variable, 4-byte aligned]  Font data blobs (shared exclusively with FlashGlyphStore / TtfFontSet via FlashAreaRegion::begin())
...
--- fontUsableSize() / hyphRegionOffset() ---
[384 KB on C3/non-PSRAM; 0 B on PSRAM]  Hyphenation trie store (mapped via FlashAreaRegion::beginRegion())
[last 128 KB]  FlashLangPartition's language slot (UI strings + CJK UI faces extension)
```

Each 48-byte index entry:

```
[32 B]  familyName — null-padded C string (e.g. "Literata")
[1 B]   pointSize — u8 (e.g. 16)
[3 B]   Padding
[4 B]   dataOffset — u32 LE, byte offset from partition start
[4 B]   dataSize — u32 LE
[4 B]   Reserved
```

The `(familyName, pointSize)` pair is the lookup key. `MAX_ENTRIES = 16` is enough for three font families × five sizes plus margin.

## Write API

Font files are written once per write session using three calls:

```cpp
FlashFontPartition::beginWrite("Literata");
for (uint8_t ptSize : {10, 12, 14, 16, 18}) {
    FlashFontPartition::appendFile(sdPath, "Literata", ptSize);
}
FlashFontPartition::finaliseWrite();
```

**`beginWrite(familyName)`** checks that no `.cpfont` mapping is active and that `FlashAreaRegion::liveFontAreaMappings() == 0` (the TTF glyph store is closed), erases everything below the reserved regions (`area->erase(0, fontUsableSize())`), and starts the write session. It never erases the hyphenation region or the language slot: erasing the whole area would wipe them every time a font family was cached. Erase is sector-granular (4 KB sectors); erasing the font region once is cheaper than per-sector erase management.

**`appendFile(sdPath, familyName, pointSize)`** reads the `.cpfont` file from SD in 4 KB chunks and writes it through `area->program()`. Data offsets are 4-byte aligned. A file that would run past `fontUsableSize()` is refused. The function records the entry in the write session but does not write the index yet.

**`finaliseWrite()`** writes the 8-byte header (magic + count) and the packed entry table to the start of the area via `area->program()`, then calls `area->sync()` so a `Backend::PsramImage` flushes the new cache to `/.crosspoint/flash-area.img` (a no-op on `Backend::Partition`). Index entries are written in order of insertion.

Every `beginWrite` erases all font data, so the font area holds one `.cpfont` family at a time (or a TTF glyph store set when a TrueType family is active). `writeFamily` writes every size of the family when they all fit (and fit in `MAX_ENTRIES`), and only the requested size otherwise.

`readIndex()` rejects an index whose data runs past `fontUsableSize()`. That is the migration case: an area written before the 128 KB language slot or the 384 KB hyphenation reservation existed may hold font data inside those regions, and treating it as invalid makes the next load re-cache the family from the SD card.

## Mmap read API

```cpp
const uint8_t* ptr;
size_t sz;
if (FlashFontPartition::mmap("Literata", 16, &ptr, &sz)) {
    SdCardFont font;
    font.loadFromMmap(ptr, sz, sdPath);
    // keep the mapping for as long as the font is loaded
}
```

**`mmap(familyName, pointSize, outPtr, outSize)`** verifies that no `.cpfont` mapping or write session is active and that `FlashAreaRegion::liveFontAreaMappings() == 0`, reads the index via `area->read()`, finds the matching entry, and calls `area->map(dataOffset, dataSize)`. On `Backend::Partition` the mapped region covers only the entry: from `dataOffset` rounded down to a 64 KB page (the MMU granularity; `EspPartitionFlash` handles rounding and advances the returned pointer) to `dataOffset + dataSize` rounded up. On `Backend::PsramImage`, `map()` returns a direct pointer into the PSRAM buffer with no MMU pages consumed. `outPtr` points to the start of the font data; `outSize` is the raw `.cpfont` file size.

Map only what the entry needs. On the ESP32-C3 the app's code, its rodata and every runtime mapping share one 8 MB window of 128 64 KB pages, and the app itself takes about 96 of them. Out of the remaining ~32 pages, `FlashLangPartition` takes 1 page for non-CJK languages or 2 pages (128 KB) for CJK language packs with UI faces, and the hyphenation store maps active tries through `FlashAreaRegion::beginRegion()` while a book is open. Mapping from the area start, as this once did, needed the whole family below the entry too, and a family's largest sizes (Bitter 18 pt: 41 pages) could not be mapped at all. A single file larger than the free window, such as a CJK face, still cannot be mapped and loads from SD. Every 64 KB the app image grows takes one page away from this window.

Only one `.cpfont` mmap handle is active at a time.

**`unmap()`** releases the mapping through `FlashArea::get()->unmap()`. After this call the pointer returned by `mmap` is invalid.

## How `loadFromMmap` differs from `load`

Both paths produce an `SdCardFont` in the same usable state. The difference is where data lives.

`SdCardFont::load(sdPath)` opens the file, reads every table into heap-allocated arrays, and closes the file. All metadata is heap-owned (`metadataOwned_ = true`, `mmapDataBase_ = nullptr`).

`SdCardFont::loadFromMmap(base, size, sdPath)` reads the same binary format from the mmap pointer. For each style it:

- **Copies** `fullIntervals` to heap — `EpdUnicodeInterval` contains `uint32_t` fields that need natural alignment, which flash cannot guarantee. Styles with identical interval tables share one copy.
- **Aliases** the kern class tables directly — `EpdKernClassEntry` is `__attribute__((packed))`, so byte-granular reads are safe. The pointers point into flash address space.
- **Copies** `ligaturePairs` to heap — `EpdLigaturePair` contains `uint32_t` fields; alignment required.
- Sets `mmapDataBase_ = base`, which the kern matrix, the glyph records and the prewarm's bitmap reads use.
- Sets `metadataOwned_ = true` so the destructor knows to `delete[]` the heap copies.

The glyph records are read in place as `EpdGlyph`. That is safe because the record is 16 bytes and an interval 12, so every style's glyph section stays 4-byte aligned; a change to the `.cpfont` record size has to keep that or read records with `memcpy`.

`releaseKernClasses()` does nothing for a mapped font: its kern classes are read from flash and cost no heap.

## Kern matrix access: mmap vs SD

When building the per-page mini kern matrix (`buildMiniKernMatrix`), the code branches on `mmapDataBase_`:

**Mmap fast path** — zero heap, zero SD I/O:
```cpp
const int8_t* matrixBase = reinterpret_cast<const int8_t*>(mmapDataBase_ + s.kernMatrixFileOffset);
const int8_t* srcRow = matrixBase + (oldL - 1) * rowBytes;
```

**SD chunked path** — 4 KB chunk buffer, forward sweep through file:
```cpp
std::unique_ptr<int8_t[]> chunkBuf(new (std::nothrow) int8_t[KERN_CHUNK_BYTES]);  // 4096 bytes
// seeks only when the needed row falls outside the current chunk
```
Falls back to per-row reads if the chunk buffer cannot be allocated.

## Query API

```cpp
FlashFontPartition::hasValidIndex()          // area has been written at least once and fits below reservations
FlashFontPartition::hasEntry("Literata", 16) // specific entry present
FlashFontPartition::holdsCopyOf("Literata", 16, sdPath) // the entry is a copy of that file (size, and eight 512-byte pieces)
FlashFontPartition::hasFamilyComplete("Literata", sizes, count) // all sizes present
FlashFontPartition::cachedBytes()            // bytes held by the current .cpfont cache (0 if invalid)
FlashFontPartition::isMapped()               // .cpfont mmap currently active
FlashFontPartition::isWriting()              // write session currently open
FlashFontPartition::fontUsableSize()         // bytes below the hyphenation region and language slot
FlashFontPartition::hyphRegionOffset()       // offset of the hyphenation region (0 on PSRAM boards)
```

These are read-only and do not require a write session or active mmap.

## Lifetime and mmap validity

The mmap pointer is valid from `mmap()` to `unmap()`, and a mapped font keeps reading through it: the kern class pointers, the kern matrix, the glyph records and the prewarm's bitmaps all point into the mapping. So the mapping stays active for as long as the font is loaded. `SdCardFontManager` unmaps only before it loads another family (`loadFamily`) and in `unloadAll`, after the fonts that use the mapping have been removed, and when `loadFromMmap` fails.

`sdPath` is stored in `filePath_`. Glyphs that the page prewarm did not cover are read from the `.cpfont` on the SD card through that path.
