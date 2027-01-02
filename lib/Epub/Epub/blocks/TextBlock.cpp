#include "TextBlock.h"

#include <BufferedFileIO.h>
#include <BuildArena.h>
#include <GfxRenderer.h>
#include <LetterSpacing.h>
#include <Logging.h>
#include <Memory.h>
#include <Serialization.h>
#include <Utf8.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "../TextEmphasis.h"
#include "../VerticalDraw.h"

bool TextBlock::guideDotsEnabled = false;

// 32-bit layout: vptr 4, RenderStyle 12, five scalars and the flag bits' byte 8, arena 4, annotationBytes_ and
// bidiBytes_ 4, five views 20.
static_assert(sizeof(void*) != 4 || sizeof(TextBlock) == 52, "a resident page holds ~28 TextBlocks");

namespace {
// Style and continuation share one arena byte: bits 0-6 are the EpdFontFamily::Style, bit 7
// says the word is glued to its predecessor. See TextBlock::wordContinues.
constexpr size_t kAnnotationRecordBytes = 10;  // u16 firstWord, u16 wordCount, s16 x, u16 width, u8 kind, u8 len
constexpr size_t kAnnotationHeaderBytes = 2;   // u16 count
constexpr size_t kGlyphFormHeaderBytes = 3;    // a glyph form's lead byte, then its u16 glyph count, little-endian
constexpr size_t kCutRecords = SIZE_MAX;       // glyphRecordBytes' answer when a record runs past its room

// The bytes `count` whole glyph records take at `records`, `room` bytes there; kCutRecords when one is cut off.
size_t glyphRecordBytes(const uint8_t* records, const uint16_t count, const size_t room) {
  size_t pos = 0;
  for (uint16_t i = 0; i < count; i++) {
    GlyphRecord record;
    size_t read = 0;
    if (!glyph_run::decode(records + pos, room - pos, &record, &read)) return kCutRecords;
    pos += read;
  }
  return pos;
}

bool knownKind(const uint8_t kind) {
  return kind == static_cast<uint8_t>(TextBlock::AnnotationKind::Ruby) ||
         kind == static_cast<uint8_t>(TextBlock::AnnotationKind::Emphasis) ||
         kind == static_cast<uint8_t>(TextBlock::AnnotationKind::Combine) ||
         kind == static_cast<uint8_t>(TextBlock::AnnotationKind::Frame);
}

// Whether one of the `count` records at `record` is drawn in the band above the line: a ruby or an emphasis run. A
// combined word is drawn in its own cell.
bool anyBandRecord(const uint8_t* record, const uint16_t count) {
  for (uint16_t j = 0; j < count; j++, record += kAnnotationRecordBytes) {
    if (TextBlock::drawnInBand(static_cast<TextBlock::AnnotationKind>(record[8]))) return true;
  }
  return false;
}

// The word the next Combine record at or after record index `from` names (`from` is left past it); UINT16_MAX when
// none is left. Records are in word order, so one walk serves a whole line.
uint16_t nextCombinedWord(const uint8_t* records, const uint16_t count, uint16_t& from) {
  for (; from < count; from++) {
    const uint8_t* record = records + from * kAnnotationRecordBytes;
    if (record[8] != static_cast<uint8_t>(TextBlock::AnnotationKind::Combine)) continue;
    uint16_t firstWord = 0;
    memcpy(&firstWord, record, 2);
    from++;
    return firstWord;
  }
  return UINT16_MAX;
}

uint8_t packStyle(const EpdFontFamily::Style style, const bool continues) {
  return static_cast<uint8_t>((static_cast<uint8_t>(style) & ~TextBlock::WORD_CONTINUES_BIT) |
                              (continues ? TextBlock::WORD_CONTINUES_BIT : 0));
}

// Calls `use` with each run of `word` between its soft hyphens, in order: together, the text the arena keeps of it.
template <typename Use>
void forEachKeptRun(const std::string_view word, Use&& use) {
  size_t start = 0;
  for (size_t pos = word.find(SOFT_HYPHEN_UTF8); pos != std::string_view::npos;
       pos = word.find(SOFT_HYPHEN_UTF8, start)) {
    use(word.substr(start, pos - start));
    start = pos + SOFT_HYPHEN_BYTES;
  }
  use(word.substr(start));
}

// Whether `form` is a display form the line keeps for `word`: not empty, and not the text the arena keeps of the word.
bool formDiffers(const std::string_view word, const std::string_view form) {
  if (form.empty()) return false;
  bool same = true;
  size_t at = 0;  // never past form.size()
  forEachKeptRun(word, [&](const std::string_view run) {
    if (!same) return;
    if (run.size() > form.size() - at || form.substr(at, run.size()) != run) {
      same = false;
      return;
    }
    at += run.size();
  });
  return !same || at != form.size();
}

// Whether `order` holds each of 0 .. count - 1 once; count at most 256.
bool isPermutation(const uint8_t* order, const size_t count) {
  uint8_t seen[256 / 8] = {};
  for (size_t i = 0; i < count; i++) {
    const uint8_t p = order[i];
    const auto bit = static_cast<uint8_t>(1u << (p & 7));
    if (p >= count || (seen[p >> 3] & bit) != 0) return false;
    seen[p >> 3] |= bit;
  }
  return true;
}

bool isIdentity(const uint8_t* order, const size_t count) {
  for (size_t i = 0; i < count; i++) {
    if (order[i] != i) return false;
  }
  return true;
}
}  // namespace

TextBlock::ArenaOffsets TextBlock::arenaOffsets(const uint16_t wordCount, const bool hasSizes, const uint8_t fontCount,
                                                const uint16_t textBytes) {
  // Layout documented in TextBlock.h: the word fonts (4-byte fields) first, then the 16-bit
  // arrays (textOff, xpos), then the 8-bit arrays (styles, optional sizes and font slots), then
  // the text blob. Without word fonts textOff sits at 0.
  const size_t wc = wordCount;
  ArenaOffsets o{};
  o.textOff = fontCount * sizeof(WordFont);
  o.xpos = o.textOff + wc * sizeof(uint16_t);
  o.styles = o.xpos + wc * sizeof(int16_t);
  o.sizes = o.styles + wc * sizeof(uint8_t);  // only meaningful when hasSizes
  o.fontSlots = o.sizes + (hasSizes ? wc * sizeof(uint8_t) : 0);
  o.text = o.fontSlots + (fontCount != 0 ? wc * sizeof(uint8_t) : 0);
  o.annotations = o.text + textBytes;
  return o;
}

size_t TextBlock::arenaSize(const uint16_t wordCount, const bool hasSizes, const uint8_t fontCount,
                            const uint16_t textBytes, const uint16_t annotationBytes, const uint16_t bidiBytes) {
  return arenaOffsets(wordCount, hasSizes, fontCount, textBytes).annotations + annotationBytes + bidiBytes;
}

bool TextBlock::roomKeepsFree(const BuildArena& arena, const size_t bytes, const size_t align, const size_t keepFree) {
  if (!arena.valid() || keepFree == SIZE_MAX) return false;
  // The allocation with the most padding its alignment can take, so what is left after it is never less than
  // `keepFree`.
  const size_t room = arena.capacity() - arena.used();
  if (bytes > SIZE_MAX - (align - 1)) return false;
  const size_t taken = bytes + align - 1;
  return room >= taken && room - taken >= keepFree;
}

bool TextBlock::allocArena(const size_t size, BuildArena* scratch, ArenaRoom* room) {
  // A line's word fonts (4-byte fields) come first, then the two 16-bit arrays: the base
  // needs 4-byte alignment.
  constexpr size_t kAlign = 4;
  // The page's objects have taken room that these bytes would now take from what keepFree holds for: the heap, and the
  // room is given back (ArenaRoom).
  const bool giveBack = scratch != nullptr && room != nullptr && room->displaced > 0 &&
                        !roomKeepsFree(*scratch, size, kAlign, room->keepFree);
  if (scratch != nullptr && !giveBack) {
    arena = static_cast<uint8_t*>(scratch->alloc(size, kAlign));
    if (arena != nullptr) {
      arenaOwned_ = false;
      return true;
    }
    // Region full (a page beyond what it was sized for): fall through to the heap for this
    // line alone. A mixed page is fine -- ownership is per block.
  }
  // The heap, asked nothrow.
  arena = new (std::nothrow) uint8_t[size];
  arenaOwned_ = arena != nullptr;
  if (arenaOwned_) {
    if (giveBack) room->displaced -= std::min(room->displaced, size);
    return true;
  }
  if (giveBack) {
    // The heap refuses bytes sent there to give the walk's room back: the arena, as before 9b, rather than lose the
    // line. Nothing is given back, so the page's later bytes go on giving it.
    arena = static_cast<uint8_t*>(scratch->alloc(size, kAlign));
    if (arena != nullptr) {
      LOG_DBG("TXB", "No heap for %u give-back bytes: in the arena instead", static_cast<unsigned>(size));
      return true;
    }
  }
  // Neither: an invalid block, at which its caller stops (ParsedText::emitLine).
  return false;
}

void* TextBlock::ArenaRoom::placeObject(BuildArena& arena, const size_t bytes, const size_t align) {
  if (!roomKeepsFree(arena, bytes, align, keepFree)) return nullptr;
  const size_t before = arena.used();
  void* const at = arena.alloc(bytes, align);
  if (at != nullptr) displaced += arena.used() - before;  // the object and its padding
  return at;
}

std::unique_ptr<TextBlock> TextBlock::make(const WordRange& range, const std::vector<int16_t>& word_xpos,
                                           const BlockStyle& blockStyle, BuildArena* arena, ArenaRoom* room) {
  // The object is counted in `displaced` before its constructor takes the bytes, which may give that room back.
  void* const at =
      arena != nullptr && room != nullptr ? room->placeObject(*arena, sizeof(TextBlock), alignof(TextBlock)) : nullptr;
  if (at != nullptr) {
    auto* const block = new (at) TextBlock(range, word_xpos, blockStyle, arena, room);
    block->objectInArena_ = true;
    return std::unique_ptr<TextBlock>(block);
  }
  return makeUniqueNoThrow<TextBlock>(range, word_xpos, blockStyle, arena, room);
}

void TextBlock::bindArenaPointers() {
  const uint8_t* base = arena;
  const ArenaOffsets o = arenaOffsets(numWords, sizesPresent, wordFontCount, textBytes);
  textOffArr = reinterpret_cast<const uint16_t*>(base + o.textOff);
  xposArr = reinterpret_cast<const int16_t*>(base + o.xpos);
  stylesArr = base + o.styles;
  sizesArr = sizesPresent ? base + o.sizes : nullptr;
  textArr = reinterpret_cast<const char*>(base + o.text);
}

TextBlock::TextBlock(std::vector<std::string> words, std::vector<int16_t> word_xpos,
                     std::vector<EpdFontFamily::Style> word_styles, const BlockStyle& blockStyle,
                     std::vector<uint8_t> word_sizes, const std::vector<bool>& word_continues)
    // Narrow the parser's full BlockStyle to the render-only slice: the spacing
    // fields have already been consumed into word_xpos / the line's y by layout.
    : renderStyle{blockStyle.fontSizeMultiplier, blockStyle.headingFontId, blockStyle.alignment} {
  // Normalize the all-100% case to no sizes so uniform lines (the common case)
  // keep the zero-cost fast paths in render/serialize/line-height.
  if (std::all_of(word_sizes.begin(), word_sizes.end(), [](const uint8_t s) { return s == 100; })) {
    word_sizes.clear();
  }
  const bool hasSizes = !word_sizes.empty();

  if (words.size() != word_xpos.size() || words.size() != word_styles.size() || words.size() > 10000 ||
      (hasSizes && words.size() != word_sizes.size())) {
    LOG_ERR("TXB", "Construction failed: size mismatch (words=%u, xpos=%u, styles=%u, sizes=%u)",
            static_cast<uint32_t>(words.size()), static_cast<uint32_t>(word_xpos.size()),
            static_cast<uint32_t>(word_styles.size()), static_cast<uint32_t>(word_sizes.size()));
    isValid = false;
    return;
  }

  numWords = static_cast<uint16_t>(words.size());
  sizesPresent = hasSizes;
  if (numWords == 0) {
    return;  // valid empty block, no arena
  }

  // Pass 1: total text size, one NUL per word. A line is at most a physical row
  // of the page, so uint16_t offsets are ample; reject anything larger.
  size_t totalText = 0;
  for (const auto& w : words) totalText += w.size() + 1;
  if (totalText > UINT16_MAX) {
    LOG_ERR("TXB", "Construction failed: text size %u exceeds arena limit", static_cast<uint32_t>(totalText));
    numWords = 0;
    sizesPresent = false;
    isValid = false;
    return;
  }
  textBytes = static_cast<uint16_t>(totalText);

  const size_t size = arenaSize(numWords, sizesPresent, 0, textBytes);
  if (!allocArena(size, nullptr)) {
    LOG_ERR("TXB", "OOM: arena %u bytes", static_cast<uint32_t>(size));
    numWords = 0;
    textBytes = 0;
    sizesPresent = false;
    isValid = false;
    return;
  }

  // Pass 2: fill through mutable pointers derived from the same layout offsets
  // that bindArenaPointers() uses for the const views (bound below for reads).
  uint8_t* base = arena;
  const ArenaOffsets o = arenaOffsets(numWords, sizesPresent, 0, textBytes);
  auto* textOff = reinterpret_cast<uint16_t*>(base);
  auto* xpos = reinterpret_cast<int16_t*>(base + o.xpos);
  uint8_t* styles = base + o.styles;
  char* text = reinterpret_cast<char*>(base + o.text);
  uint16_t off = 0;
  for (uint16_t i = 0; i < numWords; i++) {
    textOff[i] = off;
    xpos[i] = word_xpos[i];
    styles[i] = packStyle(word_styles[i], i < word_continues.size() && word_continues[i]);
    memcpy(text + off, words[i].data(), words[i].size());
    off += static_cast<uint16_t>(words[i].size());
    text[off++] = '\0';
  }
  if (sizesPresent) {
    uint8_t* sizes = base + o.sizes;
    for (uint16_t i = 0; i < numWords; i++) sizes[i] = word_sizes[i];
  }
  bindArenaPointers();
}

TextBlock::TextBlock(const WordRange& range, const std::vector<int16_t>& word_xpos, const BlockStyle& blockStyle,
                     BuildArena* scratch, ArenaRoom* room)
    : renderStyle{blockStyle.fontSizeMultiplier, blockStyle.headingFontId, blockStyle.alignment} {
  const std::string_view* views = range.wordViews;
  if ((range.words == nullptr && views == nullptr) || range.styles == nullptr) {
    LOG_ERR("TXB", "Construction failed: null word range");
    isValid = false;
    return;
  }
  const std::vector<EpdFontFamily::Style>& styleSrc = *range.styles;
  const size_t first = range.first;
  const size_t count = range.count;
  // Word i of the line, whichever the source: the soft-hyphen strip and the arena fill read it through this alone.
  auto wordAt = [&range, views, first](const size_t i) -> std::string_view {
    return views != nullptr ? views[i] : std::string_view((*range.words)[first + i]);
  };

  // Every source array must actually span [first, first + count); xpos is per line so it is
  // indexed from 0 and only needs `count` entries. Views are the line's own: `first` is 0.
  const bool hasSizeSrc = range.sizes != nullptr && !range.sizes->empty();
  // Optional, and only used when it actually spans the range -- a caller that does not track
  // continuation (or hands over a short vector) just produces space-separated words.
  const std::vector<TokenBoundary::Boundary>* boundariesSrc =
      (range.boundaries != nullptr && first + count <= range.boundaries->size()) ? range.boundaries : nullptr;
  const size_t wordSrcSize = views == nullptr ? range.words->size() : first == 0 ? count : 0;
  if (count > 10000 || first + count > wordSrcSize || first + count > styleSrc.size() || word_xpos.size() != count ||
      (hasSizeSrc && first + count > range.sizes->size())) {
    LOG_ERR("TXB", "Construction failed: range out of bounds (first=%u, count=%u, words=%u, xpos=%u)",
            static_cast<uint32_t>(first), static_cast<uint32_t>(count), static_cast<uint32_t>(wordSrcSize),
            static_cast<uint32_t>(word_xpos.size()));
    isValid = false;
    return;
  }

  // The boxes over the line's words: each must name words of the line, and the region must fit its u16 size.
  const std::vector<Annotation>* annotationSrc =
      (range.annotations != nullptr && !range.annotations->empty()) ? range.annotations : nullptr;
  size_t annotationBytes = 0;
  if (annotationSrc != nullptr) {
    annotationBytes = kAnnotationHeaderBytes;
    bool annotationsOk = annotationSrc->size() <= UINT16_MAX;
    for (const Annotation& a : *annotationSrc) {
      if (a.wordCount == 0 || static_cast<size_t>(a.firstWord) + a.wordCount > count ||
          a.text.size() > kMaxAnnotationText || !knownKind(static_cast<uint8_t>(a.kind))) {
        annotationsOk = false;
        break;
      }
      annotationBytes += kAnnotationRecordBytes + (a.kind == AnnotationKind::Ruby ? a.text.size() : 0);
    }
    if (!annotationsOk || annotationBytes > UINT16_MAX) {
      LOG_ERR("TXB", "Construction failed: bad annotations (count=%u, words=%u)",
              static_cast<uint32_t>(annotationSrc->size()), static_cast<uint32_t>(count));
      isValid = false;
      return;
    }
  }

  // The bidi region (see the arena layout): the glyph forms, the display forms that differ from their words' text, and
  // an order that reorders. An order must number the line's words once each, in a byte.
  const uint8_t* orderSrc = range.logicalOrder;
  if (orderSrc != nullptr && (count > kMaxOrderedWords || !isPermutation(orderSrc, count))) {
    LOG_ERR("TXB", "Construction failed: bad logical order for %u words", static_cast<uint32_t>(count));
    isValid = false;
    return;
  }
  const bool keepOrder = orderSrc != nullptr && !isIdentity(orderSrc, count);
  // A word's one form: its run when it has glyphs, else a display form that differs from its text. A display form led
  // by 0xFF (not UTF-8) is not kept: a load would read it as a glyph form.
  auto glyphAt = [&range](const size_t i) -> const GlyphRun* {
    return range.glyphForms != nullptr && range.glyphForms[i].count != 0 ? &range.glyphForms[i] : nullptr;
  };
  auto keepsDisplayForm = [&range, &wordAt, &glyphAt](const size_t i) {
    if (range.displayForms == nullptr || glyphAt(i) != nullptr) return false;
    const std::string_view form = range.displayForms[i];
    return formDiffers(wordAt(i), form) && static_cast<uint8_t>(form[0]) != kGlyphFormLead;
  };
  size_t formBytes = 0;   // the display forms, each with its NUL
  size_t glyphBytes = 0;  // the glyph forms, each with its lead, count and 0x00
  for (size_t i = 0; (range.displayForms != nullptr || range.glyphForms != nullptr) && i < count; i++) {
    if (const GlyphRun* run = glyphAt(i)) {
      // Written as given, so it must be exactly its records: a load refuses anything else.
      if (run->records == nullptr || glyphRecordBytes(run->records, run->count, run->bytes) != run->bytes) {
        LOG_ERR("TXB", "Construction failed: glyph form of word %u is not %u whole records", static_cast<uint32_t>(i),
                static_cast<uint32_t>(run->count));
        isValid = false;
        return;
      }
      glyphBytes += kGlyphFormHeaderBytes + run->bytes + 1;
    } else if (keepsDisplayForm(i)) {
      formBytes += range.displayForms[i].size() + 1;
    }
  }
  const size_t textsBytes = formBytes + glyphBytes;
  const size_t bidiBytes = (textsBytes == 0 && !keepOrder)
                               ? 0
                               : 1 + (textsBytes != 0 ? 2 * count + textsBytes : 0) + (keepOrder ? count : 0);
  if (bidiBytes > UINT16_MAX) {
    LOG_ERR("TXB", "Construction failed: bidi region %u bytes exceeds the limit", static_cast<uint32_t>(bidiBytes));
    isValid = false;
    return;
  }

  // Normalize the all-100% case to no sizes, matching the vector constructor so both paths
  // produce byte-identical arenas (and therefore identical section-cache bytes).
  bool anyNon100 = false;
  if (hasSizeSrc) {
    const std::vector<WordSize>& sizeSrc = *range.sizes;
    for (size_t i = 0; i < count && !anyNon100; i++) anyNon100 = sizeSrc[first + i].pct != 100;
  }
  sizesPresent = anyNon100;

  numWords = static_cast<uint16_t>(count);
  if (numWords == 0) {
    return;  // valid empty block, no arena
  }

  // The line's word fonts: the fonts of the range's table its words use, in the order they first
  // appear; a line whose words are all in the block's font has none, and its arena is as before.
  uint8_t lineSlot[kMaxWordFonts] = {};  // the range's slot -> the line's, 1-based; 0: the block's font
  uint8_t tableSlot[kMaxWordFonts];      // the line's slot -> the range's
  const bool hasFonts = hasSizeSrc && range.fontTable != nullptr;
  for (size_t i = 0; hasFonts && i < count; i++) {
    const uint8_t slot = (*range.sizes)[first + i].fontSlot % kMaxWordFonts;
    if (range.fontTable[slot].fontId == 0 || lineSlot[slot] != 0) continue;
    tableSlot[wordFontCount] = slot;
    lineSlot[slot] = ++wordFontCount;
  }

  // Pass 1: total text size, one NUL per word, soft hyphens excluded — they are stripped
  // during the copy below, so reserving their bytes would leave a gap between words.
  size_t totalText = 0;
  for (size_t i = 0; i < count; i++) {
    forEachKeptRun(wordAt(i), [&totalText](const std::string_view run) { totalText += run.size(); });
    totalText += 1;
  }
  if (totalText > UINT16_MAX) {
    LOG_ERR("TXB", "Construction failed: text size %u exceeds arena limit", static_cast<uint32_t>(totalText));
    numWords = 0;
    sizesPresent = false;
    wordFontCount = 0;
    isValid = false;
    return;
  }
  textBytes = static_cast<uint16_t>(totalText);

  const size_t size = arenaSize(numWords, sizesPresent, wordFontCount, textBytes,
                                static_cast<uint16_t>(annotationBytes), static_cast<uint16_t>(bidiBytes));
  if (!allocArena(size, scratch, room)) {
    LOG_ERR("TXB", "OOM: arena %u bytes", static_cast<uint32_t>(size));
    refusedForHeap_ = true;
    numWords = 0;
    textBytes = 0;
    sizesPresent = false;
    wordFontCount = 0;
    isValid = false;
    return;
  }

  // Pass 2: fill straight from the caller's arrays — no intermediate per-line vectors.
  uint8_t* base = arena;
  const ArenaOffsets o = arenaOffsets(numWords, sizesPresent, wordFontCount, textBytes);
  auto* textOff = reinterpret_cast<uint16_t*>(base + o.textOff);
  auto* xpos = reinterpret_cast<int16_t*>(base + o.xpos);
  uint8_t* styles = base + o.styles;
  char* text = reinterpret_cast<char*>(base + o.text);
  uint16_t off = 0;
  for (uint16_t i = 0; i < numWords; i++) {
    textOff[i] = off;
    xpos[i] = word_xpos[i];
    styles[i] = packStyle(styleSrc[first + i], boundariesSrc != nullptr && (*boundariesSrc)[first + i].continues);
    // Copy the word one soft-hyphen-free run at a time.
    forEachKeptRun(wordAt(i), [text, &off](const std::string_view run) {
      if (run.empty()) return;  // an empty view may have no data at all
      memcpy(text + off, run.data(), run.size());
      off += static_cast<uint16_t>(run.size());
    });
    text[off++] = '\0';
  }
  if (sizesPresent) {
    uint8_t* sizes = base + o.sizes;
    const std::vector<WordSize>& sizeSrc = *range.sizes;
    for (uint16_t i = 0; i < numWords; i++) sizes[i] = sizeSrc[first + i].pct;
  }
  if (wordFontCount != 0) {
    auto* fonts = reinterpret_cast<WordFont*>(base);
    for (uint8_t f = 0; f < wordFontCount; f++) fonts[f] = range.fontTable[tableSlot[f]];
    uint8_t* slots = base + o.fontSlots;
    for (uint16_t i = 0; i < numWords; i++) slots[i] = lineSlot[(*range.sizes)[first + i].fontSlot % kMaxWordFonts];
  }
  if (annotationSrc != nullptr) {
    uint8_t* region = base + o.annotations;
    const uint16_t n = static_cast<uint16_t>(annotationSrc->size());
    memcpy(region, &n, sizeof(n));
    uint8_t* record = region + kAnnotationHeaderBytes;
    uint8_t* texts = record + n * kAnnotationRecordBytes;
    for (const Annotation& a : *annotationSrc) {
      const int16_t ax = a.x;
      memcpy(record, &a.firstWord, 2);
      memcpy(record + 2, &a.wordCount, 2);
      memcpy(record + 4, &ax, 2);
      memcpy(record + 6, &a.width, 2);
      record[8] = static_cast<uint8_t>(a.kind);
      if (a.kind == AnnotationKind::Ruby) {
        record[9] = static_cast<uint8_t>(a.text.size());
        memcpy(texts, a.text.data(), a.text.size());
        texts += a.text.size();
      } else {
        record[9] = a.mark;
      }
      record += kAnnotationRecordBytes;
    }
    annotationBytes_ = static_cast<uint16_t>(annotationBytes);
    annotationBand_ = anyBandRecord(base + o.annotations + kAnnotationHeaderBytes, n);
  }
  if (bidiBytes != 0) {
    uint8_t* region = base + o.annotations + annotationBytes;
    region[0] = static_cast<uint8_t>((formBytes != 0 ? kBidiDisplayForms : 0) | (keepOrder ? kBidiLogicalOrder : 0) |
                                     (glyphBytes != 0 ? kBidiGlyphForms : 0));
    uint8_t* next = region + 1;
    if (textsBytes != 0) {
      // The same tests as the sizing pass above, so the forms written are the bytes reserved.
      uint8_t* forms = region + 1 + 2 * count;
      uint16_t at = 0;
      for (size_t i = 0; i < count; i++) {
        uint16_t offset = kNoDisplayForm;
        if (const GlyphRun* run = glyphAt(i)) {
          offset = at;
          forms[at++] = kGlyphFormLead;
          forms[at++] = static_cast<uint8_t>(run->count & 0xFF);
          forms[at++] = static_cast<uint8_t>(run->count >> 8);
          memcpy(forms + at, run->records, run->bytes);
          at += run->bytes;
          forms[at++] = 0x00;
        } else if (keepsDisplayForm(i)) {
          const std::string_view form = range.displayForms[i];
          offset = at;
          memcpy(forms + at, form.data(), form.size());
          at += static_cast<uint16_t>(form.size());
          forms[at++] = '\0';
        }
        memcpy(region + 1 + 2 * i, &offset, sizeof(offset));
      }
      next = forms + at;
    }
    if (keepOrder) memcpy(next, orderSrc, count);
    bidiBytes_ = static_cast<uint16_t>(bidiBytes);
  }
  bindArenaPointers();
}

uint8_t TextBlock::maxSizePct() const {
  if (!sizesPresent) {
    return 100;
  }
  uint8_t m = 0;
  for (uint16_t i = 0; i < numWords; i++) m = std::max(m, sizesArr[i]);
  return m;
}

uint8_t TextBlock::maxSizePctOf(const WordRange& range) {
  if (range.count == 0 || range.sizes == nullptr || range.sizes->size() < range.first + range.count) return 100;
  uint8_t m = 0;
  for (size_t i = 0; i < range.count; i++) m = std::max(m, (*range.sizes)[range.first + i].pct);
  return m;
}

uint16_t TextBlock::annotationCount() const {
  if (annotationBytes_ == 0) return 0;
  uint16_t count = 0;
  memcpy(&count, annotationRegion(), sizeof(count));
  return count;
}

TextBlock::Annotation TextBlock::annotation(const uint16_t i) const {
  Annotation a;
  const uint16_t count = annotationCount();
  if (i >= count) return a;
  const uint8_t* record = annotationRegion() + kAnnotationHeaderBytes;
  const uint8_t* text = record + count * kAnnotationRecordBytes;
  for (uint16_t j = 0; j < i; j++, record += kAnnotationRecordBytes) {
    if (record[8] == static_cast<uint8_t>(AnnotationKind::Ruby)) text += record[9];
  }
  memcpy(&a.firstWord, record, 2);
  memcpy(&a.wordCount, record + 2, 2);
  memcpy(&a.x, record + 4, 2);
  memcpy(&a.width, record + 6, 2);
  a.kind = static_cast<AnnotationKind>(record[8]);
  if (a.kind == AnnotationKind::Ruby) {
    a.text = std::string_view(reinterpret_cast<const char*>(text), record[9]);
  } else {
    a.mark = record[9];
  }
  return a;
}

bool TextBlock::isCombined(const uint16_t wordIdx) const {
  if (annotationBytes_ == 0) return false;
  const uint8_t* records = annotationRegion() + kAnnotationHeaderBytes;
  const uint16_t count = annotationCount();
  uint16_t from = 0;
  for (uint16_t word = nextCombinedWord(records, count, from); word != UINT16_MAX;
       word = nextCombinedWord(records, count, from)) {
    if (word == wordIdx) return true;
  }
  return false;
}

bool TextBlock::annotationsValid() const {
  if (annotationBytes_ < kAnnotationHeaderBytes + kAnnotationRecordBytes) return false;
  const uint16_t count = annotationCount();
  const size_t recordsEnd = kAnnotationHeaderBytes + static_cast<size_t>(count) * kAnnotationRecordBytes;
  if (count == 0 || recordsEnd > annotationBytes_) return false;
  const uint8_t* record = annotationRegion() + kAnnotationHeaderBytes;
  size_t textBytesSum = 0;
  for (uint16_t j = 0; j < count; j++, record += kAnnotationRecordBytes) {
    uint16_t firstWord = 0;
    uint16_t wordCountOf = 0;
    memcpy(&firstWord, record, 2);
    memcpy(&wordCountOf, record + 2, 2);
    if (wordCountOf == 0 || static_cast<size_t>(firstWord) + wordCountOf > numWords || !knownKind(record[8])) {
      return false;
    }
    if (record[8] == static_cast<uint8_t>(AnnotationKind::Ruby)) textBytesSum += record[9];
  }
  return recordsEnd + textBytesSum == annotationBytes_;
}

const uint8_t* TextBlock::formAt(const uint16_t i) const {
  if (bidiBytes_ == 0) return nullptr;
  const uint8_t* region = bidiRegion();
  if ((region[0] & (kBidiDisplayForms | kBidiGlyphForms)) == 0) return nullptr;
  uint16_t offset = 0;
  memcpy(&offset, region + 1 + 2 * static_cast<size_t>(i), sizeof(offset));
  if (offset == kNoDisplayForm) return nullptr;
  return region + 1 + 2 * static_cast<size_t>(numWords) + offset;
}

const char* TextBlock::displayForm(const uint16_t i) const {
  if (bidiBytes_ == 0 || (bidiRegion()[0] & kBidiDisplayForms) == 0) return nullptr;
  const uint8_t* form = formAt(i);
  return form != nullptr && *form != kGlyphFormLead ? reinterpret_cast<const char*>(form) : nullptr;
}

// A vertical line has no glyph forms: a load refuses them, and none is drawn on a line set vertical after it is built.
bool TextBlock::hasGlyphForm(const uint16_t i) const {
  if (bidiBytes_ == 0 || vertical_ || (bidiRegion()[0] & kBidiGlyphForms) == 0) return false;
  const uint8_t* form = formAt(i);
  return form != nullptr && *form == kGlyphFormLead;
}

GlyphRun TextBlock::glyphForm(const uint16_t i) const {
  GlyphRun run;
  if (!hasGlyphForm(i)) return run;
  const uint8_t* form = formAt(i);
  const uint16_t count = static_cast<uint16_t>(form[1] | (form[2] << 8));
  const uint8_t* records = form + kGlyphFormHeaderBytes;
  // The records' length is not stored: walked from the count, inside the texts (the order, when kept, follows them).
  const uint8_t* textsEnd = bidiRegion() + bidiBytes_ - (hasLogicalOrder() ? numWords : 0);
  const size_t bytes = glyphRecordBytes(records, count, static_cast<size_t>(textsEnd - records));
  if (bytes == kCutRecords) return run;  // not reached: the form was checked when the line was built or read
  run.records = records;
  run.count = count;
  run.bytes = static_cast<uint16_t>(bytes);
  return run;
}

uint8_t TextBlock::logicalPosition(const uint16_t i) const {
  if (!hasLogicalOrder()) return static_cast<uint8_t>(i);
  return bidiRegion()[bidiBytes_ - numWords + i];  // the order is the region's last part
}

void TextBlock::readingOrder(uint16_t* const order) const {
  for (uint16_t k = 0; k < numWords; ++k) order[k] = k;
  if (!hasLogicalOrder()) return;
  // A valid block's order is a permutation of [0, numWords) on at most kMaxOrderedWords words (bidiValid).
  for (uint16_t i = 0; i < numWords; ++i) {
    const uint8_t at = logicalPosition(i);
    if (at < numWords) order[at] = i;
  }
}

namespace {
// The code point that ends text[0..len); 0 for an empty text.
uint32_t lastCodepointOf(const char* text, size_t len) {
  if (len == 0) return 0;
  do --len;
  while (len > 0 && (static_cast<unsigned char>(text[len]) & 0xC0) == 0x80);
  const auto* p = reinterpret_cast<const unsigned char*>(text + len);
  return utf8NextCodepoint(&p);
}
}  // namespace

void TextBlock::appendReadingText(std::string& out) const {
  // Only a line with a logical order needs the index, and it has at most kMaxOrderedWords words (bidiValid).
  uint16_t order[kMaxOrderedWords];
  const bool ordered = hasLogicalOrder() && numWords <= kMaxOrderedWords;
  if (ordered) readingOrder(order);
  const auto wordAt = [&](const uint16_t k) { return ordered ? order[k] : k; };
  // Two words read one after the other are one token's halves when they are stored side by side and the right one
  // continues the left (in a right-to-left run the earlier half is the right one).
  const auto glued = [&](const uint16_t a, const uint16_t b) {
    if (a + 1 == b) return wordContinues(b);
    if (b + 1 == a) return wordContinues(a);
    return false;
  };
  for (uint16_t k = 0; k < numWords; ++k) {
    const uint16_t i = wordAt(k);
    const char* text = wordText(i);
    if (!out.empty()) {
      // Against the word read before it, on this line or, for the line's first word, the text already there.
      const uint32_t before = lastCodepointOf(out.data(), out.size());
      const auto* p = reinterpret_cast<const unsigned char*>(text);
      const uint32_t after = utf8NextCodepoint(&p);
      const bool unspaced = (k > 0 && glued(wordAt(k - 1), i)) || utf8IsUnspacedCjk(before) || utf8IsUnspacedCjk(after);
      if (!unspaced && out.back() != ' ') out.push_back(' ');
    }
    out.append(text, wordTextLen(i));
  }
}

bool TextBlock::bidiValid() const {
  if (bidiBytes_ == 0 || numWords == 0) return false;
  const uint8_t* region = bidiRegion();
  const uint8_t parts = region[0];
  if (parts == 0 || (parts & ~(kBidiDisplayForms | kBidiLogicalOrder | kBidiGlyphForms)) != 0) return false;
  const bool hasDisplayForms = (parts & kBidiDisplayForms) != 0;
  const bool hasGlyphForms = (parts & kBidiGlyphForms) != 0;
  const bool hasForms = hasDisplayForms || hasGlyphForms;  // they share the offsets
  const bool hasOrder = (parts & kBidiLogicalOrder) != 0;
  if (hasGlyphForms && vertical_) return false;  // no build sets a shaped run down a column
  const size_t wc = numWords;
  const size_t fixed = 1 + (hasForms ? 2 * wc : 0) + (hasOrder ? wc : 0);
  if (fixed > bidiBytes_) return false;
  const size_t textsSize = bidiBytes_ - fixed;  // the forms
  if (hasForms) {
    // The texts end with a NUL, so every display form inside them is NUL-terminated inside them.
    const uint8_t* texts = region + 1 + 2 * wc;
    if (textsSize == 0 || texts[textsSize - 1] != '\0') return false;
    bool anyDisplayForm = false;
    bool anyGlyphForm = false;
    for (size_t i = 0; i < wc; i++) {
      uint16_t offset = 0;
      memcpy(&offset, region + 1 + 2 * i, sizeof(offset));
      if (offset == kNoDisplayForm) continue;
      if (offset >= textsSize) return false;
      const uint8_t* form = texts + offset;
      if (*form != kGlyphFormLead) {
        if (!hasDisplayForms) return false;
        anyDisplayForm = true;
        continue;
      }
      // A glyph form: at least one glyph, exactly that many whole records, then its 0x00, all inside the texts.
      const size_t room = textsSize - offset;
      if (!hasGlyphForms || room < kGlyphFormHeaderBytes) return false;
      const auto glyphs = static_cast<uint16_t>(form[1] | (form[2] << 8));
      const size_t recordsRoom = room - kGlyphFormHeaderBytes;
      const size_t recordBytes = glyphRecordBytes(form + kGlyphFormHeaderBytes, glyphs, recordsRoom);
      if (glyphs == 0 || recordBytes == kCutRecords || recordBytes >= recordsRoom ||
          form[kGlyphFormHeaderBytes + recordBytes] != 0x00) {
        return false;
      }
      anyGlyphForm = true;
    }
    if (anyDisplayForm != hasDisplayForms || anyGlyphForm != hasGlyphForms) return false;
  } else if (textsSize != 0) {
    return false;
  }
  return !hasOrder || (wc <= kMaxOrderedWords && isPermutation(region + bidiBytes_ - wc, wc));
}

int TextBlock::annotationBandFor(const GfxRenderer& renderer, const int effFontId, const TextScale blockScale,
                                 const uint8_t maxSizePct) {
  const int ascender = (maxSizePct == 100 && blockScale.isOne())
                           ? renderer.getFontAscenderSize(effFontId)
                           : renderer.getFontAscenderSizeScaled(effFontId, blockScale * TextScale::percent(maxSizePct));
  return (ascender + 1) / 2;  // the ruby's own ascender is round(ascender * 0.5)
}

int TextBlock::lineAscenderFor(const GfxRenderer& renderer, const int effFontId, const TextScale blockScale,
                               const uint8_t maxSizePct) {
  return (maxSizePct == 100 && blockScale.isOne())
             ? renderer.getFontAscenderSize(effFontId)
             : renderer.getFontAscenderSizeScaled(effFontId, blockScale * TextScale::percent(maxSizePct));
}

int TextBlock::annotationBand(const GfxRenderer& renderer, const int fontId) const {
  if (!annotationBand_) return 0;
  const int effFontId = renderStyle.headingFontId != 0 ? renderStyle.headingFontId : fontId;
  return annotationBandFor(renderer, effFontId, renderStyle.fontSizeMultiplier, maxSizePct());
}

int TextBlock::textHeight(const GfxRenderer& renderer, const int fontId) const {
  if (!isValid) return 0;
  const int effFontId = renderStyle.headingFontId != 0 ? renderStyle.headingFontId : fontId;
  const TextScale scale = renderStyle.fontSizeMultiplier * TextScale::percent(maxSizePct());
  return annotationBand(renderer, fontId) +
         (scale.isOne() ? renderer.getLineHeight(effFontId) : renderer.getLineHeightScaled(effFontId, scale));
}

// A vertical line is never unscaled: the ink-only fast path has not been exercised across a mid-line frame switch,
// and a wrong fast-path page costs more than a missed pre-render.
bool TextBlock::drawsUnscaled() const {
  if (!isValid) return true;  // draws nothing
  if (!renderStyle.fontSizeMultiplier.isOne() || renderStyle.headingFontId != 0 || sizesPresent || hasAnnotations() ||
      vertical_) {
    return false;
  }
  constexpr uint8_t scaledStyles = EpdFontFamily::SUP | EpdFontFamily::SUB | EpdFontFamily::SMALL_CAPS;
  for (uint16_t i = 0; i < numWords; i++) {
    if (wordStyle(i) & scaledStyles) return false;
  }
  return true;
}

int TextBlock::horizontalWidth(const GfxRenderer& renderer, const int font, const char* text,
                               const EpdFontFamily::Style style, const TextScale scale, const int8_t letterSpacing) {
  if (letterSpacing != 0) {
    const int advance = renderer.getTextAdvanceX(font, text, style, renderer.letterSpacingFP(font, letterSpacing));
    return scale.isOne() ? advance : scale.apply(advance);
  }
  return scale.isOne() ? renderer.getTextWidth(font, text, style)
                       : renderer.getTextWidthScaled(font, text, style, scale);
}

// Mirrors the per-word geometry in render() below. Kept adjacent to it on
// purpose: the two must move together.
TextBlock::WordBox TextBlock::wordBox(const GfxRenderer& renderer, const uint16_t i, const int fontId, const int x,
                                      const int y) const {
  WordBox box;
  if (!isValid || i >= numWords) return box;

  const int effFontId = renderStyle.headingFontId != 0 ? renderStyle.headingFontId : fontId;
  const TextScale blockScale = renderStyle.fontSizeMultiplier;
  const int blockAscender = blockScale.isOne() ? renderer.getFontAscenderSize(effFontId)
                                               : renderer.getFontAscenderSizeScaled(effFontId, blockScale);
  int lineAscender = blockAscender;
  if (sizesPresent) {
    lineAscender = renderer.getFontAscenderSizeScaled(effFontId, blockScale * TextScale::percent(maxSizePct()));
  }
  const int baseY = y + annotationBand(renderer, fontId);  // the ruby's band is above the base

  const char* word = wordDrawText(i);
  const EpdFontFamily::Style style = wordStyle(i);
  const int font = wordFontId(i, effFontId);
  const TextScale scale = wordScale(i);
  const int ascender =
      (font == effFontId && scale == blockScale) ? blockAscender : renderer.getFontAscenderSizeScaled(font, scale);

  int wordY = baseY + (lineAscender - ascender);
  if ((style & EpdFontFamily::SUP) != 0) {
    wordY -= blockAscender * 2 / 5;
  } else if ((style & EpdFontFamily::SUB) != 0) {
    wordY += blockAscender / 4;
  }

  box.fontId = font;
  box.style = style;
  box.scale = scale;
  box.letterSpacing = renderStyle.letterSpacing;
  box.x = static_cast<int16_t>(xposArr[i] + x);
  box.y = static_cast<int16_t>(wordY);
  // Scaled measurement, not getTextAdvanceX: a book with publisher font sizes
  // gives words a per-word scale, and an unscaled width drifts wider or
  // narrower than the glyphs actually drawn.
  // A combined word is one em down the column, however many characters it holds. A shaped word is its run's pen.
  const GlyphRun glyphs = glyphForm(i);
  box.width =
      static_cast<int16_t>(glyphs.count != 0            ? renderer.glyphRunWidth(font, glyphs, scale)
                           : vertical_ && isCombined(i) ? columnEm(renderer, font, style, scale)
                           : vertical_ ? verticalTextAdvance(renderer, font, word, style, scale, columnMarks_)
                                       : horizontalWidth(renderer, font, word, style, scale, box.letterSpacing));
  box.height =
      static_cast<int16_t>(scale.isOne() ? renderer.getLineHeight(font) : renderer.getLineHeightScaled(font, scale));
  return box;
}

void TextBlock::render(const GfxRenderer& renderer, const int fontId, const int x, const int y) const {
  if (!isValid) {
    LOG_ERR("TXB", "Render skipped: invalid block");
    return;
  }

  const bool scanning = renderer.isFontCacheScanning();
  // Heading blocks may render with a taller real font (headingFontId) instead of scaling the
  // body font. In that case fontSizeMultiplier is a small residual (usually 1.0). Resolve the
  // effective (fontId, scale) pair once and use it for every measure/draw below.
  const int effFontId = renderStyle.headingFontId != 0 ? renderStyle.headingFontId : fontId;
  const TextScale blockScale = renderStyle.fontSizeMultiplier;
  const int blockAscender = lineAscenderFor(renderer, effFontId, blockScale, 100);
  // Mixed-size lines are baseline-aligned: every word's baseline sits at y + lineAscender,
  // where lineAscender is the tallest word's ascender. Uniform lines (no sizes) keep
  // lineAscender == blockAscender, i.e. the historical single-scale layout.
  const int lineAscender =
      sizesPresent ? lineAscenderFor(renderer, effFontId, blockScale, maxSizePct()) : blockAscender;
  // The base sits below the band the line's ruby is drawn in.
  const int baseY = y + annotationBand(renderer, fontId);
  // Guide dots (see setGuideDots): one dot centered in each inter-word gap.
  // Sized and vertically anchored off the block's base metrics, not per-word
  // scales, so the dot row stays level across inline size changes.
  const bool guideDots = guideDotsEnabled && !scanning;
  const int dotSize = std::max(2, blockAscender / 8);
  int prevWordEndX = 0;  // right edge of the previous word; valid once i > 0
  // Cache per-word ascender calculations (typically 2-3 unique scales per block).
  // Avoids the per-word function call overhead on ESP32-C3 for typical books where
  // per-word font sizing is rare or uniform. A word in a font of its own (WordFont)
  // has its font's ascender.
  struct CachedAscender {
    int fontId;
    TextScale scale;
    int ascender;
  };
  // A vertical line runs every draw down its column at the position the horizontal code computes (VerticalDraw.h).
  // A shaped word (`glyphs`, its glyph form) is drawn as its run, at the position and scale its text would take.
  const bool vertical = vertical_;
  const ColumnMarks marks = columnMarks_;
  // The line's words take its Character Spacing; its ruby and its emphasis marks are set as the font has them.
  const int8_t letterSpacing = renderStyle.letterSpacing;
  auto drawRun = [&renderer, vertical, marks](const int font, const int px, const int py, const char* text,
                                              const EpdFontFamily::Style style, const TextScale scale,
                                              const bool combined = false, const GlyphRun* glyphs = nullptr,
                                              const int8_t spacing = 0) {
    if (glyphs != nullptr) {
      renderer.drawGlyphRun(font, px, py, *glyphs, true, style, scale);
    } else if (vertical && combined) {
      drawCombinedVertical(renderer, font, px, py, text, style, scale);
    } else if (vertical) {
      drawTextVertical(renderer, font, px, py, text, style, scale, marks);
    } else if (scale.isOne()) {
      renderer.drawFormedText(font, px, py, text, true, style, renderer.letterSpacingFP(font, spacing));
    } else {
      renderer.drawFormedTextScaled(font, px, py, text, true, style, scale, renderer.letterSpacingFP(font, spacing));
    }
  };
  // How far a piece of text, or a shaped word's run, runs along the line at `scale`.
  auto runWidth = [&renderer, vertical, marks](const int font, const char* text, const EpdFontFamily::Style style,
                                               const TextScale scale, const bool combined = false,
                                               const GlyphRun* glyphs = nullptr, const int8_t spacing = 0) {
    if (glyphs != nullptr) return renderer.glyphRunWidth(font, *glyphs, scale);
    if (vertical && combined) return columnEm(renderer, font, style, scale);
    if (vertical) return verticalTextAdvance(renderer, font, text, style, scale, marks);
    return horizontalWidth(renderer, font, text, style, scale, spacing);
  };
  // Whether any word is shaped: a line without glyph forms (every Latin, CJK and Hebrew line) looks none up.
  const bool glyphLine = bidiBytes_ != 0 && (bidiRegion()[0] & kBidiGlyphForms) != 0;
  // Where the line's baseline-relative marks sit across the column: the over edge, the word's axis, the block's axis.
  const int baseline = baseY + lineAscender;
  const int blockEm = vertical ? columnEm(renderer, effFontId, EpdFontFamily::REGULAR, blockScale) : 0;
  std::vector<CachedAscender> ascenderCache;
  auto getOrCacheAscender = [&](const int font, const TextScale s) -> int {
    if (font == effFontId && s == blockScale) return blockAscender;
    for (const CachedAscender& cached : ascenderCache) {
      if (cached.fontId == font && cached.scale == s) return cached.ascender;
    }
    const int ascender = renderer.getFontAscenderSizeScaled(font, s);
    ascenderCache.push_back({font, s, ascender});
    return ascender;
  };
  // The Combine records are in word order: one walk finds each combined word as the loop reaches it.
  const uint8_t* const records = annotationBytes_ != 0 ? annotationRegion() + kAnnotationHeaderBytes : nullptr;
  const uint16_t recordCount = annotationCount();
  uint16_t recordCursor = 0;
  uint16_t nextCombined = UINT16_MAX;
  if (vertical && records != nullptr) nextCombined = nextCombinedWord(records, recordCount, recordCursor);
  for (uint16_t i = 0; i < numWords; i++) {
    while (nextCombined < i) nextCombined = nextCombinedWord(records, recordCount, recordCursor);
    const bool combined = nextCombined == i;
    const char* word = wordDrawText(i);
    const int wordX = xposArr[i] + x;
    const EpdFontFamily::Style currentStyle = wordStyle(i);
    const int font = wordFontId(i, effFontId);
    const TextScale scale = wordScale(i);
    const int ascender = getOrCacheAscender(font, scale);
    // Baseline alignment: shift smaller words down so all baselines meet at y + lineAscender. A word in
    // another family meets it too: the line keeps its block font's baseline, whatever the word's ascender.
    int wordY = baseY + (lineAscender - ascender);
    // SUP/SUB shift the baseline only — the glyph shrink comes from the word's own size
    // percentage (parser default 50%, or the publisher's CSS). Offsets are anchored to the
    // BLOCK's full-size ascender, not the shrunken word's, so the raised/lowered positions
    // match the surrounding full-size text:
    //   SUP: raise by 40% of the block ascender — sits clearly above the cap-height
    //   SUB: lower by 25% of the block ascender — descends below baseline without clashing
    if ((currentStyle & EpdFontFamily::SUP) != 0) {
      wordY -= blockAscender * 2 / 5;
    } else if ((currentStyle & EpdFontFamily::SUB) != 0) {
      wordY += blockAscender / 4;
    }
    const GlyphRun glyphs = glyphLine ? glyphForm(i) : GlyphRun{};
    const GlyphRun* const run = glyphs.count != 0 ? &glyphs : nullptr;
    drawRun(font, wordX, wordY, word, currentStyle, scale, combined, run, letterSpacing);

    const bool hasDecoration =
        !scanning && (currentStyle & (EpdFontFamily::UNDERLINE | EpdFontFamily::STRIKETHROUGH)) != 0;
    int lineWidth = 0;
    if (guideDots || hasDecoration) {
      lineWidth = runWidth(font, word, currentStyle, scale, combined, run, letterSpacing);
    }

    if (guideDots) {
      if (i > 0) {
        const int gap = wordX - prevWordEndX;
        // Skip cramped gaps (zero-width joins of adjacent styled runs): the dot
        // needs at least a pixel of clearance on each side to read as a dot.
        if (gap >= dotSize + 2) {
          const int dotX = prevWordEndX + (gap - dotSize) / 2;
          // A third of the ascender above the shared baseline -- roughly mid
          // x-height, like a typographic middle dot.
          const int dotY = vertical ? columnAxis(baseline, blockEm) - dotSize / 2
                                    : baseY + lineAscender - blockAscender / 3 - dotSize / 2;
          renderer.fillRect(dotX, dotY, dotSize, dotSize, true);
        }
      }
      prevWordEndX = wordX + lineWidth;
    }

    if (hasDecoration) {
      if ((currentStyle & EpdFontFamily::UNDERLINE) != 0) {
        // Vertical: the side line lies on the over side of the column, off the em box's edge.
        // Horizontal SUP/SUB: follow the shifted glyph baseline (like strikethrough below) so
        // superscript underlines do not float at the main baseline and subscript underlines do not
        // cut across the lowered glyph.
        const bool shifted = (currentStyle & (EpdFontFamily::SUP | EpdFontFamily::SUB)) != 0;
        const int underlineY =
            vertical ? columnOverEdge(baseline, blockEm) - 2 : (shifted ? wordY + ascender + 2 : baseline + 3);
        const int thickness = (!vertical && shifted && scale.raw() < TextScale::percent(75).raw()) ? 1 : 2;
        renderer.drawLine(wordX, underlineY, wordX + lineWidth, underlineY, thickness, true);
      }

      if ((currentStyle & EpdFontFamily::STRIKETHROUGH) != 0) {
        const int strikeY = vertical ? columnAxis(wordY + ascender, columnEm(renderer, font, currentStyle, scale))
                                     : wordY + ascender / 2 + 4;
        renderer.drawLine(wordX, strikeY, wordX + lineWidth, strikeY, 2, true);
      }
    }
  }

  // The ruby: one glyph style (REGULAR) per group, a call per character, half the base's size; the scanning pass draws
  // it too, so the glyph prewarm learns it. Nothing here allocates.
  const uint16_t annotations = annotationCount();
  for (uint16_t k = 0; k < annotations; k++) {
    const Annotation a = annotation(k);
    if (a.kind != AnnotationKind::Ruby || a.text.empty()) continue;
    const int font = wordFontId(a.firstWord, effFontId);
    const TextScale rubyScale = TextScale::ratio(1, 2) * wordScale(a.firstWord);
    const int rubyY = baseY - renderer.getFontAscenderSizeScaled(font, rubyScale);

    // Walk the ruby's characters (at most 4 bytes and a NUL each; the view is not NUL-terminated).
    auto nextChar = [&a](size_t& pos, char (&buf)[5]) -> uint32_t {
      const auto lead = static_cast<unsigned char>(a.text[pos]);
      size_t len = lead < 0x80             ? 1
                   : (lead & 0xE0) == 0xC0 ? 2
                   : (lead & 0xF0) == 0xE0 ? 3
                   : (lead & 0xF8) == 0xF0 ? 4
                                           : 1;
      len = std::min(len, a.text.size() - pos);
      memcpy(buf, a.text.data() + pos, len);
      buf[len] = '\0';
      pos += len;
      const unsigned char* q = reinterpret_cast<const unsigned char*>(buf);
      return utf8NextCodepoint(&q);
    };
    char buf[5];
    int chars = 0;
    int rawTotal = 0;    // the ruby's advance unscaled: rounded once, as layout measures the whole ruby
    bool spread = true;  // 1:2:1 only when every codepoint of the ruby and of its base is unspaced CJK
    for (size_t pos = 0; pos < a.text.size(); chars++) {
      const bool cjk = utf8IsUnspacedCjk(nextChar(pos, buf));
      spread = spread && cjk;
      rawTotal += renderer.getTextAdvanceX(font, buf, EpdFontFamily::REGULAR);
    }
    for (uint16_t w = a.firstWord; spread && w < a.firstWord + a.wordCount; w++) {
      const unsigned char* p = reinterpret_cast<const unsigned char*>(wordDrawText(w));
      while (spread && *p != 0) spread = utf8IsUnspacedCjk(utf8NextCodepoint(&p));
    }
    const int slack = a.width - rubyScale.apply(rawTotal);
    int rawBefore = 0;
    size_t pos = 0;
    for (int c = 0; c < chars; c++) {
      nextChar(pos, buf);
      const int offset = spread ? slack * (2 * c + 1) / (2 * chars) : slack / 2;
      const int advanced = rubyScale.apply(rawBefore);
      drawRun(font, x + a.x + offset + advanced, rubyY, buf, EpdFontFamily::REGULAR, rubyScale);
      rawBefore += renderer.getTextAdvanceX(font, buf, EpdFontFamily::REGULAR);
    }
  }

  // The emphasis marks: each character that takes one (TextEmphasis::takesMark) gets the mark glyph at half its
  // word's size, centred on the character's advance, in the same band as the ruby; the scanning pass draws them too.
  // A face without the glyph gets a filled square instead. A shaped word gets none: its marks would follow its text's
  // advances, not its glyphs'. Nothing here allocates.
  for (uint16_t k = 0; k < annotations; k++) {
    const Annotation a = annotation(k);
    if (a.kind != AnnotationKind::Emphasis) continue;
    const uint32_t markCp = TextEmphasis::markCodepoint(a.mark);
    if (markCp == 0) continue;
    char markText[4];
    markText[0] = static_cast<char>(0xE0 | (markCp >> 12));  // every mark glyph is three bytes (U+0800 and up)
    markText[1] = static_cast<char>(0x80 | ((markCp >> 6) & 0x3F));
    markText[2] = static_cast<char>(0x80 | (markCp & 0x3F));
    markText[3] = '\0';
    for (uint16_t w = a.firstWord; w < a.firstWord + a.wordCount && w < numWords; w++) {
      if (glyphLine && hasGlyphForm(w)) continue;
      const int font = wordFontId(w, effFontId);
      const TextScale wordScl = wordScale(w);
      const TextScale markScale = TextScale::ratio(1, 2) * wordScl;
      const EpdFontFamily::Style style = wordStyle(w);
      const int markAscender = renderer.getFontAscenderSizeScaled(font, markScale);
      const int markY = baseY - markAscender;
      const bool drawGlyph = scanning || renderer.hasGlyph(font, markCp, EpdFontFamily::REGULAR);
      const int markWidth = drawGlyph ? runWidth(font, markText, EpdFontFamily::REGULAR, markScale) : 0;
      const int square = std::max(2, markAscender / 4);
      const int wordX = xposArr[w] + x;
      if (vertical && isCombined(w)) {
        // A combined word is one upright block in one em cell: one mark, centred on the cell, if any code point takes
        // it.
        bool takes = false;
        for (const unsigned char* q = reinterpret_cast<const unsigned char*>(wordText(w)); *q != 0 && !takes;) {
          takes = TextEmphasis::takesMark(utf8NextCodepoint(&q));
        }
        if (takes) {
          const int cell = columnEm(renderer, font, style, wordScl);
          if (drawGlyph) {
            drawRun(font, wordX + (cell - markWidth) / 2, markY, markText, EpdFontFamily::REGULAR, markScale);
          } else {
            renderer.fillRect(wordX + (cell - square) / 2, markY + (markAscender - square) / 2, square, square, true);
          }
        }
        continue;
      }
      const unsigned char* p = reinterpret_cast<const unsigned char*>(wordText(w));
      int rawBefore = 0;  // the word's advance so far, unscaled: rounded once per character like the ruby
      letter_spacing::Walk spacing(renderer.letterSpacingFP(font, letterSpacing));
      int32_t spacedFP = 0;  // and the space between its letters
      while (*p != 0) {
        const unsigned char* start = p;
        const uint32_t cp = utf8NextCodepoint(&p);
        char buf[5];
        const size_t len = std::min<size_t>(static_cast<size_t>(p - start), 4);
        memcpy(buf, start, len);
        buf[len] = '\0';
        const int raw = vertical ? verticalTextAdvance(renderer, font, buf, style, TextScale(), marks)
                                 : renderer.getTextAdvanceX(font, buf, style);
        spacedFP += spacing.before(cp);
        if (TextEmphasis::takesMark(cp)) {
          const int before = rawBefore + (spacedFP != 0 ? renderer.snapSpaceAdvance(font, spacedFP) : 0);
          const int charX = wordX + (wordScl.isOne() ? before : wordScl.apply(before));
          const int advance = wordScl.isOne() ? raw : wordScl.apply(raw);
          if (drawGlyph) {
            drawRun(font, charX + (advance - markWidth) / 2, markY, markText, EpdFontFamily::REGULAR, markScale);
          } else {
            renderer.fillRect(charX + (advance - square) / 2, markY + (markAscender - square) / 2, square, square,
                              true);
          }
        }
        rawBefore += raw;
      }
    }
  }

  // The frames around inline code: from kFrameTop px under the top of the run's tallest word to kFrameBelow px into the
  // next line, above its tallest glyphs. In the black-and-white pass alone, as a PageBox is drawn, and not in the font
  // cache's scan, which is no drawing.
  constexpr int kFrameTop = 3;
  constexpr int kFrameBelow = 2;
  constexpr int kFrameRadius = 4;
  if (annotations == 0 || scanning || renderer.getRenderMode() != GfxRenderer::BW) return;
  for (uint16_t k = 0; k < annotations; k++) {
    const Annotation a = annotation(k);
    if (a.kind != AnnotationKind::Frame) continue;
    uint8_t pct = 0;
    for (uint16_t w = a.firstWord; w < a.firstWord + a.wordCount; w++) pct = std::max(pct, wordSizePct(w));
    const TextScale scale = blockScale * TextScale::percent(pct);
    const int height =
        scale.isOne() ? renderer.getLineHeight(effFontId) : renderer.getLineHeightScaled(effFontId, scale);
    const int top = baseline - lineAscenderFor(renderer, effFontId, blockScale, pct) + kFrameTop;
    renderer.drawRoundedRect(x + a.x, top, a.width, height - kFrameTop + kFrameBelow, 1, kFrameRadius, true);
  }
}

bool TextBlock::serialize(serialization::BufferedFileWriter& out) const {
  if (!isValid) {
    LOG_ERR("TXB", "Serialization failed: invalid block");
    return false;
  }

  // Word data: scalars, then the arena verbatim -- its in-memory layout is
  // exactly the on-disk layout (see TextBlock.h), so one write covers all
  // per-word arrays and the text blob. The flags byte holds the sizes in bit 0
  // bit 1 says the line has annotations (u16 annotationBytes follows textBytes), bit 2 that it is vertical,
  // bit 3 that its marks are Centred, and the word-font count in bits 4-7: a line without word fonts or annotations
  // writes the 0 or 1 it always did. The flags byte is full, so the word count's top bits (a line holds at most 10,000
  // words) carry the rest: bit 15 says the line has a bidi region (u16 bidiBytes follows the annotation size), bit 14
  // that its marks are Mainland.
  out.writePod(static_cast<uint16_t>(numWords | (bidiBytes_ != 0 ? kBidiWordCountBit : 0) |
                                     (columnMarks_ == ColumnMarks::Mainland ? kMainlandMarksWordCountBit : 0)));
  out.writePod(static_cast<uint8_t>((sizesPresent ? 1 : 0) | (annotationBytes_ != 0 ? 2 : 0) | (vertical_ ? 4 : 0) |
                                    (columnMarks_ == ColumnMarks::Centred ? 8 : 0) | wordFontCount << 4));
  out.writePod(textBytes);
  if (annotationBytes_ != 0) out.writePod(annotationBytes_);
  if (bidiBytes_ != 0) out.writePod(bidiBytes_);
  if (numWords > 0) {
    const size_t size = arenaSize(numWords, sizesPresent, wordFontCount, textBytes, annotationBytes_, bidiBytes_);
    if (!out.write(arena, size)) {
      LOG_ERR("TXB", "Serialization failed: arena write (%u bytes)", static_cast<uint32_t>(size));
      return false;
    }
  }

  // Style: only the render slice. The spacing fields (margins, padding, indent
  // and their "defined" flags) used to be written here, but layout consumes them
  // into the word xpos / line y before a TextBlock exists, and nothing ever read
  // them back -- so they were 19 dead bytes per line on disk as well as in RAM.
  // Dropping them is a format change; SECTION_FILE_VERSION is bumped so stale
  // caches are rejected and rebuilt.
  out.writePod(renderStyle.alignment);
  out.writePod(renderStyle.fontSizeMultiplier.raw());
  out.writePod(renderStyle.headingFontId);
  out.writePod(renderStyle.letterSpacing);

  return true;
}

std::unique_ptr<TextBlock> TextBlock::deserialize(serialization::BufferedFileReader& in, BuildArena* scratch) {
  uint16_t wc = 0;
  uint8_t flags = 0;
  uint16_t textBytes = 0;
  uint16_t annotationBytes = 0;
  uint16_t bidiBytes = 0;
  if (!in.read(&wc, sizeof(wc)) || !in.read(&flags, sizeof(flags)) || !in.read(&textBytes, sizeof(textBytes))) {
    LOG_ERR("TXB", "Deserialization failed: incomplete arena header");
    return nullptr;
  }
  if ((flags & 0x02) != 0 && !in.read(&annotationBytes, sizeof(annotationBytes))) {
    LOG_ERR("TXB", "Deserialization failed: incomplete annotation size");
    return nullptr;
  }
  const bool hasBidi = (wc & kBidiWordCountBit) != 0;
  const bool mainlandMarks = (wc & kMainlandMarksWordCountBit) != 0;
  wc &= static_cast<uint16_t>(~(kBidiWordCountBit | kMainlandMarksWordCountBit));
  if (hasBidi && !in.read(&bidiBytes, sizeof(bidiBytes))) {
    LOG_ERR("TXB", "Deserialization failed: incomplete bidi size");
    return nullptr;
  }

  // Sanity checks: cap the arena allocation and reject impossible geometry
  // (every word carries at least its NUL terminator).
  const uint8_t fontCount = flags >> 4;
  if (wc > 10000 || fontCount > kMaxWordFonts || (fontCount != 0 && wc == 0) ||
      (mainlandMarks && (flags & 0x08) != 0)) {
    LOG_ERR("TXB", "Deserialization failed: word count %u or flags 0x%02x out of range", wc, flags);
    return nullptr;
  }
  if ((wc == 0 && textBytes != 0) || (wc > 0 && textBytes < wc)) {
    LOG_ERR("TXB", "Deserialization failed: bad text size %u for %u words", textBytes, wc);
    return nullptr;
  }
  if ((flags & 0x02) != 0 && (wc == 0 || annotationBytes < kAnnotationHeaderBytes + kAnnotationRecordBytes)) {
    LOG_ERR("TXB", "Deserialization failed: bad annotation size %u for %u words", annotationBytes, wc);
    return nullptr;
  }
  if (hasBidi && (wc == 0 || bidiBytes == 0)) {
    LOG_ERR("TXB", "Deserialization failed: bad bidi size %u for %u words", bidiBytes, wc);
    return nullptr;
  }

  std::unique_ptr<TextBlock> block(new (std::nothrow) TextBlock());
  if (!block) {
    LOG_ERR("TXB", "OOM: TextBlock");
    return nullptr;
  }
  block->numWords = wc;
  block->textBytes = textBytes;
  block->sizesPresent = (flags & 1) != 0;
  block->wordFontCount = fontCount;
  block->vertical_ = (flags & 0x04) != 0;
  block->columnMarks_ = (flags & 0x08) != 0 ? ColumnMarks::Centred
                        : mainlandMarks     ? ColumnMarks::Mainland
                                            : ColumnMarks::Standard;

  if (wc > 0) {
    const size_t size = arenaSize(wc, block->sizesPresent, fontCount, textBytes, annotationBytes, bidiBytes);
    if (!block->allocArena(size, scratch)) {
      LOG_ERR("TXB", "OOM: arena %u bytes", static_cast<uint32_t>(size));
      return nullptr;
    }
    if (!in.read(block->arena, size)) {
      LOG_ERR("TXB", "Deserialization failed: arena read (%u bytes)", static_cast<uint32_t>(size));
      return nullptr;
    }
    block->bindArenaPointers();

    // Validate offsets before anything dereferences wordText(): offset 0 first,
    // strictly increasing, in bounds, and every word NUL-terminated (word i ends
    // at the byte before offset i+1; the last word at the last text byte).
    const uint16_t* textOff = block->textOffArr;
    const char* text = block->textArr;
    if (textOff[0] != 0 || text[textBytes - 1] != '\0') {
      LOG_ERR("TXB", "Deserialization failed: corrupt text layout");
      return nullptr;
    }
    for (uint16_t i = 1; i < wc; i++) {
      if (textOff[i] <= textOff[i - 1] || textOff[i] >= textBytes || text[textOff[i] - 1] != '\0') {
        LOG_ERR("TXB", "Deserialization failed: corrupt word offset %u", i);
        return nullptr;
      }
    }
    // Every word font names a font, and every slot one of them.
    bool fontsValid = true;
    for (uint8_t f = 0; f < fontCount; f++) fontsValid = fontsValid && block->wordFontsArr()[f].fontId != 0;
    for (uint16_t i = 0; fontCount != 0 && i < wc; i++)
      fontsValid = fontsValid && block->fontSlotsArr()[i] <= fontCount;
    if (!fontsValid) {
      LOG_ERR("TXB", "Deserialization failed: corrupt word fonts");
      return nullptr;
    }
    // The annotation region: its records fit, name words of the line, and the ruby lengths add up to the rest.
    block->annotationBytes_ = annotationBytes;
    if (annotationBytes != 0 && !block->annotationsValid()) {
      LOG_ERR("TXB", "Deserialization failed: corrupt annotations");
      return nullptr;
    }
    block->annotationBand_ = annotationBytes != 0 && anyBandRecord(block->annotationRegion() + kAnnotationHeaderBytes,
                                                                   block->annotationCount());
    // The bidi region: known parts whose sizes add up, forms inside the texts, an order that is a permutation.
    block->bidiBytes_ = bidiBytes;
    if (bidiBytes != 0 && !block->bidiValid()) {
      LOG_ERR("TXB", "Deserialization failed: corrupt bidi region");
      return nullptr;
    }
  }

  // Style: the render slice only (see serialize).
  RenderStyle& renderStyle = block->renderStyle;
  in.readPod(renderStyle.alignment);
  uint32_t multiplierRaw = TextScale::kOne;
  in.readPod(multiplierRaw);
  renderStyle.fontSizeMultiplier = TextScale::fromRaw(multiplierRaw);
  in.readPod(renderStyle.headingFontId);
  in.readPod(renderStyle.letterSpacing);

  return block;
}
