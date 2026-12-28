#pragma once

#if __has_include(<sdkconfig.h>)
#include <sdkconfig.h>
#endif

#include <cstddef>
#include <cstdint>

// Multi-entry flash font cache.
//
// The flash area (FlashArea.h: the unused `spiffs` partition, 3.47 MB at
// 0xc90000, on every board so far) stores one or more .cpfont files so font
// metadata can be mmap'd directly from flash — zero SRAM cost for
// fullIntervals / kern / ligature tables during layout.
//
// The TAIL of the partition is NOT ours: the last LANG_RESERVED_BYTES belong to
// FlashLangPartition, which keeps the decompressed UI language there. See
// fontUsableSize(). Two consequences, both handled here rather than at the call
// sites:
//   * beginWrite() erases and budgets only up to the ceiling. It used to erase
//     part->size, which would wipe the language slot every time a font family
//     was cached. Lowering WriteSession::partitionSize is what makes
//     appendFile()'s existing overflow check honour the reservation too — that
//     covers SdCardFontManager's single-file fallback path, which does not
//     apply its own PARTITION_CAP.
//   * readIndex() rejects an index whose data runs past the ceiling. That is
//     the migration case: a partition written by firmware from before the
//     reservation existed may hold font data where the language now lives.
//     Treating it as invalid re-derives the cache from the .cpfont files on the
//     SD card, which are the originals — the flash copy is only ever a cache.
//
// Partition layout:
//   [4 B]  magic  "CPFC"
//   [1 B]  entry count N  (1..MAX_ENTRIES)
//   [3 B]  reserved (zero)
//   [N × ENTRY_SIZE bytes]  index entries (see Entry struct below)
//   [font data, packed sequentially, each entry 4-byte aligned]
//
// Each index entry:
//   [32 B]  family name, null-padded
//   [ 1 B]  point size
//   [ 3 B]  padding
//   [ 4 B]  data offset from start of partition (uint32_t LE)
//   [ 4 B]  data size in bytes (uint32_t LE)
//   [ 4 B]  reserved
//   = 48 bytes per entry
//
// Typical usage (whole family cached, e.g. Bitter 5 sizes ≈ 2.3 MB):
//   FlashFontPartition::beginWrite("Bitter");
//   for each size: FlashFontPartition::appendFile(sdPath, "Bitter", ptSize);
//   FlashFontPartition::finaliseWrite();
//
//   // To load:
//   FlashFontPartition::mmap("Bitter", 16, &ptr, &sz);
//   SdCardFont::loadFromMmap(ptr, sz, sdPath);
//
// CJK / oversized fonts that don't fit as a family fall back to single-entry:
//   FlashFontPartition::beginWrite("NotoSansCJK");
//   FlashFontPartition::appendFile(sdPath, "NotoSansCJK", 10);
//   FlashFontPartition::finaliseWrite();

namespace FlashFontPartition {

static constexpr uint8_t MAX_ENTRIES = 16;  // enough for 3 families × 5 sizes + margin
static constexpr size_t ENTRY_SIZE = 48;
static constexpr size_t HEADER_BYTES = 8 + MAX_ENTRIES * ENTRY_SIZE;  // 776 bytes

// Bytes at the END of the partition reserved for FlashLangPartition.
//
// A multiple of 64 KB because esp_partition_mmap() aligns to 64 KB and the
// language slot has to start on such a boundary: the partition begins at
// 0xc90000 and is an exact multiple of 64 KB, so size - 128 KB is aligned.
//
// 128 KB since the CJK languages carry their CJK UI faces in the slot after
// their strings (src/CjkUiFonts.cpp): the faces ship DEFLATE-compressed in the
// image, ~80 KB smaller, and the active language's are inflated here once so
// they read like rodata. Chinese needs the most, ~88 KB (~15 KB of strings and
// table, 70,770 B of bitmaps, 2,396 B of bitmap offsets); every other
// language stays under the old 64 KB (Russian, the largest, ~30 KB), and maps
// only the one page it always did. The 64 KB this took from the font cache
// below is the price of that flash: SdCardFontManager and the TTF glyph store
// budget against fontUsableSize(), and both reject an index or a layout that
// reaches past it and rebuild from the SD card, so the move migrates itself.
static constexpr size_t LANG_RESERVED_BYTES = 128 * 1024;

// Bytes below the language slot reserved for the hyphenation store (HyphenationStore.h):
// the tries of the languages the reader's books are in, copied from their SD packs and
// read in place as the image's own tries were. 384 KB holds every trie that used to ship
// in the image at once (323 KB), or Hungarian's alone (354 KB, the largest there is). A
// multiple of 64 KB, so the region starts on a mapping page and the slot above it does
// not move. Taking it from the font cache migrates itself as the 128 KB slot did.
//
// None on boards with PSRAM: they load a book's trie from its pack into PSRAM
// (src/HyphenationPacks.cpp), and their font cache keeps the flash.
#if CONFIG_SPIRAM
static constexpr size_t HYPH_RESERVED_BYTES = 0;
#else
static constexpr size_t HYPH_RESERVED_BYTES = 384 * 1024;
#endif

// Bytes of the partition the font cache may use: everything below the hyphenation region
// and the language slot. Returns 0 if the partition is missing or smaller than the
// reservations.
size_t fontUsableSize();

// Where the hyphenation region starts in the partition (it ends where the language slot
// starts); 0 when the board has none or the partition is too small for it.
size_t hyphRegionOffset();

struct Entry {
  char familyName[32];
  uint8_t pointSize;
  uint8_t pad[3];
  uint32_t dataOffset;  // byte offset from partition start
  uint32_t dataSize;
  uint32_t reserved;
};
static_assert(sizeof(Entry) == ENTRY_SIZE, "Entry size mismatch");

// --- Write API ---

// Start a new write session for a named family. Clears any previous partition
// content. Must be called before appendFile(). Returns false if partition not found.
bool beginWrite(const char* familyName);

// Append one .cpfont file to the current write session.
// familyName and pointSize are recorded in the index entry.
// Returns false on SD read error or if the file would overflow the partition.
bool appendFile(const char* sdPath, const char* familyName, uint8_t pointSize);

// Commit the index header to flash and finish the write session.
// Returns false if no files were appended or if the write fails.
bool finaliseWrite();

// --- Read API ---

// Memory-map the entry for (familyName, pointSize).
// outPtr receives a pointer to the start of the .cpfont data; outSize receives
// its byte count. Returns false if no matching entry exists or mmap fails.
// The map is valid until unmap() is called.
bool mmap(const char* familyName, uint8_t pointSize, const uint8_t** outPtr, size_t* outSize);

// Release the current mmap. No-op if not mapped.
void unmap();

// --- Query API ---

// Returns true if the partition contains a valid index with at least one entry.
bool hasValidIndex();

// Returns true if the partition has an entry for (familyName, pointSize).
bool hasEntry(const char* familyName, uint8_t pointSize);

// Whether the entry for (familyName, pointSize) is still a copy of the .cpfont file at `sdPath`: a font updated on the
// card keeps its name and point size. Compares the sizes, then eight pieces of 512 bytes spread over the file, its
// start and its end among them: a change that keeps the size and touches none of the pieces goes unseen. When the file
// cannot be read or is empty, the entry counts as its copy. False without an entry.
bool holdsCopyOf(const char* familyName, uint8_t pointSize, const char* sdPath);

// Whether one .cpfont file of `fileBytes` fits the font area on its own, the test appendFile() applies to the first
// file of a write session. A CJK size of several MB does not: asking first spares the reader the erase of the whole
// area that beginWrite() would do before appendFile() refuses the file, at every open.
bool fitsAlone(size_t fileBytes);

// Returns true if the partition has all sizes in the provided array.
bool hasFamilyComplete(const char* familyName, const uint8_t* sizes, uint8_t sizeCount);

// Bytes the cache holds: its 8-byte header, the index entries in use and every
// entry's data. 0 without a valid index (SystemStatus shows it).
size_t cachedBytes();

// Returns true if the partition is currently mmap'd.
bool isMapped();

// Returns true while a write session (beginWrite .. finaliseWrite) is open.
bool isWriting();

}  // namespace FlashFontPartition
