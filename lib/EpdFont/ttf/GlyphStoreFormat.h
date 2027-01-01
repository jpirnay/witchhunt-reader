#pragma once

#include <GlyphKey.h>

#include <cstddef>
#include <cstdint>

/// On-flash format of the TTF glyph store in the `spiffs` partition (magic "CPTT").
///
///   0            header sector: Header, written once per install
///   4 KB         state sector: the face table, then the wipe word, then the journal of index rebuilds; a wipe
///                erases it last
///   64 KB        style blocks, each starting on a 64 KB page so one maps alone (flash mode: the whole
///                TTF, then the CPac of a font that shapes; SD mode: its tables and that CPac behind a directory of
///                their own), every family's styles in the set's order, the SD-mode blocks after every flash-mode one
///   indexOffset  glyph index: Slot {key, glyphSlotValue(its segment's epoch, the record's dataOffset), or
///                kNoGlyph}, open addressing
///   pairOffset   kerning pair index: Slot {left << 16 | right, pairStyle(family, style) << 16 | font units}
///   logOffset    a ring of equal segments, each opened by a SegmentHeader (its epoch) and then appended with glyph
///                records, [u32 key][EpdGlyph][2-bit bitmap], each 4-byte aligned and never crossing its segment's end
///
/// Every byte is programmed at most once between erases. Erased flash reads 0xFF, so "erased" doubles as
/// "empty". A power cut can only leave bytes with more 1 bits than were written (NorFlash.h); every marker
/// that must not appear by accident is therefore one that only a complete write produces.
///
/// The store holds a family set (spec 11.1): one family, or a book's body family and its accent families. A family is
/// its index in the set. The set's identity covers their order, so an index names the same family for as long as
/// the store stays installed.
namespace glyphstore {

constexpr uint32_t kMagic = 0x54545043;  // "CPTT"
/// 1: one family, and a size table of ppems.
/// 2: a family set (Stage B): the size table became a face table (faceOf()), a pair slot carries the family beside
/// the style, and the header has eight style blocks.
/// 3: the mode is a style block's, not the store's (2c-4): StyleInfo holds it, and in SD mode the file the outlines
/// come from and where they are; Geometry lost its mode, StyleInfo its table map. An older store reads as not
/// installed and is installed over.
/// 4: the log is a ring of segments, each opened by a SegmentHeader; a glyph slot's value packs its segment's epoch
/// with the record's offset; the state sector keeps a journal of index rebuilds.
/// 5: the style block of a font that shapes ends with its `CPac` (writing modes step 2), an SD-mode block holds GDEF,
/// and `StyleInfo::fileSize` is set in both modes.
constexpr uint16_t kFormatVersion = 5;
constexpr uint8_t kModeFlash = 0;  ///< a style block holds the style's whole TTF, then its CPac if it has one
constexpr uint8_t kModeSd = 1;     ///< it holds the tables; the outlines are read from the TTF file on the SD card
/// Style blocks of every family together: two families of four, or a body of four and four one-style accent
/// families. A family has at least its regular style, so a set has at most this many families.
constexpr uint8_t kMaxStyles = 8;
/// Faces (a family at one size and weight) claimed since the last wipe, every family's: a book's body takes 5-10 sizes
/// and an accent family 2-4.
constexpr uint8_t kFaceEntries = 32;
constexpr uint32_t kIdentityBytes = 16;

constexpr uint32_t kSectorBytes = 4096;
constexpr uint32_t kPageBytes = 65536;  ///< one MMU page: mappings are paid in whole pages
constexpr uint32_t kStateSectorOffset = kSectorBytes;
constexpr uint32_t kFirstRegionOffset = 2 * kSectorBytes;  ///< nothing else may start before this
constexpr uint32_t kHeaderRegionBytes = kPageBytes;        ///< planLayout starts the style blocks a page in

constexpr uint32_t kErased = 0xFFFFFFFF;
constexpr uint32_t kNoGlyph = 0;  ///< slot value: the font has no glyph for this key; a cut can't produce 0
constexpr uint32_t kSlotBytes = 8;
constexpr uint32_t kSlotsPerPage = kPageBytes / kSlotBytes;  // 8,192
constexpr uint32_t kMaxProbe = 128;         ///< a longer chain counts as full; tables have at least this many slots
constexpr uint32_t kIndexLoadPercent = 70;  ///< more slots in use than this counts as full

constexpr uint32_t kRecordHeaderBytes = 20;  ///< u32 key + 16-byte EpdGlyph
constexpr uint32_t kMaxBitmapBytes = 8192;
constexpr uint32_t kMaxRecordBytes = kRecordHeaderBytes + kMaxBitmapBytes;

/// The log is a ring of equal segments, each a whole number of sectors (the unit that is erased) and opened by a
/// SegmentHeader. A ring needs room to move: at least kMinSegments, and few enough that the segment table stays small.
constexpr uint32_t kSegmentMagic = 0x544D4753;  // "SGMT"
constexpr uint32_t kSegmentHeaderBytes = 16;
constexpr uint32_t kMinSegments = 4;
constexpr uint32_t kMaxSegments = 64;
/// Segments kept erased and ready, so a batch never waits for an erase.
constexpr uint32_t kFreeSegmentsTarget = 2;

/// A glyph slot's value: the record's bitmap offset in the log, in 4-byte units (20 bits, so a log under 4 MiB),
/// under the low 12 bits of the epoch of the segment holding it. A reused segment gets a new epoch, so a slot still
/// pointing into its old contents no longer matches and reads as stale. A log is under kMaxLogBytes (exclusive), so a
/// data offset (at most the log's size, a sector multiple) never reaches the packing's limit: it fits the offset bits,
/// and the value is neither kErased nor, being past the headers, kNoGlyph.
constexpr uint32_t kSlotOffsetBits = 20;
constexpr uint32_t kSlotEpochMask = 0xFFF;
constexpr uint32_t kMaxLogBytes = 1u << (kSlotOffsetBits + 2);
constexpr uint32_t glyphSlotValue(const uint32_t epoch, const uint32_t dataOffset) {
  return ((epoch & kSlotEpochMask) << kSlotOffsetBits) | (dataOffset >> 2);
}
constexpr uint32_t slotDataOffset(const uint32_t value) { return (value & ((1u << kSlotOffsetBits) - 1)) << 2; }
constexpr uint32_t slotEpoch(const uint32_t value) { return value >> kSlotOffsetBits; }

/// Index rebuilds. A slot names its segment by the low 12 bits of an epoch, so epochs 4,096 apart alias: every epoch
/// a slot can name, from the base of the last finished rebuild on, must stay less than that apart. kRebuildEpochSpan
/// is the soft span: this many epochs past that base, a rebuild waits for the next chapter or book open, where it
/// runs behind the busy indicator. kRebuildEpochLimit, below, is the hard bound. A rebuild at an open also pays once
/// kRebuildStalePercent of the index's slots are stale (the "no glyph" marks aside).
constexpr uint32_t kRebuildEpochSpan = 2048;
constexpr uint32_t kRebuildStalePercent = 12;
/// Use counts are kept once the live segments take this share of the log (or the free ones come within one of
/// kFreeSegmentsTarget): room will soon have to be made, and a reclaim keeps what was drawn.
constexpr uint32_t kCountsAtPercent = 75;
/// The hard bound behind kRebuildEpochSpan, which waits for a chapter or book open: no segment gets an epoch this far
/// past the base of the last finished rebuild until the index is rebuilt again, in idle time if need be. Any bound up
/// to 4,096 keeps the epochs a slot can name distinct in its 12 bits; this one stays two of the largest rings short.
constexpr uint32_t kRebuildEpochLimit = (kSlotEpochMask + 1) - 2 * kMaxSegments;
static_assert(kRebuildEpochSpan < kRebuildEpochLimit && kRebuildEpochLimit <= kSlotEpochMask + 1,
              "the soft span comes first, and the hard bound stays inside a slot's epoch bits");

constexpr uint32_t kMinLogPages = 4;
constexpr uint32_t kPairPages = 1;
constexpr uint32_t kSparePages = 2;
/// Expected bytes per stored record, used only to size the index against the log: a Latin glyph at
/// 14 pt is about 100 B, a CJK glyph about 250 B (measured on the X3).
constexpr uint32_t kExpectedRecordFlash = 100;
constexpr uint32_t kExpectedRecordSd = 250;

/// Glyph key: code point (21 bits; or a glyph_key, which fits them), style (2), face-table index (5), which says the
/// family and the size. Bits 28-31 stay zero, so a key is never the erased value.
static_assert(glyph_key::kLast <= 0x1FFFFFu, "a glyph key fits the key's 21 code point bits");
constexpr uint32_t makeKey(const uint32_t codepoint, const uint8_t style, const uint8_t faceIndex) {
  return (codepoint & 0x1FFFFFu) | (static_cast<uint32_t>(style & 0x3u) << 21) |
         (static_cast<uint32_t>(faceIndex & 0x1Fu) << 23);
}
constexpr bool isGlyphKey(const uint32_t key) { return (key >> 28) == 0; }
constexpr uint8_t keyFaceIndex(const uint32_t key) { return static_cast<uint8_t>((key >> 23) & 0x1Fu); }
/// A face-table entry's face: the family in the top byte, the Font Weight step (docs/design/font-weight.md) below it,
/// and the pixels per em (26.6, under 2^14 at 120 px) in the low half. At step 0 it is what it was before there were
/// steps, when the pixels per em had all 24 bits: an older store's faces go on being found, and older firmware passes
/// over the other steps'. A family is below kMaxStyles, so a face never reads as erased.
constexpr uint32_t faceOf(const uint8_t family, const uint32_t ppem26_6, const uint8_t weight = 0) {
  return (static_cast<uint32_t>(family) << 24) | (static_cast<uint32_t>(weight) << 16) | (ppem26_6 & 0xFFFFu);
}
constexpr uint32_t pairKey(const uint16_t left, const uint16_t right) {
  return (static_cast<uint32_t>(left) << 16) | right;
}
/// A pair slot's value holds this in its high half: kerning is a family's and a style's, the same at every size.
constexpr uint32_t pairStyle(const uint8_t family, const uint8_t style) {
  return (static_cast<uint32_t>(family) << 2) | (style & 0x3u);
}

/// Home slot of `key` in a table of `slots`: Fibonacci hashing, then a multiply-shift into the range. For
/// a power-of-two table this is `(key * 2654435761) >> (32 - log2(slots))`; it also serves any slot count,
/// so the index can be sized in whole pages.
constexpr uint32_t homeSlot(const uint32_t key, const uint32_t slots) {
  return static_cast<uint32_t>((static_cast<uint64_t>(key * 2654435761u) * slots) >> 32);
}

constexpr uint32_t align4(const uint32_t n) { return (n + 3u) & ~3u; }
/// Bytes a record with a `dataLength`-byte bitmap takes in the log, and in a GlyphBatch.
constexpr uint32_t recordBytes(const uint32_t dataLength) { return align4(kRecordHeaderBytes + dataLength); }
constexpr uint32_t alignUp(const uint32_t n, const uint32_t to) { return (n + to - 1) / to * to; }
constexpr uint32_t pagesFor(const uint32_t bytes) { return (bytes + kPageBytes - 1) / kPageBytes; }

/// Where a flash-mode block of `blockSize` bytes holds its CPac after a TTF file of `fileSize` bytes: `at`, the
/// 4-aligned end of the file (the file's end when the block is no larger than it), and the `bytes` from there to the
/// block's end, 0 when there are none. An `at` past the block's end says the block is too short for its file's
/// alignment: the one place to work this out, as `blockSize - align4(fileSize)` wraps for such a block.
struct CpacRoom {
  uint32_t at;
  uint32_t bytes;
};
constexpr CpacRoom cpacRoomOf(const uint32_t fileSize, const uint32_t blockSize) {
  const uint32_t at = fileSize < blockSize ? align4(fileSize) : fileSize;
  return {at, blockSize > at ? blockSize - at : 0};
}

struct Slot {
  uint32_t key;
  uint32_t value;
};
static_assert(sizeof(Slot) == kSlotBytes, "a slot is 8 bytes");

/// SD mode: where a style's outlines, its glyf table, are. The engine reads an SD-mode style through the block's own
/// table directory, which puts glyf at `fontOffset`: past the block, so no read finds it in flash.
struct SdOutlines {
  uint32_t fileOffset;  ///< where glyf is in the TTF file
  uint32_t fontOffset;  ///< where the block's directory puts it
  uint32_t length;
};

/// A style block's header record. A block ends with its CPac, the shaper's lookup filters (docs/file-formats.md), when
/// its font shapes (ttf::filterTableBytes()): in flash mode from align4(fileSize) to `size`, unless `size` is fileSize
/// (no CPac); in SD mode as a table of the block's directory.
struct StyleInfo {
  uint32_t offset;  ///< partition offset of the style block
  uint32_t size;    ///< bytes of style data in the block
  uint8_t mode;     ///< kModeFlash or kModeSd
  uint8_t reserved[3];
  uint32_t fileStamp;   ///< SD mode: the TTF file the outlines come from, as the card describes it (FileSource::stamp)
  uint32_t fileSize;    ///< the TTF file's size, in both modes
  SdOutlines outlines;  ///< SD mode
};

/// Geometry::flags: the store was installed by firmware whose kerning honours GPOS lookup flags against GDEF glyph
/// classes. A store without it (one installed before, whose byte was reserved and zero) holds pairs kerned without
/// GDEF: the families whose kerning depends on it (gpos::KernsByGdefClass()) are installed again, and a store with
/// none is marked once (kGdefCheckedOffset).
constexpr uint8_t kFlagGdefKerning = 0x01;
/// Geometry::flags: the store was installed by firmware whose GPOS kerning takes the primary script's kern lookups
/// first (latn's, else DFLT's; the other scripts' for the glyphs those leave out). A store without it holds pairs
/// kerned by every script's lookups together: the families whose kerning that changes (gpos::SplitsKernByScript()) are
/// installed again, and a store with none is marked once (kScriptCheckedOffset).
constexpr uint8_t kFlagScriptKerning = 0x02;

struct Geometry {
  uint8_t styleCount;
  uint8_t flags;  ///< kFlagGdefKerning, kFlagScriptKerning; 0 in a store installed before them
  uint8_t reserved[2];
  uint32_t indexOffset;
  uint32_t indexSlots;
  uint32_t pairOffset;
  uint32_t pairSlots;
  uint32_t logOffset;
  uint32_t logSize;
  uint32_t segmentBytes;  ///< the log is logSize / segmentBytes segments
};

/// Bump kFormatVersion whenever this layout changes.
struct Header {
  uint32_t magic;
  uint16_t version;
  uint16_t headerBytes;              ///< sizeof(Header) when written
  uint8_t identity[kIdentityBytes];  ///< the family set's identity, compared at open
  Geometry geometry;
  StyleInfo styles[kMaxStyles];
  uint32_t check;  ///< FNV-1a over every byte before it: a torn header write fails it
};
static_assert(sizeof(Header) <= kSectorBytes, "the header fits its sector");

/// The header sector's last word: kGdefCheckedMagic once a store installed before kFlagGdefKerning was found to hold no
/// family whose kerning depends on GDEF, so later opens need not check again. Programmed once over the erased word an
/// install leaves there (the header takes the sector's first bytes only); the next install erases it.
constexpr uint32_t kGdefCheckedOffset = kSectorBytes - 4;
constexpr uint32_t kGdefCheckedMagic = 0x47444546;  // "GDEF"
static_assert(sizeof(Header) <= kGdefCheckedOffset, "the header leaves the sector's last word erased");

/// The word before it: kScriptCheckedMagic once a store installed before kFlagScriptKerning was found to hold no family
/// whose kerning the script tiers change, programmed and erased as kGdefCheckedOffset is.
constexpr uint32_t kScriptCheckedOffset = kSectorBytes - 8;
constexpr uint32_t kScriptCheckedMagic = 0x53435250;  // "SCRP"
static_assert(sizeof(Header) <= kScriptCheckedOffset, "the header leaves the sector's last two words erased");

/// The first 16 bytes of every log segment. The epoch is written with its complement, so a torn write fails the check;
/// `retired` is programmed 0 before the segment is erased, so a cut during the erase never leaves a half-erased segment
/// that still reads as live.
struct SegmentHeader {
  uint32_t magic;  ///< kSegmentMagic
  uint32_t epoch;
  uint32_t epochCheck;  ///< ~epoch
  uint32_t retired;     ///< kErased while the segment is live
};
static_assert(sizeof(SegmentHeader) == kSegmentHeaderBytes, "a segment header is 16 bytes");

/// A face-table entry. In use once `claimed` reads zero. The face is written first and `claimed` last, so
/// an entry cut short reads as neither free nor in use, and is never claimed again.
struct FaceEntry {
  uint32_t face;  ///< faceOf(family, ppem, weight)
  uint32_t claimed;
};
static_assert(sizeof(FaceEntry) == 8, "a face entry is 8 bytes");

constexpr uint32_t kFaceTableOffset = kStateSectorOffset;
constexpr uint32_t kWipeWordOffset = kFaceTableOffset + kFaceEntries * sizeof(FaceEntry);
static_assert(kFaceEntries <= 32, "claimed faces are tracked in a 32-bit mask");

/// An index rebuild, journaled in the rest of the state sector after the wipe word. `base`, programmed first, is the
/// epoch of the oldest live segment when the rebuild began: no slot written since names an older one. `done` is
/// programmed 0 once the last slot is in, so an entry with `base` and an erased `done` is a rebuild a power cut
/// interrupted. Entries are used in order, each programmed once; with all of them used, the next rebuild wipes the
/// store instead, which empties the journal.
struct JournalEntry {
  uint32_t base;
  uint32_t done;
};
constexpr uint32_t kJournalOffset = kWipeWordOffset + 4;
constexpr uint32_t kJournalEntries = (kStateSectorOffset + kSectorBytes - kJournalOffset) / sizeof(JournalEntry);

inline uint32_t fnv1a(const void* data, const size_t len, uint32_t hash = 2166136261u) {
  const auto* bytes = static_cast<const uint8_t*>(data);
  for (size_t i = 0; i < len; ++i) {
    hash ^= bytes[i];
    hash *= 16777619u;
  }
  return hash;
}

/// What the caller knows before an install: per style block, every family's styles in the set's order, its mode and
/// its bytes (flash mode: the TTF file and its CPac, if any; SD mode: its tables and their directory, any CPac among
/// them). SD-mode blocks follow every flash-mode one, so they map together.
struct PlanInput {
  uint8_t styleCount;
  uint8_t styleMode[kMaxStyles];
  uint32_t styleBytes[kMaxStyles];
  uint32_t usableBytes;   ///< NorFlash::size(): the partition below the language slot
  uint32_t freeMapPages;  ///< NorFlash::freeMapPages(), measured while nothing of the store is mapped
  /// Pages another mapping needs beside the open store (on the C3, a book's hyphenation trie: TtfFont::Hooks), taken
  /// out of the log while the log keeps kMinLogPages; else the plan is made without them.
  uint32_t reservedMapPages;
};

struct Layout {
  Geometry geometry;
  uint32_t styleOffset[kMaxStyles];
  uint32_t styleSize[kMaxStyles];
  uint8_t styleMode[kMaxStyles];
};

/// Region sizes from the mapping budget:
///   log pages = free pages - mapped style pages - index pages - pair pages - 2 spare - reserved pages,
/// the reserved pages left out again when the log would be under kMinLogPages with them; also bounded by the
/// partition and by the format (a page a segment, at most kMaxSegments of them, under
/// kMaxLogBytes: 63 pages). The index gets enough pages that 70 % of its slots holds the records the log
/// holds, so it does not fill first: kExpectedRecordSd bytes each when the body (the first style) is in SD mode, a
/// font too large for flash mode being a CJK font, else kExpectedRecordFlash. Flash-mode blocks map one at a time,
/// so the largest counts; SD-mode blocks map together, so all count. False when the log would be under
/// kMinLogPages, or an SD-mode block comes before a flash-mode one.
bool planLayout(const PlanInput& in, Layout& out);

}  // namespace glyphstore
