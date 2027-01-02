#pragma once
#include <EpdFontFamily.h>
#include <GlyphRun.h>
#include <HalStorage.h>

#include <cstdint>
#include <memory>
#include <new>  // std::destroying_delete_t
#include <string>
#include <string_view>
#include <vector>

class BuildArena;  // lib/Memory -- optional page-scoped storage for the arena bytes
#ifdef BUILD_ARENA_TRACE
#include <BuildArena.h>  // the rewind fill a destroyed line checks its bytes against

#include <cstdio>
#include <cstdlib>
#endif
namespace serialization {
class BufferedFileWriter;  // lib/Serialization -- where a block writes itself
class BufferedFileReader;  // and where it reads itself back
}  // namespace serialization

#include "../TokenBoundary.h"
#include "../VerticalOrientation.h"
#include "Block.h"
#include "BlockStyle.h"

// Represents a line of text on a page.
//
// All per-word data lives in ONE flat heap allocation (the arena) instead of
// four parallel vectors (words, xpos, styles, sizes). A resident page holds
// ~25-30 of these blocks, and the vector-of-string layout cost ~250 throwing
// allocations per page load -- the primary driver of heap fragmentation on the
// ESP32-C3 (~380 KB heap, no compaction).
//
// Ported from the sibling crosspoint-reader project's PR #2547 ("Flatten
// TextBlock word storage into single allocation"), which flattens the same
// structure but carries focus-reading annotations; adapted here to carry this
// fork's optional per-word inline font-size array instead.
//
// Arena layout, in order (alignment holds by construction: the 4-byte word fonts come
// first, then the two 16-bit arrays, and the arena base is allocator-aligned; RISC-V
// faults on unaligned multi-byte access):
//   WordFont fonts[fontCount]     present only on a line with words in fonts of their own
//   uint16_t textOff[wordCount]   byte offset of word i's text within text[]
//   int16_t  xpos[wordCount]
//   uint8_t  styles[wordCount]    low 7 bits EpdFontFamily::Style, bit 7 = continues
//   uint8_t  sizes[wordCount]     present only when sizesPresent
//   uint8_t  fontSlots[wordCount] present with fonts: 0 the block's font, n fonts[n - 1]
//   char     text[textBytes]      all words back to back, each NUL-terminated
//   annotation region             present only when annotationBytes_ != 0, read with memcpy (it may start at an odd
//   offset):
//                                 u16 count, then count records of 10 B (u16 firstWord, u16 wordCount, s16 x, u16
//                                 width, u8 kind, u8 len), then the ruby texts back to back, len bytes each, no NUL.
//                                 For an Emphasis record len is the mark and no text follows; for a Combine or a
//                                 Frame record 0.
//   bidi region                   present only when bidiBytes_ != 0, after the annotation region, read with memcpy:
//                                 u8 parts (bit 0 display forms, bit 1 logical order, bit 2 glyph forms; bits 3-7
//                                 reserved), then [forms, with bit 0 or bit 2: u16 offset[wordCount] into the texts
//                                 that follow, 0xFFFF for none; then the forms], then [order: u8 position[wordCount]].
//                                 A display form is UTF-8, NUL-terminated: what a right-to-left line draws for the word
//                                 (its characters in visual order), kept only where it differs from the word's text. A
//                                 glyph form is what a shaped word is drawn as (writing modes step 2, decision 4):
//                                 0xFF, which no UTF-8 form starts with, a u16 glyph count, the compact glyph records
//                                 (GlyphRun.h), then 0x00. A word has one form at most. The order is each word's place
//                                 in reading order, kept only when it is not the stored order.
//
// Lines without annotations cost nothing: the idea of crosspoint-reader #2772 (Uri Tauber) and #2735 (William Floyd),
// which drop empty ruby vectors; here the bytes are not written at all. The bidi region likewise.
//
// Each word is stored NUL-terminated so render() can hand `text + textOff[i]`
// straight to C APIs (drawText) with no std::string materialization.
//
// Per-word sizes are the inline CSS font-size percent of the block size. The
// array is omitted from the arena entirely when every word is at 100% (the
// overwhelmingly common case), so ordinary lines pay zero per-word RAM or
// section-cache cost. The word fonts likewise: only a line that mixes font
// families (Publisher Fonts, see WordFont) carries them.
// The slice of BlockStyle a laid-out line still needs once it is resident.
//
// A TextBlock is the *product* of layout: the parser has already consumed the
// margins, padding, indent and float zones to compute each word's xpos and the
// line's y, and baked the results into the arena. Only the font selection is
// still needed, because rendering resolves glyphs lazily at draw time.
// `alignment` is not read by render() either, but it is cheap and the pipeline
// golden dump reports it, so it stays as layout provenance.
//
// Keeping the full 52-byte BlockStyle here cost ~1.2 KB per resident page
// (~28 lines/page) in fields nothing on the reader path could read --
// getBlockStyle() had no callers outside the test dump. The same fields were
// also 19 dead bytes per line in the section cache, so they are no longer
// serialized either. See BlockStyle for the parse-time-only fields (floatZones,
// fromBrElement, fontResolved) that are deliberately absent.
//
// RTL / CJK note: this slice is not a barrier to either. CJK line breaking happens
// in ParsedText -- a word with CJK characters becomes one token per allowed break
// (CjkLineBreak.h) -- so a CJK line reaches TextBlock already broken and positioned
// like any other; of its token boundaries only the continuation bit is kept.
// For RTL, the direction state the compiled-content design reserves is per-word
// bidiLevel and a base-direction flag on the block (see CompiledContent.h), not
// a BlockStyle field -- BlockStyle has no direction member at all. Mirroring
// margins/padding/floats is an *input* to positioning, done upstream in the
// parser where the full BlockStyle still lives; a resident block only ever holds
// the resulting xpos/y. `alignment` is kept partly because RTL text is
// right-aligned. Nothing here is lost: the dropped fields remain in BlockStyle
// and on disk, so widening this struct later is a local change.
struct RenderStyle {
  TextScale fontSizeMultiplier;
  int32_t headingFontId = 0;  // 0 = body font scaled by fontSizeMultiplier
  CssTextAlign alignment = CssTextAlign::Justify;
  // The Character Spacing the line was laid out with, in hundredths of an em (TextSpacing::letterHundredths).
  int8_t letterSpacing = 0;
};

// Soft hyphen byte pattern used throughout EPUBs (UTF-8 for U+00AD). Layout measures widths
// with these excluded, so they must not reach the glyph stream either; TextBlock strips them
// while filling its arena. Declared here (rather than in ParsedText.cpp, where the layout-side
// helpers live) because both sides of that copy need the same pattern.
inline constexpr char SOFT_HYPHEN_UTF8[] = "\xC2\xAD";
inline constexpr size_t SOFT_HYPHEN_BYTES = 2;

class TextBlock final : public Block {
 public:
  // A font a word is set in other than its block's: a word in another of the book's families (Publisher Fonts' Accents
  // and All Text: an inline span in the accent family, an inline <code> in the book's code family) is measured and
  // drawn in that family's face at the block's size, with its own residual scale in place of the block's
  // fontSizeMultiplier (the word's size percent still applies on top). A line holds the fonts its words use, at most
  // one per family the reader hands the build, and a slot byte per word. Per-word font slots follow
  // crosspoint-reader PR #3934 (Justin Mitchell): its MAX_WORD_FONTS table and slot per word.
  struct WordFont {
    int32_t fontId = 0;  // a full 32-bit font ID; 0: the block's own font
    TextScale scale;
  };
  static constexpr uint8_t kMaxWordFonts = 8;
  // A word's size as layout keeps it: its inline font-size percent of the block's size, and its font slot, an index
  // into WordRange::fontTable (0, the default, is the block's font until a family says otherwise).
  struct WordSize {
    uint8_t pct = 100;
    uint8_t fontSlot = 0;
  };
  // A box over a run of the line's words, drawn in a band above them: the ruby of a group, or an emphasis run (`mark`;
  // `x`/`width` 0, unused). Two kinds take no band. A Combine record is a word of a vertical line set upright as one
  // block (tate-chu-yoko): `x` and `width` its cell, one em. A Frame record is a run of inline code with a box drawn
  // around it (ChapterHtmlSlimParser::setCodeStyle): `x` and `width` the box, wider than the words by the padding
  // layout put at its ends.
  enum class AnnotationKind : uint8_t { Ruby = 1, Emphasis = 2, Combine = 3, Frame = 4 };
  // Whether a record of `kind` is drawn in the band above the line, which the line then reserves.
  static constexpr bool drawnInBand(const AnnotationKind kind) {
    return kind == AnnotationKind::Ruby || kind == AnnotationKind::Emphasis;
  }
  static constexpr size_t kMaxAnnotationText = 255;
  struct Annotation {
    uint16_t firstWord = 0;  // the line's word index
    uint16_t wordCount = 0;
    int16_t x = 0;       // the box, in wordXpos's space
    uint16_t width = 0;  // at least the ruby's advance at half the base size
    AnnotationKind kind = AnnotationKind::Ruby;
    uint8_t mark = 0;       // an emphasis run's mark; 0 for ruby
    std::string_view text;  // the ruby, at most kMaxAnnotationText bytes; empty for emphasis
  };
  struct ArenaRoom;  // what a page's lines may take from their arena; see make()

 private:
  RenderStyle renderStyle;
  uint16_t numWords = 0;
  uint16_t textBytes = 0;  // total size of the text region, including one NUL per word
  bool sizesPresent : 1 = false;
  bool isValid : 1 = true;
  bool stretchAbove_ : 1 = false;  // see setStretchAbove
  uint8_t wordFontCount = 0;       // the line's word fonts (see WordFont); 0 on a line in the block's font alone
  // Eight bits in the struct's pad byte: a line of a vertical-rl page (see setVertical), how its marks are set down
  // the column (two bits, setColumnMarks), whether it has a Ruby or Emphasis record (it reserves the band above its
  // base), whether the arena is ours to free (see arena), whether the object itself was built in a build arena (make,
  // operator delete), whether the PageLine that holds it was (setHolderInArena), and refusedForHeap().
  bool vertical_ : 1 = false;
  ColumnMarks columnMarks_ : 2 = ColumnMarks::Standard;
  bool annotationBand_ : 1 = false;
  bool arenaOwned_ : 1 = false;
  bool objectInArena_ : 1 = false;
  bool refusedForHeap_ : 1 = false;
  bool holderInArena_ : 1 = false;
  // The ONLY allocation. Heap by default (nothrow, so OOM yields an invalid block instead of
  // abort() -- bare new is not nothrow with -fno-exceptions). A section build that lends a
  // scratch region (the borrowed secondary framebuffer) hands it in through the range
  // constructor: the bytes are then bump-allocated in the page's block of that region and are
  // not ours to free -- the parser rewinds the block once the page is serialised. Per line
  // this was the largest of three heap allocations, ~7,000 per book (memory audit 2026-09, R2).
  uint8_t* arena = nullptr;
  uint16_t annotationBytes_ = 0;  // the annotation region's size (see the arena layout); 0: none
  uint16_t bidiBytes_ = 0;        // the bidi region's size (see the arena layout); 0: none
  // The bidi region's parts byte, a word without a form, a glyph form's lead byte, and the on-disk word count's flag
  // for the region.
  static constexpr uint8_t kBidiDisplayForms = 0x01;
  static constexpr uint8_t kBidiLogicalOrder = 0x02;
  static constexpr uint8_t kBidiGlyphForms = 0x04;  // parts bit 2: glyph forms (writing modes step 2, decision 4)
  static constexpr uint8_t kGlyphFormLead = 0xFF;   // a glyph form's first byte, which no UTF-8 form starts with
  static constexpr uint16_t kNoDisplayForm = 0xFFFF;
  static constexpr uint16_t kBidiWordCountBit = 0x8000;
  // The on-disk word count's flag for Mainland marks (Centred has the flags byte's bit 3); a line holds at most 10,000
  // words, so the bit is free.
  static constexpr uint16_t kMainlandMarksWordCountBit = 0x4000;
  // Takes the arena bytes from `scratch` when given and it has room, as `room` allows (see ArenaRoom; null: any room),
  // else the heap (new (std::nothrow)). False on OOM.
  bool allocArena(size_t size, BuildArena* scratch, ArenaRoom* room = nullptr);
  // Whether `arena` can hand out `bytes` at `align` and still have `keepFree` free after them, whatever the padding.
  static bool roomKeepsFree(const BuildArena& arena, size_t bytes, size_t align, size_t keepFree);
  // Typed views into the arena, bound once after the arena is filled. All
  // 16-bit bases sit at even offsets, so direct dereference is alignment-safe.
  const uint16_t* textOffArr = nullptr;
  const int16_t* xposArr = nullptr;
  const uint8_t* stylesArr = nullptr;
  const uint8_t* sizesArr = nullptr;  // null when !sizesPresent
  const char* textArr = nullptr;

  // Byte offsets of each arena region from the arena base. Single source of
  // truth for the layout, shared by the fill path, bindArenaPointers() and
  // arenaSize() so the in-RAM and on-disk layouts can never drift apart.
  struct ArenaOffsets {
    size_t textOff, xpos, styles, sizes, fontSlots, text, annotations;
  };
  static ArenaOffsets arenaOffsets(uint16_t wordCount, bool hasSizes, uint8_t fontCount, uint16_t textBytes);
  // The word fonts and the slots, addressed from the arena rather than held: a pointer each on every line of a
  // resident page would cost more than the rare line that has them saves. Only when wordFontCount != 0.
  const WordFont* wordFontsArr() const { return reinterpret_cast<const WordFont*>(arena); }
  const uint8_t* fontSlotsArr() const { return reinterpret_cast<const uint8_t*>(textArr) - numWords; }

  // Process-wide render option (see setGuideDots): set by the reader activity
  // from settings before pages render. Not per-block state -- blocks are cached
  // and shared across renders, and the aid applies uniformly to every line.
  static bool guideDotsEnabled;

  TextBlock() = default;  // deserialize() fills the fields directly
  static size_t arenaSize(uint16_t wordCount, bool hasSizes, uint8_t fontCount, uint16_t textBytes,
                          uint16_t annotationBytes = 0, uint16_t bidiBytes = 0);
  const uint8_t* annotationRegion() const { return reinterpret_cast<const uint8_t*>(textArr) + textBytes; }
  // Whether the region read from a file is consistent with the line (see deserialize).
  bool annotationsValid() const;
  const uint8_t* bidiRegion() const { return annotationRegion() + annotationBytes_; }
  // Whether the bidi region read from a file is consistent with the line (see deserialize).
  bool bidiValid() const;
  // The first byte of word i's form, UTF-8 or glyphs, inside the region's texts; nullptr when it has none.
  const uint8_t* formAt(uint16_t i) const;
  // Word i's display form; nullptr when it has none (a glyph form is none).
  const char* displayForm(uint16_t i) const;
  void bindArenaPointers();

  // Effective render scale of word i: its font's scale (a word font's own, else the block multiplier) x the word's
  // size percent.
  TextScale wordScale(const uint16_t i) const {
    const WordFont* font = wordFont(i);
    const TextScale base = font ? font->scale : renderStyle.fontSizeMultiplier;
    return sizesPresent ? base * TextScale::percent(sizesArr[i]) : base;
  }
  // The font word i is drawn in: its word font's, else the block's (`blockFontId`).
  int wordFontId(const uint16_t i, const int blockFontId) const {
    const WordFont* font = wordFont(i);
    return font ? font->fontId : blockFontId;
  }

 public:
  // Spare high bit of the packed style byte: EpdFontFamily::Style only uses bits 0-6.
  static constexpr uint8_t WORD_CONTINUES_BIT = 0x80;
  // A logical order numbers its words in a byte.
  static constexpr size_t kMaxOrderedWords = 255;

  // Flatten-on-construct: copies the layout-time vectors into the arena; the
  // vectors die with the caller. An all-100% sizes vector is normalized to "no
  // sizes". On arena OOM the block is empty and valid() is false -- callers must
  // check and drop the line instead of using it.
  explicit TextBlock(std::vector<std::string> words, std::vector<int16_t> word_xpos,
                     std::vector<EpdFontFamily::Style> word_styles, const BlockStyle& blockStyle = BlockStyle(),
                     std::vector<uint8_t> word_sizes = {}, const std::vector<bool>& word_continues = {});

  // Slice of a laid-out block, addressed directly in the caller's storage.
  // Layout produces lines as [first, first + count) windows over the block's word arrays;
  // this lets the arena be filled straight from those arrays, so a line costs ONE allocation
  // (the arena) instead of also heap-copying every word's std::string into a throwaway
  // per-line vector first. `xpos` is the one array layout computes per line rather than per
  // block, so it is passed separately and is indexed from 0, not from `first`.
  // `sizes` may be empty, meaning every word is at 100%.
  // A right-to-left line hands over its pieces as views (`wordViews`), with their display forms and the line's logical
  // order, so it builds no per-line strings: the arena copies the bytes anyway.
  struct WordRange {
    const std::vector<std::string>* words = nullptr;
    // `count` views, indexed from 0 (with `first` 0): when set, used in place of `words`, and `styles`, `sizes` and
    // `boundaries` are the line's own vectors too.
    const std::string_view* wordViews = nullptr;
    // `count` forms, indexed from 0: what each word is drawn as. Null, or an empty view for a word: none. A form is
    // kept only where it differs from the word's text (soft hyphens stripped), and never one led by 0xFF (not UTF-8).
    const std::string_view* displayForms = nullptr;
    // `count` runs, indexed from 0: what each word is drawn as when it is a shaped run, in drawn pixels. Null, or a run
    // with count 0: none. A word with a glyph form has no display form. A run that is not exactly `count` whole records
    // in its `bytes` makes the block invalid.
    const GlyphRun* glyphForms = nullptr;
    // `count` positions, indexed from 0: each word's place in reading order. Null: reading order is stored order. Kept
    // only when it is not the identity; one that is not a permutation of [0, count), or on a line of more than
    // kMaxOrderedWords words, makes the block invalid.
    const uint8_t* logicalOrder = nullptr;
    const std::vector<EpdFontFamily::Style>* styles = nullptr;
    const std::vector<WordSize>* sizes = nullptr;  // may be null/empty => uniform 100%, the block's font
    // Layout's per-word boundaries, indexed like `words`; only `continues` is kept (style bit 7).
    // May be null, meaning every word is space-separated.
    const std::vector<TokenBoundary::Boundary>* boundaries = nullptr;
    // What the sizes' font slots stand for: kMaxWordFonts entries, a fontId of 0 the block's font. Null: every word
    // in the block's font.
    const WordFont* fontTable = nullptr;
    // The boxes over the range's words, indexed from the line's first word, in firstWord order. Null: none.
    const std::vector<Annotation>* annotations = nullptr;
    size_t first = 0;
    size_t count = 0;
  };

  // Range constructor: same product as the vector constructor above, without the intermediate
  // copies. Soft hyphens are stripped during the arena copy (they must not reach the glyph
  // stream, and the measured widths already exclude them), which is what the vector path used
  // a mutable copy of each word for.
  // xpos by const reference, not by value: it is only read (copied into the arena below), and
  // by-value forced the caller to hand over a vector it had just built, which meant one heap
  // allocation per rendered LINE for pure scratch. See ParsedText::extractLine.
  // `scratch`: see the arena member. Null (the default, and the reader-side deserialize path)
  // means the heap. `room`: what the page's lines may take from `scratch` (see ArenaRoom); null: any room.
  TextBlock(const WordRange& range, const std::vector<int16_t>& word_xpos, const BlockStyle& blockStyle,
            BuildArena* scratch = nullptr, ArenaRoom* room = nullptr);
  ~TextBlock() override {
#ifdef BUILD_ARENA_TRACE
    // Host only: bytes taken from a build arena that read its rewind fill were given back before this line died.
    if (!arenaOwned_ && buildArenaLooksRewound(arena, arenaBytes())) {
      std::fprintf(stderr, "TextBlock destroyed after its arena block was rewound\n");
      std::abort();
    }
#endif
    if (arenaOwned_) delete[] arena;
  }
  TextBlock(const TextBlock&) = delete;
  TextBlock& operator=(const TextBlock&) = delete;

  // What the lines of one page may take from their arena (memory-and-parsing 9b), held by the one who lays the page out
  // and handed to make() for each of its lines:
  //  - a line's object goes into the arena only while `keepFree` bytes stay free after it, else the heap;
  //  - while the page's objects there have taken room the page's line bytes have not given back (`displaced`), line
  //    bytes that would leave less than `keepFree` free go to the heap, one block, and give that much back;
  //  - with nothing displaced, the bytes take any room, as before 9b.
  // The page's owner clears `displaced` when the page's block is new, and restores it, when a block inside the page is
  // released (a grid row laid out again or refused), to what it was when that block opened. With that, on a page
  // whose blocks only grow or are released that way, the page's lines take more of the arena than they did before 9b
  // only while `keepFree` stays free: the room `keepFree` holds for (the image walk's stage, ChapterHtmlSlimParser) is
  // there wherever it was before 9b. One exception: bytes the heap refuses while giving back take the arena as before
  // 9b (allocArena), and the room is short of that by what is still displaced until later bytes give it back.
  // SIZE_MAX for `keepFree`: no object goes into the arena.
  struct ArenaRoom {
    size_t keepFree = SIZE_MAX;
    size_t displaced = 0;
    // Where an object of the page goes in `arena` under the first rule above: `bytes` at `align` while `keepFree`
    // stays free after them, counted in `displaced` with their padding. Null otherwise, and the object takes the heap.
    // The one place the rule is applied, for every kind of object a page puts there.
    void* placeObject(BuildArena& arena, size_t bytes, size_t align);
  };
  // A laid-out line, the object where its bytes go: in `arena` as `room` allows, else on the heap
  // (new (std::nothrow), as before). Null `room`: the object on the heap, the bytes in `arena` while it has room. An
  // object built in the arena lives in the caller's block of it and must be destroyed before that block is rewound;
  // its bytes, wherever they are, go with it. Null when the heap refuses the object; check valid() as for the
  // constructor.
  static std::unique_ptr<TextBlock> make(const WordRange& range, const std::vector<int16_t>& word_xpos,
                                         const BlockStyle& blockStyle, BuildArena* arena, ArenaRoom* room);
  // Every delete of a TextBlock comes here (a C++20 destroying operator delete, so std::unique_ptr<TextBlock> stays the
  // type everywhere): it runs the destructor, and gives the memory back to the heap only when the heap made the object
  // (new (std::nothrow)); an arena's goes with its block's rewind. Defined in the class: out of line, GCC 16 takes the
  // heap path's call for a mismatch with the nothrow new (-Wmismatched-new-delete, a false positive).
  static void operator delete(TextBlock* const block, std::destroying_delete_t) {
#ifdef BUILD_ARENA_TRACE
    // Host only: an object whose own bytes read the rewind fill was destroyed after the arena block it lives in.
    if (buildArenaLooksRewound(block, sizeof(TextBlock))) {
      std::fprintf(stderr, "TextBlock destroyed after the arena block it was built in was rewound\n");
      std::abort();
    }
#endif
    const bool inArena = block->objectInArena_;
    block->~TextBlock();
    if (!inArena) ::operator delete(block);
  }
  bool objectInArena() const { return objectInArena_; }
  // The PageLine that holds this line keeps here whether it was built in a build arena (PageLine::make,
  // PageLine::objectInArena): a spare bit of this object's pad byte, where the PageLine has no byte to spare on the
  // C3 (12 B: its vtable pointer, x and y, and this line's pointer). Only PageLine::make sets it.
  void setHolderInArena() { holderInArena_ = true; }
  bool holderInArena() const { return holderInArena_; }
  // Page Fill may add space above this line (ChapterHtmlSlimParser::fillPage). Only while its page is laid out: it is
  // not in the section file.
  void setStretchAbove() { stretchAbove_ = true; }
  bool stretchAbove() const { return stretchAbove_; }

  const RenderStyle& getRenderStyle() const { return renderStyle; }
  // The space between the line's letters, which its words were measured with (RenderStyle::letterSpacing).
  void setLetterSpacing(const int8_t hundredths) { renderStyle.letterSpacing = hundredths; }
  bool isEmpty() override { return numWords == 0; }
  bool valid() const { return isValid; }
  // An invalid block that more memory would have made.
  bool refusedForHeap() const { return refusedForHeap_; }
  // The size of the line's arena (its words' texts, offsets, positions, styles, sizes and fonts, its annotations and
  // its bidi region), whether on the heap or in a lent region; the TextBlock object itself is not counted. For the host
  // dump's page figures; 0 when it has none.
  size_t arenaBytes() const {
    return arena != nullptr ? arenaSize(numWords, sizesPresent, wordFontCount, textBytes, annotationBytes_, bidiBytes_)
                            : 0;
  }
  // A line of a vertical-rl page: drawn down its column, in the turned frame Page::render sets up (VerticalDraw.h).
  // Set by the page's builder; kept in the cache.
  void setVertical(const bool vertical) { vertical_ = vertical; }
  bool isVertical() const { return vertical_; }
  // How the line's punctuation is set down its column (VerticalOrientation.h): ：； upright in Chinese, 、。 centred in
  // Traditional Chinese. Standard on a horizontal line. Set by the page's builder; kept in the cache.
  void setColumnMarks(const ColumnMarks marks) { columnMarks_ = marks; }
  ColumnMarks columnMarks() const { return columnMarks_; }
  uint16_t wordCount() const { return numWords; }
  // NUL-terminated by construction; safe to pass to C APIs directly.
  const char* wordText(const uint16_t i) const { return textArr + textOffArr[i]; }
  uint16_t wordTextLen(const uint16_t i) const {
    const uint16_t end = (i + 1 < numWords) ? textOffArr[i + 1] : textBytes;
    return end - textOffArr[i] - 1;  // exclude the NUL
  }
  // What word i is drawn as: its display form (a right-to-left word's characters in visual order), else its text.
  // NUL-terminated. A line without the bidi region (every Latin and CJK line) is answered inline, with no call. A word
  // with a glyph form answers its text: the glyphs are drawn from glyphForm, and its text stays its logical text.
  const char* wordDrawText(const uint16_t i) const {
    const char* form = bidiBytes_ != 0 ? displayForm(i) : nullptr;
    return form != nullptr ? form : wordText(i);
  }
  bool hasDisplayForm(const uint16_t i) const { return bidiBytes_ != 0 && displayForm(i) != nullptr; }
  // Whether word i is drawn as a shaped run (its glyph form), and the run, in drawn pixels: count 0 when it has none.
  // The run's records point into the arena, valid as long as the block.
  bool hasGlyphForm(uint16_t i) const;
  GlyphRun glyphForm(uint16_t i) const;  // count 0 when word i has none
  // Word i's place in reading order; i when the line has no logical order (it reads in stored order).
  uint8_t logicalPosition(uint16_t i) const;
  // The line's words in reading order: order[k] is the index of the word read k-th, for every k < wordCount(); `order`
  // holds at least that many. A right-to-left line stores its words in visual order, so a consumer that reads (a link
  // matched against its text, the page's text for a QR code) walks this instead of the stored order.
  void readingOrder(uint16_t* order) const;
  // The line's text in reading order, appended to `out`: each word's logical text, with a space between two words
  // unless they read as one: the halves of a token (stored side by side, the right one with the continues bit), or
  // two CJK characters, which the parser splits without a space (utf8IsUnspacedCjk on either side of the seam).
  void appendReadingText(std::string& out) const;
  bool hasLogicalOrder() const { return bidiBytes_ != 0 && (bidiRegion()[0] & kBidiLogicalOrder) != 0; }
  int16_t wordXpos(const uint16_t i) const { return xposArr[i]; }
  EpdFontFamily::Style wordStyle(const uint16_t i) const {
    return static_cast<EpdFontFamily::Style>(stylesArr[i] & ~WORD_CONTINUES_BIT);
  }
  // True when word i is glued to word i-1 with no space between them: the two halves of a
  // bionic-reading word, an attached punctuation token, a styled run that changes mid-word.
  // Word 0 carries the flag layout gave the line's first token, so it is only meaningful for
  // i > 0. Rides in the spare high bit of the style byte, so it costs no RAM and no cache
  // bytes; a cache written before the bit existed simply reports false everywhere.
  bool wordContinues(const uint16_t i) const { return (stylesArr[i] & WORD_CONTINUES_BIT) != 0; }
  bool hasWordSizes() const { return sizesPresent; }
  uint8_t wordSizePct(const uint16_t i) const { return sizesPresent ? sizesArr[i] : 100; }
  // Diagnostic/test helper: materializes the per-word size vector (empty when uniform).
  std::vector<uint8_t> getWordSizes() const {
    return sizesPresent ? std::vector<uint8_t>(sizesArr, sizesArr + numWords) : std::vector<uint8_t>{};
  }
  // Word i's font of its own (see WordFont); nullptr when it is in the block's font.
  const WordFont* wordFont(const uint16_t i) const {
    if (wordFontCount == 0) return nullptr;
    const uint8_t slot = fontSlotsArr()[i];
    return slot == 0 ? nullptr : &wordFontsArr()[slot - 1];
  }
  // Largest per-word size percent on this line (100 when uniform). The line's
  // vertical advance scales with this so an enlarged inline word doesn't collide
  // with the next line.
  uint8_t maxSizePct() const;
  // The same of the line `range` is made into, before it is: the page must have room for the line it gets.
  static uint8_t maxSizePctOf(const WordRange& range);

  uint16_t annotationCount() const;
  Annotation annotation(uint16_t i) const;
  bool hasAnnotations() const { return annotationBytes_ != 0; }
  // Whether word `wordIdx` is set upright as one block (a Combine record, tate-chu-yoko).
  bool isCombined(uint16_t wordIdx) const;
  // Half the line's ascender when the line has a ruby or an emphasis run, else 0: the band above the base the ruby is
  // drawn in.
  int annotationBand(const GfxRenderer& renderer, int fontId) const;
  // The same band from what a layout knows before the line exists.
  static int annotationBandFor(const GfxRenderer& renderer, int effFontId, TextScale blockScale, uint8_t maxSizePct);
  // How far below the band the line's baseline sits: the ascender of its tallest word size, which render() draws every
  // word's baseline at. From what a layout knows before the line exists, as annotationBandFor is.
  static int lineAscenderFor(const GfxRenderer& renderer, int effFontId, TextScale blockScale, uint8_t maxSizePct);
  // The width of a word of a horizontal line at `scale`, drawn with this space between its letters
  // (RenderStyle::letterSpacing): what the pen walks where there is some, the text's width where there is none.
  static int horizontalWidth(const GfxRenderer& renderer, int font, const char* text, EpdFontFamily::Style style,
                             TextScale scale, int8_t letterSpacing);
  // How far down from the line's top its text reaches: its tallest word's full line height, under the band. More than
  // the line's advance under a tight spacing.
  int textHeight(const GfxRenderer& renderer, int fontId) const;
  // No word draws scaled: block multiplier 1, no heading font, no word sizes, no SUP/SUB/SMALL_CAPS, no annotations,
  // not vertical.
  bool drawsUnscaled() const;

  // Screen box of one word, in the same coordinate space render(fontId, x, y)
  // draws it in. Shares render()'s geometry rather than restating it: the
  // effective font (a heading block draws with headingFontId, a word in another
  // family with its word font), the per-word scale, the baseline alignment that
  // shifts smaller words down, and the SUP/SUB offsets all have to agree, or a
  // caller drawing over a word lands beside it. Used by the dictionary's
  // word-selection overlay.
  // On a vertical line the width is the word's run down its column; a shaped word's is its glyph run's advance.
  struct WordBox {
    int16_t x = 0;
    int16_t y = 0;
    int16_t width = 0;
    int16_t height = 0;
    // Everything else render() needs to draw this word, so a caller repainting
    // over it produces the same glyphs: a heading block draws with its own
    // font, and a word may carry a style and a size scale of its own.
    int fontId = 0;
    EpdFontFamily::Style style = EpdFontFamily::REGULAR;
    TextScale scale;
    int8_t letterSpacing = 0;  // hundredths of an em (GfxRenderer::letterSpacingFP)
  };
  WordBox wordBox(const GfxRenderer& renderer, uint16_t i, int fontId, int x, int y) const;

  // Guide dots reading aid: when enabled, render() draws a small dot centered in
  // the empty space between adjacent words of a line -- never before the first
  // word or after the last. Idea from CrossInk (https://github.com/uxjulia/CrossInk),
  // reimplemented clean-room from its user-facing description. Render-time only:
  // word layout is untouched, so the flag is NOT part of the section cache key
  // and toggling it never triggers a section rebuild.
  static void setGuideDots(const bool enabled) { guideDotsEnabled = enabled; }

  // given a renderer works out where to break the words into lines
  void render(const GfxRenderer& renderer, int fontId, int x, int y) const;
  BlockType getType() override { return TEXT_BLOCK; }
  bool serialize(serialization::BufferedFileWriter& out) const;
  // `scratch`: the arena bytes come from it when given (a page drawn mid-build takes them from
  // the build's lent region, inside a block the caller opens and closes); null means the heap.
  static std::unique_ptr<TextBlock> deserialize(serialization::BufferedFileReader& in, BuildArena* scratch = nullptr);
};
