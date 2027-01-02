#include "DictionaryWordSelectActivity.h"

#include <BuildArena.h>
#include <CooperativeAbort.h>
#include <Epub/PageFrameScope.h>
#include <Epub/TurnedFrame.h>
#include <Epub/VerticalDraw.h>
#include <Epub/blocks/TextBlock.h>
#include <FontCacheManager.h>
#include <GfxRenderer.h>
#include <HeapFit.h>
#include <LetterSpacing.h>
#include <Logging.h>
#include <Memory.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <algorithm>
#include <cctype>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string_view>
#include <variant>

#include "CrossPointSettings.h"
#include "DictionaryDefinitionActivity.h"
#include "DictionarySuggestionsActivity.h"
#include "WordOutline.h"
#include "components/UITheme.h"
#include "util/SerialCommandGrammar.h"

namespace {

constexpr unsigned long POPUP_DURATION_MS = 1500;

// A token is selectable when it has an ASCII alphanumeric or a non-ASCII
// codepoint outside U+2000-U+206F (dashes, bullets and other General
// Punctuation that appear as standalone tokens are not words).
bool isSelectableToken(const char* text, const size_t length) {
  const auto* p = reinterpret_cast<const uint8_t*>(text);
  for (size_t i = 0; i < length; i++) {
    if (p[i] < 0x80) {
      if (std::isalnum(p[i])) return true;
    } else if (p[i] == 0xE2 && i + 2 < length && (p[i + 1] == 0x80 || p[i + 1] == 0x81)) {
      i += 2;  // skip the 3-byte General Punctuation codepoint
    } else {
      return true;
    }
  }
  return false;
}

bool isBlank(const uint32_t cp) { return cp == 0x20 || cp == 0xA0 || cp == 0x202F || cp == 0x3000; }

// The byte length of the blank code point (see isBlank) that starts at `at` in `text`; 0 when there is none. Only
// the 1-3 byte forms are decoded: every blank is among them.
size_t blankLengthAt(const char* text, const size_t length, const size_t at) {
  const auto* p = reinterpret_cast<const uint8_t*>(text);
  if (p[at] < 0x80) return isBlank(p[at]) ? 1 : 0;
  if ((p[at] & 0xE0) == 0xC0 && at + 1 < length) return isBlank(((p[at] & 0x1Fu) << 6) | (p[at + 1] & 0x3Fu)) ? 2 : 0;
  if ((p[at] & 0xF0) == 0xE0 && at + 2 < length) {
    return isBlank(((p[at] & 0x0Fu) << 12) | ((p[at + 1] & 0x3Fu) << 6) | (p[at + 2] & 0x3Fu)) ? 3 : 0;
  }
  return 0;
}

// The range [begin, end) of `text` without blank code points at either end. A vertical token measures by the pen's
// advance, where a blank counts its whole em (a horizontal one by its ink, which is none): a U+3000 glued to a word, or
// inside a token, would box an em of nothing.
void trimBlanks(const char* text, const size_t length, size_t& begin, size_t& end) {
  begin = 0;
  end = length;
  while (begin < end) {
    const size_t n = blankLengthAt(text, end, begin);
    if (n == 0) break;
    begin += n;
  }
  while (end > begin) {
    size_t n = 0;
    for (size_t back = 1; back <= 3 && back <= end - begin && n == 0; back++) {
      const size_t at = end - back;
      const size_t found = blankLengthAt(text, end, at);
      if (found == back) n = found;
    }
    if (n == 0) break;
    end -= n;
  }
}

// Word bytes for the purpose of finding a dash that joins two words.
bool isWordByte(const uint8_t c) { return c >= 0x80 || std::isalnum(c) != 0; }

// Byte offset just past the next em or en dash (U+2014 / U+2013) that has a word on both sides,
// scanning from `from`; 0 when there is none.
//
// A dash written without spaces fuses two words into one layout token -- "swiftness-a",
// "truth-that" -- and the reader looking one of them up means one of them. This is the cut. The
// dash stays with the LEFT piece so the pieces tile the token exactly (no gap to position) and
// the dictionary's own edge-stripping takes it off the lookup.
// A token with no word content of its own that carries an em or en dash separates the words on
// either side of it exactly as a space does. Bionic reading produces these: it tokenizes
// "swiftness-a" into a word span, the dash, and another word span, so the dash arrives as its
// own token rather than inside one.
bool isDashSeparatorToken(const char* text, const size_t length) {
  if (isSelectableToken(text, length)) return false;
  const auto* b = reinterpret_cast<const uint8_t*>(text);
  for (size_t i = 0; i + 2 < length; i++) {
    if (b[i] == 0xE2 && b[i + 1] == 0x80 && (b[i + 2] == 0x93 || b[i + 2] == 0x94)) return true;
  }
  return false;
}

size_t nextDashSplit(const char* text, const size_t length, const size_t from) {
  const auto* b = reinterpret_cast<const uint8_t*>(text);
  for (size_t i = from; i + 3 < length; i++) {
    if (b[i] != 0xE2 || b[i + 1] != 0x80) continue;
    if (b[i + 2] != 0x93 && b[i + 2] != 0x94) continue;  // en dash, em dash
    if (i == 0 || !isWordByte(b[i - 1]) || !isWordByte(b[i + 3])) continue;
    return i + 3;
  }
  return 0;
}

// A word broken across two lines ends on an ASCII hyphen -- either the one layout inserted at
// the break, or the compound's own. A token that is nothing but a dash is not a broken word.
bool endsOnHyphen(const char* text, const size_t length) { return length >= 2 && text[length - 1] == '-'; }

// The other half of a broken word starts on a word character, never on punctuation.
bool startsOnWordByte(const char* text) {
  const auto first = static_cast<uint8_t>(text[0]);
  return first >= 0x80 || std::isalnum(first) != 0;
}

// Fed to the watchdog while the index pass streams a multi-megabyte .idx.
void indexBuildYield(void*) { vTaskDelay(1); }

// DrawStyle::flags: how TextBlock::render draws a piece of a vertical line (VerticalDraw.h), or a shaped word.
constexpr uint8_t DRAW_VERTICAL = 0x01;  // down its column
constexpr uint8_t DRAW_COMBINED = 0x04;  // the word set upright as one block (tate-chu-yoko)
constexpr uint8_t DRAW_GLYPHS = 0x08;    // a shaped word, drawn as its glyph run (TextBlock::glyphForm)
constexpr uint8_t DRAW_MARKS_SHIFT = 4;  // bits 4-5: the line's ColumnMarks (TextBlock::columnMarks)
constexpr uint8_t DRAW_MARKS_MASK = 0x30;

// The flags of a piece of `word`, from its line and from the word. A vertical line has no shaped words.
uint8_t drawFlags(const TextBlock& block, const uint16_t word) {
  if (!block.isVertical()) return block.hasGlyphForm(word) ? DRAW_GLYPHS : 0;
  return static_cast<uint8_t>(DRAW_VERTICAL | static_cast<uint8_t>(block.columnMarks()) << DRAW_MARKS_SHIFT |
                              (block.isCombined(word) ? DRAW_COMBINED : 0));
}

ColumnMarks columnMarksOf(const uint8_t flags) {
  return static_cast<ColumnMarks>((flags & DRAW_MARKS_MASK) >> DRAW_MARKS_SHIFT);
}

// The run a shaped piece is drawn as: the glyph form of the word whose text the piece points at (a shaped word is one
// whole piece, never cut). A fragment keeps that text and no more, so the word is found again on the page, by a walk
// over its words for each shaped piece a highlight draws; count 0 when none is found.
GlyphRun glyphFormOf(const GfxRenderer& renderer, const Page& page, const int fontId, const char* text) {
  GlyphRun glyphs{};
  page.forEachTextLine(renderer, fontId, 0, 0, [&](const PageTextLine& line) {
    for (uint16_t i = 0; glyphs.count == 0 && i < line.block.wordCount(); i++) {
      if (line.block.wordText(i) == text) glyphs = line.block.glyphForm(i);
    }
  });
  return glyphs;
}

// Where the page's lines are measured from: the reader's margins, or on a vertical page the turned frame's origin, the
// one Page::render draws them from (PageFrameScope).
turnedframe::Offsets pageOrigin(const GfxRenderer& renderer, const Page& page, const int marginLeft,
                                const int marginTop) {
  if (!page.isVertical()) return {marginLeft, marginTop};
  const int readerWidth = renderer.getScreenWidth(renderer.getHeldOrientation());
  return turnedframe::contentOffsets(readerWidth, marginLeft, marginTop, page.verticalBlockExtent);
}

// How far a piece cut out of a token runs along its line: its width, or down the column on a vertical line (`flags`,
// drawFlags).
int pieceWidth(const GfxRenderer& renderer, const TextBlock::WordBox& geometry, const char* piece,
               const uint8_t flags) {
  if ((flags & DRAW_VERTICAL) != 0) {
    return verticalTextAdvance(renderer, geometry.fontId, piece, geometry.style, geometry.scale, columnMarksOf(flags));
  }
  return TextBlock::horizontalWidth(renderer, geometry.fontId, piece, geometry.style, geometry.scale,
                                    geometry.letterSpacing);
}

// How far the pen moves past that piece: its advance, not its ink width. A vertical line's run down the column is both.
int pieceAdvance(const GfxRenderer& renderer, const TextBlock::WordBox& geometry, const char* piece,
                 const uint8_t flags) {
  if ((flags & DRAW_VERTICAL) != 0) {
    return verticalTextAdvance(renderer, geometry.fontId, piece, geometry.style, geometry.scale, columnMarksOf(flags));
  }
  const int advance = renderer.getTextAdvanceX(geometry.fontId, piece, geometry.style,
                                               renderer.letterSpacingFP(geometry.fontId, geometry.letterSpacing));
  return geometry.scale.isOne() ? advance : geometry.scale.apply(advance);
}

// The space the line has between that piece's last letter and `next`, the first character behind it in the same token.
int spaceAfterPiece(const GfxRenderer& renderer, const TextBlock::WordBox& geometry, const char* piece,
                    const char* next) {
  if (geometry.letterSpacing == 0) return 0;
  letter_spacing::Walk walk(renderer.letterSpacingFP(geometry.fontId, geometry.letterSpacing));
  const auto* p = reinterpret_cast<const unsigned char*>(piece);
  while (const uint32_t codepoint = utf8NextCodepoint(&p)) walk.before(codepoint);
  p = reinterpret_cast<const unsigned char*>(next);
  const int32_t spacingFP = walk.before(utf8NextCodepoint(&p));
  return renderer.snapSpaceAdvance(geometry.fontId, geometry.scale.applySymmetric(spacingFP));
}

// The middle of a row, where the first selection starts: across the screen, or down it on a vertical page, whose rows
// are columns (a content x is a reader y).
int rowMiddle(const GfxRenderer& renderer, const bool vertical) {
  return vertical ? renderer.getScreenHeight(renderer.getHeldOrientation()) / 2 : renderer.getScreenWidth() / 2;
}

// The logical directions that move the cursor. A vertical page reads down the column and on into the next one, which
// lies to the left: Up and Down step through the words, Left goes to the next column and Right to the previous one.
struct CursorKeys {
  MappedInputManager::Direction previousWord;
  MappedInputManager::Direction nextWord;
  MappedInputManager::Direction previousRow;
  MappedInputManager::Direction nextRow;
};

CursorKeys cursorKeys(const bool vertical) {
  using Direction = MappedInputManager::Direction;
  if (vertical) return {Direction::Up, Direction::Down, Direction::Right, Direction::Left};
  return {Direction::Left, Direction::Right, Direction::Up, Direction::Down};
}

// The fragments' point under a reader point: the point itself, or on a vertical page the turned frame's.
turnedframe::Point contentPoint(const bool vertical, const int readerWidth, const int x, const int y) {
  return vertical ? turnedframe::toContentPoint(readerWidth, x, y) : turnedframe::Point{x, y};
}

// The reader's rectangle over a box of fragments: the box itself, or on a vertical page the turned frame's box turned
// back.
turnedframe::Rect readerBox(const bool vertical, const int readerWidth, const turnedframe::Rect box) {
  return vertical ? turnedframe::toReader(readerWidth, box) : box;
}

// Draws a piece as the page draws it, in `black` or white: a shaped word as its run (`glyphs`, count 0 for any other
// piece). Called in the page's frame: on a vertical line (x, y) is the pen down the column and the line's top, as
// drawTextVertical takes them.
void drawPiece(const GfxRenderer& renderer, const int fontId, const int x, const int y, const char* text,
               const GlyphRun& glyphs, const EpdFontFamily::Style style, const TextScale scale, const uint8_t flags,
               const int8_t letterSpacing, const bool black) {
  if (glyphs.count != 0) {
    renderer.drawGlyphRun(fontId, x, y, glyphs, black, style, scale);
  } else if ((flags & DRAW_COMBINED) != 0) {
    drawCombinedVertical(renderer, fontId, x, y, text, style, scale, black);
  } else if ((flags & DRAW_VERTICAL) != 0) {
    drawTextVertical(renderer, fontId, x, y, text, style, scale, columnMarksOf(flags), black);
  } else if (scale.isOne()) {
    renderer.drawFormedText(fontId, x, y, text, black, style, renderer.letterSpacingFP(fontId, letterSpacing));
  } else {
    renderer.drawFormedTextScaled(fontId, x, y, text, black, style, scale,
                                  renderer.letterSpacingFP(fontId, letterSpacing));
  }
}

// The glyphs a vertical piece is placed by besides its own (VerticalDraw.cpp), which the page's scan records beside the
// text when the font has them: 一, the em its column is measured against, and ：, whose ink places an upright ； in a
// Chinese column. Their UTF-8 goes into `out` (at most kColumnLeadBytes) for the highlight's prewarm to load first.
constexpr size_t kColumnLeadBytes = sizeof(kColumnEmUtf8) - 1 + sizeof(kColonUtf8) - 1;
size_t columnLeadText(const GfxRenderer& renderer, const int fontId, const EpdFontFamily::Style style,
                      const uint8_t flags, const bool holdsSemicolon, char* out) {
  if ((flags & DRAW_VERTICAL) == 0) return 0;
  size_t length = 0;
  if (renderer.hasGlyph(fontId, kColumnEmCodepoint, style)) {
    memcpy(out, kColumnEmUtf8, sizeof(kColumnEmUtf8) - 1);
    length += sizeof(kColumnEmUtf8) - 1;
  }
  if (holdsSemicolon && columnMarksOf(flags) != ColumnMarks::Standard &&
      renderer.hasGlyph(fontId, kColonCodepoint, style)) {
    memcpy(out + length, kColonUtf8, sizeof(kColonUtf8) - 1);
    length += sizeof(kColonUtf8) - 1;
  }
  return length;
}

// The secondary framebuffer, lent to one lookup so that a .dict.dz inflates in it (Dictionary::useInflateArena): the
// 32 KB window, its ~4 KB working state and the chunk table. On the heap they need a 36 KB block, and over a CJK page
// the window took the only one and left the state nowhere (X3, 2026-11-02: "DICTZIP OOM: chunk scratch" with a
// 36.8 KB largest block). The lend is LentCoverScratch's (FinishedBookActivity) and the font selector's: the write
// buffer brought up to the frame on the panel, RED RAM seeded with it on the X4, and FAST kept while the region is
// away. Nothing draws while it is lent and it goes back before the next screen draws, so giving it back cannot fail.
// With no buffer to lend, a plain .dict, or an arena too small, nothing stays lent and the lookup takes the heap.
class LentLookupScratch {
 public:
  LentLookupScratch(Activity& activity, GfxRenderer& renderer, Dictionary& dict)
      : activity_(activity), renderer_(renderer), dict_(dict) {
    if (!dict_.isCompressed()) return;
    [[maybe_unused]] const char* where = "on the heap, no framebuffer to lend";  // for the log
    size_t size = 0;
    // On C3, a standing lend (BLE remote) holds the secondary framebuffer while the reader is active;
    // reclaim it so compressed .dict.dz lookups (36 KB inflate scratch) do not OOM on the general heap.
    if (!renderer_.hasSecondaryBuffer()) renderer_.reclaimSecondaryBuffer();
    if (renderer_.hasSecondaryBuffer()) {
      RenderLock lock(activity_);
      renderer_.syncWriteBufferFromDisplayed();
      renderer_.syncRedRamFromFrameBuffer();
      uint8_t* const region = renderer_.borrowSecondaryBuffer(&size);
      if (region != nullptr) {
        arena_.emplace(region, size);
        renderer_.setSingleBufferFastDiff(true);
      }
    }
    // Outside the render lock: binding reads the .dz header from the card.
    if (arena_ && !dict_.useInflateArena(&*arena_)) {
      giveBack();
      where = "on the heap, the lent framebuffer is too small";
    } else if (arena_) {
      where = "in the lent framebuffer";
    }
    LOG_DBG("DICT", "Lookup inflates %s (%u bytes lent, %u taken; free=%lu largest=%lu)", where,
            static_cast<unsigned>(size), static_cast<unsigned>(arena_ ? arena_->used() : 0),
            static_cast<unsigned long>(ESP.getFreeHeap()), static_cast<unsigned long>(ESP.getMaxAllocHeap()));
  }

  ~LentLookupScratch() { giveBack(); }
  LentLookupScratch(const LentLookupScratch&) = delete;
  LentLookupScratch& operator=(const LentLookupScratch&) = delete;

  // Whether the lookup inflates in the lent framebuffer; false once given back.
  bool active() const { return arena_.has_value(); }

  // Before anything is drawn: the return seeds the secondary from the write buffer as it is then. Not under the
  // activity's render lock, which this takes.
  void giveBack() {
    if (!arena_) return;
    dict_.useInflateArena(nullptr);  // the window, the state and the table leave the region first
    RenderLock lock(activity_);
    arena_.reset();
    renderer_.returnSecondaryBuffer();  // cannot fail: the region never entered the heap
    renderer_.setSingleBufferFastDiff(false);
  }

 private:
  Activity& activity_;
  GfxRenderer& renderer_;
  Dictionary& dict_;
  std::optional<BuildArena> arena_;
};

// A lookup in the lent framebuffer keeps the font caches unless the heap lacks a definition-sized block
// (LENT_LOOKUP_DEFINITION_BYTES), so a longer definition, or a CJK result of several entries, can still be refused
// for low memory by the read's own nothrow gate. Then the caches go and the caller reads once more, still in the lend.
// True when it should. `retryable` is false off the lend and once the caches have gone, and is cleared here, so a
// lookup retries at most once. The reads assign the definition, so a retry never appends to a refused one.
bool dropFontCachesToRetry(GfxRenderer& renderer, bool& retryable, const bool found,
                           const Dictionary::LookupResult result) {
  if (!retryable || found || result != Dictionary::LookupResult::LowMemory) return false;
  retryable = false;
  renderer.releaseFontCaches();
  LOG_INF("DICT", "Definition refused for low memory: released the font caches, reading it once more");
  return true;
}

// The popup for a definition that was found and could not be read: decompression, a low-memory allocation and a
// generic read error told apart.
StrId readFailureMessage(const Dictionary::LookupResult result) {
  switch (result) {
    case Dictionary::LookupResult::Decompress:
      return StrId::STR_DICT_DECOMPRESS_ERROR;
    case Dictionary::LookupResult::LowMemory:
      return StrId::STR_DICT_LOW_MEMORY;
    case Dictionary::LookupResult::ReadError:
    case Dictionary::LookupResult::Found:
    case Dictionary::LookupResult::NotFound:
      break;
  }
  return StrId::STR_DICT_READ_FAILED;
}

}  // namespace

void DictionaryWordSelectActivity::onEnter() {
  Activity::onEnter();
  requestUpdate();
}

void DictionaryWordSelectActivity::releaseWordArrays() {
  // Swapped with empty vectors, not clear()ed: clear() keeps the capacity, which is the whole
  // block this exists to give back.
  std::vector<Fragment>().swap(fragments);
  std::vector<Word>().swap(words);
  std::vector<DrawStyle>().swap(drawStyles);
  snapshot.reset();
  snapshotIdx = -1;
  snapshotRunCount = 0;
  wordsExtracted = false;
}

// Collect the selectable words and their screen boxes. Called from render()
// after the font cache has been prewarmed for this page: the boxes come from
// TextBlock::wordBox, which measures the text, and measuring an SD-card font
// before the prewarm loads every glyph from the card one overflow slot at a time.
// Index of `geometry`'s (font, scale, line height) and `flags` in the side table, adding it if new. The
// table has one or two entries on a normal page, so the linear scan never runs long; the 255th
// distinct style reuses the last slot rather than overflowing the one-byte index.
uint8_t DictionaryWordSelectActivity::internDrawStyle(const TextBlock::WordBox& geometry, const uint8_t flags) {
  for (size_t i = 0; i < drawStyles.size(); i++) {
    if (drawStyles[i].fontId == geometry.fontId && drawStyles[i].scale == geometry.scale &&
        drawStyles[i].height == geometry.height && drawStyles[i].flags == flags &&
        drawStyles[i].letterSpacing == geometry.letterSpacing) {
      return static_cast<uint8_t>(i);
    }
  }
  if (drawStyles.size() >= UINT8_MAX) return static_cast<uint8_t>(drawStyles.size() - 1);
  drawStyles.push_back({geometry.scale, geometry.fontId, geometry.height, flags, geometry.letterSpacing});
  return static_cast<uint8_t>(drawStyles.size() - 1);
}

size_t DictionaryWordSelectActivity::countPageTokens(size_t& wordEstimate) const {
  size_t tokens = 0;
  wordEstimate = 0;
  activePage_->forEachTextLine(renderer, activeFontId_, 0, 0, [&](const PageTextLine& line) {
    const uint16_t count = line.block.wordCount();
    tokens += count;
    // One group per token that does not continue the one before it. Reading the continuation
    // bits costs a byte each -- no text scan, no measurement.
    for (uint16_t i = 0; i < count; i++) {
      if (i == 0 || !line.block.wordContinues(i)) wordEstimate++;
    }
  });
  return tokens;
}

void DictionaryWordSelectActivity::extractWords() {
  if (activePage_ == nullptr) {
    // A definition page that found no memory to be built (selectInDefinition): nothing to select, and its popup says
    // so.
    wordsExtracted = true;
    return;
  }
  const unsigned long startMs = millis();
  const bool rebuild = wordsBuiltOnce;
  // Reserve once, up front, from a real count. A dense page runs to ~280 tokens and bionic
  // reading roughly doubles that, so a fixed guess is either far too small -- and then the
  // vector doubles repeatedly, each growth holding the old block alongside the new -- or far too
  // large. Cutting a token at an em dash adds a piece here and there, hence the small slack.
  size_t wordEstimate = 0;
  const size_t tokenCount = countPageTokens(wordEstimate);
  const size_t fragmentCapacity = tokenCount + tokenCount / 16 + 4;
  const size_t wordCapacity = wordEstimate + wordEstimate / 16 + 4;
  drawStyles.clear();
  drawStyles.reserve(4);
  fragments.clear();
  words.clear();
  rowCount = 0;
  // Each array is one contiguous block, and a failed reserve aborts the device. A CJK page is one
  // token per character -- 600 and more on a dense page -- and its glyphs fill the font cache with
  // ~29 KB of bitmaps (X3, Hong Lou Meng at 14pt), leaving no block over 4-7 KB. The page is on
  // screen by now, so that cache can go: glyphs load on demand afterwards, which slows only this
  // fallback. If the arrays still do not fit, nothing is selectable and the popup says why.
  const size_t fragmentBytes = fragmentCapacity * sizeof(Fragment);
  const size_t wordBytes = wordCapacity * sizeof(Word);
  // Larger first; the words are checked against what the fragments left.
  const auto reserveArrays = [&] {
    if (!heapHasBlockFor(fragmentBytes)) return false;
    fragments.reserve(fragmentCapacity);
    if (!heapHasBlockFor(wordBytes)) {
      std::vector<Fragment>().swap(fragments);
      return false;
    }
    words.reserve(wordCapacity);
    return true;
  };
  if (!reserveArrays()) {
    renderer.releaseFontCaches();
    LOG_INF("DICT", "Released the font caches for %u fragments / %u words", static_cast<unsigned>(tokenCount),
            static_cast<unsigned>(wordEstimate));
    if (!reserveArrays()) {
      LOG_ERR("DICT", "No block for %u fragments / %u words: word selection refused", static_cast<unsigned>(tokenCount),
              static_cast<unsigned>(wordEstimate));
      wordsExtracted = true;
      popup = Popup::Error;
      popupMsg = StrId::STR_DICT_LOW_MEMORY;
      popupTime = millis();
      return;
    }
  }

  // The boxes are in the frame the page draws in, so a vertical page's are the turned frame's.
  const turnedframe::Offsets origin = pageOrigin(renderer, *activePage_, activeLeft_, activeTop_);
  // Cells side by side share their rows, line by line: Up and Down go over the page as it is seen, while the words are
  // in the order they are read, cell after cell.
  uint16_t row = 0;
  uint16_t tableRowTop = 0;
  bool textEnded = false;  // the next word starts a text of its own (PageTextLine::Start)
  activePage_->forEachTextLine(renderer, activeFontId_, origin.x, origin.y, [&](const PageTextLine& line) {
    const TextBlock* const block = &line.block;
    const bool vertical = block->isVertical();
    switch (line.start) {
      case PageTextLine::Start::Follows:
        break;
      case PageTextLine::Start::TableRow:
        tableRowTop = rowCount;
        row = tableRowTop;
        textEnded = true;
        break;
      case PageTextLine::Start::Cell:
        row = tableRowTop;
        textEnded = true;
        break;
      case PageTextLine::Start::Below:
        row = rowCount;
        textEnded = true;
        break;
    }

    bool rowHasWords = false;
    bool openGroup = false;           // words.back() is a group still being extended
    bool openSelectable = false;      // ...and it holds at least one selectable token
    bool previousEmitted = false;     // the previous block word produced a fragment
    uint16_t fragmentSourceWord = 0;  // block word the piece being added came from

    // A group with nothing selectable in it -- a lone dash, a run of quotes -- is dropped.
    // Both it and its fragments are the tail of their vectors, so this is a pop, not a gap.
    auto closeGroup = [&] {
      if (!openGroup) return;
      if (openSelectable) {
        rowHasWords = true;
        textEnded = false;
      } else {
        fragments.resize(words.back().firstFragment);
        words.pop_back();
      }
      openGroup = false;
      openSelectable = false;
    };

    // Adds one piece of a token. `mayGlue` is false for every piece after a dash cut: a dash
    // between two words is a word boundary even though layout kept the pair in one token.
    auto addFragment = [&](const char* text, const size_t length, const int x, const int width,
                           const TextBlock::WordBox& geometry, const uint8_t flags, const bool mayGlue) {
      const bool glued = mayGlue && openGroup && previousEmitted && fragmentSourceWord > 0 &&
                         block->wordContinues(fragmentSourceWord) && words.back().fragmentCount < UINT8_MAX;
      if (!glued) closeGroup();

      Fragment fragment;
      fragment.x = static_cast<int16_t>(x);
      fragment.y = geometry.y;
      fragment.width = static_cast<int16_t>(width);
      fragment.text = text;
      fragment.length = static_cast<uint16_t>(length);
      fragment.style = geometry.style;
      // Without an order the stored one, capped at a byte: fragments that tie keep their stored order.
      fragment.order = block->hasLogicalOrder() ? block->logicalPosition(fragmentSourceWord)
                                                : static_cast<uint8_t>(std::min<uint16_t>(fragmentSourceWord, 255));
      fragment.drawStyle = internDrawStyle(geometry, flags);
      fragments.push_back(fragment);
      previousEmitted = true;

      if (glued) {
        Word& word = words.back();
        word.fragmentCount++;
        word.width = static_cast<int16_t>(fragment.x + fragment.width - word.x);
      } else {
        Word word;
        word.firstFragment = static_cast<uint16_t>(fragments.size() - 1);
        word.fragmentCount = 1;
        word.hyphenFragment = NO_HYPHEN;
        word.row = row;
        word.startsText = textEnded;
        word.x = fragment.x;
        word.width = fragment.width;
        words.push_back(word);
        openGroup = true;
      }
      // Punctuation glued to a word rides along -- the dictionary strips a word's edges
      // anyway -- but it never makes a group selectable on its own.
      openSelectable = openSelectable || isSelectableToken(text, length);
    };

    for (uint16_t i = 0; i < block->wordCount(); i++) {
      fragmentSourceWord = i;
      const char* text = block->wordText(i);
      const size_t textLength = block->wordTextLen(i);
      const TextBlock::WordBox geometry = block->wordBox(renderer, i, activeFontId_, line.x, line.y);
      // A token with no ink of its own -- the visible space that holds a no-break group
      // together -- is not part of any word, and it separates the words on either side of it.
      if (geometry.width <= 0 || geometry.height <= 0) {
        previousEmitted = false;
        continue;
      }
      // A bare dash between two words is a boundary, not a piece of either of them.
      if (isDashSeparatorToken(text, textLength)) {
        previousEmitted = false;
        continue;
      }

      const uint8_t flags = drawFlags(*block, i);
      // A vertical token's box is its text without the blanks at its ends (trimBlanks); a token of blanks only is
      // skipped as a zero-width one is. A combined word is one cell and is left whole.
      const char* tokenText = text;
      size_t tokenLength = textLength;
      int tokenX = geometry.x;
      int tokenWidth = geometry.width;
      if (vertical && (flags & DRAW_COMBINED) == 0 && textLength < WORD_TEXT_CAPACITY) {
        size_t begin = 0;
        size_t end = textLength;
        trimBlanks(text, textLength, begin, end);
        if (begin >= end) {
          previousEmitted = false;
          continue;
        }
        if (begin > 0 || end < textLength) {
          char measure[WORD_TEXT_CAPACITY];
          memcpy(measure, text, begin);
          measure[begin] = '\0';
          tokenX += pieceAdvance(renderer, geometry, measure, flags);
          memcpy(measure, text + begin, end - begin);
          measure[end - begin] = '\0';
          tokenWidth = pieceWidth(renderer, geometry, measure, flags);
          tokenText = text + begin;
          tokenLength = end - begin;
        }
      }
      // The common case: one whole token, measured once by wordBox and used in place.
      // Cutting needs a NUL-terminated copy to measure, so a token too long for the scratch
      // buffer is left whole -- those are never the dash-joined pairs this is for. Nor is a
      // combined word cut: it is one cell, drawn as one block; nor a shaped word, one glyph run.
      if ((flags & (DRAW_COMBINED | DRAW_GLYPHS)) != 0 || tokenLength >= WORD_TEXT_CAPACITY ||
          nextDashSplit(tokenText, tokenLength, 0) == 0) {
        addFragment(tokenText, tokenLength, tokenX, tokenWidth, geometry, flags, /*mayGlue=*/true);
        continue;
      }

      size_t partStart = 0;
      int partX = tokenX;
      bool firstPart = true;
      while (partStart < tokenLength) {
        size_t partEnd = nextDashSplit(tokenText, tokenLength, partStart);
        if (partEnd == 0) partEnd = tokenLength;
        const size_t partLength = partEnd - partStart;

        char part[WORD_TEXT_CAPACITY];
        memcpy(part, tokenText + partStart, partLength);
        part[partLength] = '\0';
        const int partWidth = pieceWidth(renderer, geometry, part, flags);
        if (partWidth > 0) {
          addFragment(tokenText + partStart, partLength, partX, partWidth, geometry, flags, firstPart);
          firstPart = false;
        }

        // The next piece starts where this one's pen ends.
        if (partEnd < tokenLength) {
          partX += pieceAdvance(renderer, geometry, part, flags) +
                   spaceAfterPiece(renderer, geometry, part, tokenText + partEnd);
        }
        partStart = partEnd;
      }
    }
    closeGroup();
    if (rowHasWords) rowCount = std::max(rowCount, ++row);
  });

  joinHyphenatedWords();

  // After the two arrays, so they are the first claim on the heap. No null check: a failed
  // allocation just disables the differential fast path (drawHighlightWithSnapshot skips the
  // read), leaving the full repaint.
  if (!snapshot) snapshot = makeUniqueNoThrow<uint8_t[]>(SNAPSHOT_CAPACITY);

  if (!words.empty()) {
    if (!rebuild) {
      // Start on the middle row's word nearest mid-screen instead of top-left: any word on the
      // page is then at most half a page of moves away. A definition page comes back to the word last looked up on it.
      int initial = closestInRow(rowCount / 2, rowMiddle(renderer, activePage_->isVertical()));
      if (initialWord_ >= 0 && initialWord_ < static_cast<int>(words.size())) initial = initialWord_;
#if CP_TOUCH_UI
      if (pointX_ >= 0) {
        // Opened by a long press: the word under the finger, looked up as soon as loop() sees the words.
        const int readerWidth = renderer.getScreenWidth(renderer.getHeldOrientation());
        const turnedframe::Point at = contentPoint(activePage_->isVertical(), readerWidth, pointX_, pointY_);
        const int touched = wordNear(at.x, at.y);
        lookUpOnOpen_ = touched >= 0;
        if (lookUpOnOpen_) initial = touched;
        pointX_ = -1;
        pointY_ = -1;
      }
#endif
      if (initial >= 0) selected = initial;
    } else if (selected >= static_cast<int>(words.size())) {
      // Same page, same metrics: the rebuild gives the same words, so this only guards a drift.
      selected = static_cast<int>(words.size()) - 1;
      speculation = Speculation::Unknown;
      speculationIdx = -1;
    }
  }
  wordsBuiltOnce = true;
  if (rebuild) {
    LOG_DBG("DICT", "Rebuilt %u words in %lu ms", static_cast<unsigned>(words.size()), millis() - startMs);
  }
  // Last: the render task reads this flag, and the loop task acts on the words once it is set.
  wordsExtracted = true;
}

void DictionaryWordSelectActivity::joinHyphenatedWords() {
  for (size_t i = 0; i + 1 < words.size(); i++) {
    Word& prefix = words[i];
    const Word& suffix = words[i + 1];
    // Words are in reading order, so a suffix one row down is by construction the last word of
    // its line meeting the first word of the next. A cell's text does not go on in the next cell.
    if (suffix.row != prefix.row + 1 || suffix.startsText) continue;
    // The fragments have to be adjacent for the joined word to stay one contiguous run.
    if (suffix.firstFragment != prefix.firstFragment + prefix.fragmentCount) continue;
    if (prefix.fragmentCount + suffix.fragmentCount > UINT8_MAX) continue;
    const Fragment& tail = fragments[suffix.firstFragment - 1];
    if (!endsOnHyphen(tail.text, tail.length)) continue;
    if (!startsOnWordByte(fragments[suffix.firstFragment].text)) continue;

    prefix.hyphenFragment = static_cast<uint8_t>(prefix.fragmentCount - 1);
    prefix.fragmentCount = static_cast<uint8_t>(prefix.fragmentCount + suffix.fragmentCount);
    words.erase(words.begin() + static_cast<long>(i) + 1);
  }
}

const char* DictionaryWordSelectActivity::fragmentText(const Fragment& fragment, char* buf, const size_t capacity) {
  if (fragment.text[fragment.length] == '\0') return fragment.text;  // whole token: no copy needed
  const size_t take = std::min(static_cast<size_t>(fragment.length), capacity - 1);
  memcpy(buf, fragment.text, take);
  buf[take] = '\0';
  return buf;
}

size_t DictionaryWordSelectActivity::buildWordText(const int index, char* buf, const size_t capacity,
                                                   const bool dropJoinHyphen) const {
  if (capacity == 0) return 0;
  const Word& word = words[index];
  // The fragments in reading order: a hyphen-joined word's head before its tail on the row below, each row's by their
  // line words' logical positions (a right-to-left line stores them in visual order), a dash-cut token's parts as cut.
  const auto readingKey = [&](const uint8_t f) {
    const bool tail = word.hyphenFragment != NO_HYPHEN && f > word.hyphenFragment;
    return static_cast<uint32_t>(tail) << 16 | static_cast<uint32_t>(fragments[word.firstFragment + f].order) << 8 | f;
  };
  size_t length = 0;
  uint32_t lastKey = 0;
  for (uint8_t n = 0; n < word.fragmentCount && length + 1 < capacity; n++) {
    // The fragment with the least key past the last one taken: a word holds a handful, so no sort and no buffer.
    uint8_t f = 0;
    uint32_t key = UINT32_MAX;
    for (uint8_t k = 0; k < word.fragmentCount; k++) {
      const uint32_t candidate = readingKey(k);
      if ((n == 0 || candidate > lastKey) && candidate < key) {
        key = candidate;
        f = k;
      }
    }
    lastKey = key;
    const Fragment& piece = fragments[word.firstFragment + f];
    const char* source = piece.text;
    size_t take = piece.length;
    if (dropJoinHyphen && f == word.hyphenFragment && take > 0 && source[take - 1] == '-') take--;
    take = std::min(take, capacity - 1 - length);
    memcpy(buf + length, source, take);
    length += take;
  }
  buf[length] = '\0';
  return length;
}

// Index of the word in `row` whose center along the row is closest to centerX;
// -1 when the row has no words.
int DictionaryWordSelectActivity::closestInRow(const uint16_t row, const int centerX) const {
  int best = -1;
  int bestDistance = INT_MAX;
  for (int i = 0; i < static_cast<int>(words.size()); i++) {
    if (words[i].row != row) continue;
    const int distance = std::abs(words[i].x + words[i].width / 2 - centerX);
    if (distance < bestDistance) {
      bestDistance = distance;
      best = i;
    }
  }
  return best;
}

int DictionaryWordSelectActivity::wordAt(const int px, const int py) const {
  for (int index = 0; index < static_cast<int>(words.size()); index++) {
    const Word& word = words[index];
    for (uint8_t f = 0; f < word.fragmentCount; f++) {
      const Fragment& piece = fragments[word.firstFragment + f];
      if (px < piece.x || px >= piece.x + piece.width) continue;
      if (py >= piece.y && py < piece.y + drawStyleOf(piece).height) return index;
    }
  }
  return -1;
}

#if CP_TOUCH_UI
int DictionaryWordSelectActivity::wordNear(const int px, const int py) const {
  const int exact = wordAt(px, py);
  if (exact >= 0) return exact;
  int best = -1;
  int bestDistance = INT_MAX;
  for (int index = 0; index < static_cast<int>(words.size()); index++) {
    const Word& word = words[index];
    for (uint8_t f = 0; f < word.fragmentCount; f++) {
      const Fragment& piece = fragments[word.firstFragment + f];
      const int bottom = piece.y + drawStyleOf(piece).height;
      const int dx = px < piece.x ? piece.x - px : (px >= piece.x + piece.width ? px - (piece.x + piece.width - 1) : 0);
      const int dy = py < piece.y ? piece.y - py : (py >= bottom ? py - (bottom - 1) : 0);
      if (dx > kPointSlop || dy > kPointSlop) continue;
      const int distance = dx * dx + dy * dy;
      if (distance < bestDistance) {
        bestDistance = distance;
        best = index;
      }
    }
  }
  return best;
}
#endif  // CP_TOUCH_UI

DictionaryWordSelectActivity::WordTouch DictionaryWordSelectActivity::consumeWordTouch() {
  if (!mappedInput.hasTouch() || words.empty()) return WordTouch::None;

  int x = 0;
  int y = 0;
  int index = -1;
  // A touch is in the reader's frame; the boxes are in the page's.
  const bool vertical = activePage_->isVertical();
  const int readerWidth = renderer.getScreenWidth(renderer.getHeldOrientation());
  const auto hit = [&](const int px, const int py) {
    const turnedframe::Point at = contentPoint(vertical, readerWidth, px, py);
    index = wordAt(at.x, at.y);
    return index >= 0;
  };

  // Claimed but not acted on: moving the cursor mid-contact would defeat the two-step below.
  if (mappedInput.wasScreenTouchDown(x, y) && hit(x, y)) return WordTouch::Consumed;
  if (!mappedInput.wasScreenTapped(x, y) || !hit(x, y)) return WordTouch::None;

  // The lit match is one target: a tap on any of its characters is a tap on the word it starts
  // from, which is what a lookup there reads (spec 5.1). A tap elsewhere moves the cursor.
  if (index > selected && index < selected + spanWordCount()) index = selected;

  switch (ListRowTap::apply(index, static_cast<int>(words.size()), selected)) {
    case ListRowTap::Result::Rejected:
      return WordTouch::Consumed;
    case ListRowTap::Result::Selected:
      return WordTouch::Moved;
    case ListRowTap::Result::Activate:
      return WordTouch::Activate;
  }
  return WordTouch::Consumed;
}

void DictionaryWordSelectActivity::moveVertical(const int direction) {
  const Word& current = words[selected];
  const int centerX = current.x + current.width / 2;
  // Rows can be empty: joining a hyphenated word pulls the only word off the row that carried
  // its tail. Keep going rather than letting one such row wall the cursor in.
  for (int row = static_cast<int>(current.row) + direction; row >= 0 && row < static_cast<int>(rowCount);
       row += direction) {
    const int best = closestInRow(static_cast<uint16_t>(row), centerX);
    if (best < 0) continue;
    if (best != selected) {
      selected = best;
      requestUpdate();
    }
    return;
  }
}

bool DictionaryWordSelectActivity::ensureDictionaryOpen(const char* name) {
  if (name == nullptr) name = SETTINGS.dictionaryName;
  if (dictOpenAttempted && openDictionary_ == name) return dictOpenOk;
  if (dictOpenAttempted) {
    // An earlier definition in the chain came from another dictionary than the setting's, after a switch. What was
    // found in the open one says nothing about this one.
    dict.releaseCaches();
    setSpeculation(-1, Speculation::Unknown, 1);
    speculationDisabled = false;
  }
  dictOpenAttempted = true;
  openDictionary_ = name;
  dictOpenOk = false;
  dictNeedsIndex = false;
  if (name[0] == '\0') return false;
  dictOpenOk = dict.open(name);
  // needsIndex() opens and validates the .qidx sidecar, so ask it once per open
  // rather than once per word: the answer only changes when we build the
  // sidecar ourselves, which only performLookup() does.
  dictNeedsIndex = dictOpenOk && dict.needsIndex();
  return dictOpenOk;
}

// Runs from loop() once the cursor has been still long enough, so the search is
// paid for while the user is still reading the page rather than after they
// commit. Deliberately does NOT build the index: that pass takes seconds on a
// large dictionary and belongs behind Confirm's popup, not in an idle tick.
void DictionaryWordSelectActivity::speculateForSelection() {
  if (speculationDisabled || popup != Popup::None || words.empty()) return;
  if (speculationIdx == selected) return;  // already resolved for this word
  if (millis() - lastMoveMs < SPECULATIVE_DEBOUNCE_MS) return;

  if (!ensureDictionaryOpen() || dictNeedsIndex) {
    speculationDisabled = true;
    return;
  }

  if (scriptAt(selected) != CjkLookupRun::Script::Other) {
    // CJK text has no spaces to say where a word ends, so the run from here is searched for the
    // longest headword it starts with. The search gives way to a press between probes; the word
    // is then left unresolved, and the next idle tick searches it again once the cursor rests.
    CjkLookupRun run;
    buildRun(selected, run);
    Dictionary::LookupResult result = Dictionary::LookupResult::NotFound;
    if (!resolveRun(run, &CooperativeAbort::shouldAbortLongTask, result)) return;
  } else {
    char text[WORD_TEXT_CAPACITY];
    buildWordText(selected, text, sizeof(text), true);
    Dictionary::LookupResult result = Dictionary::LookupResult::NotFound;
    bool found = dict.resolve(text, speculationEntries, speculationHeadword, &result);
    // A word broken at a hyphen it already had ("US-Satellitensystems") is a real headword WITH
    // the hyphen, so the joined form gets a second chance before the word is called absent.
    if (!found && result == Dictionary::LookupResult::NotFound && isHyphenJoined(selected)) {
      buildWordText(selected, text, sizeof(text), false);
      found = dict.resolve(text, speculationEntries, speculationHeadword, &result);
    }
    Speculation verdict;
    if (found) {
      verdict = Speculation::Found;
    } else if (result == Dictionary::LookupResult::NotFound) {
      verdict = Speculation::Missing;
    } else {
      // The search did not reach a verdict (IO error). Say nothing rather than
      // marking a word absent, and let Confirm report the real failure.
      verdict = Speculation::Unknown;
    }
    setSpeculation(selected, verdict, 1);
  }
  // The verdict redraws the highlight only when it changes the box: an outline for a word known
  // to be absent, or the box grown over the words a CJK match runs on into. Either is this cursor
  // stop's second refresh (spec 4).
  if (speculation == Speculation::Missing || spanWordCount() > 1) {
    {
      RenderLock lock(*this);
      speculationRepaintPending = true;
    }
    requestUpdate();
  }
}

void DictionaryWordSelectActivity::setSpeculation(const int index, const Speculation verdict, const uint8_t span) {
  RenderLock lock(*this);
  speculationIdx = index;
  speculation = verdict;
  speculationSpan = span;
}

int DictionaryWordSelectActivity::spanWordCount() const {
  return speculationIdx == selected && speculation == Speculation::Found ? speculationSpan : 1;
}

CjkLookupRun::Script DictionaryWordSelectActivity::scriptAt(const int index) const {
  char text[WORD_TEXT_CAPACITY];
  const size_t length = buildWordText(index, text, sizeof(text), true);
  return CjkLookupRun::scriptOf(text, length);
}

void DictionaryWordSelectActivity::buildRun(const int index, CjkLookupRun& run) const {
  char text[WORD_TEXT_CAPACITY];
  for (int i = index; i < static_cast<int>(words.size()); i++) {
    if (i > index && words[i].startsText) return;
    const size_t length = buildWordText(i, text, sizeof(text), true);
    if (!run.append(text, length)) return;
  }
}

bool DictionaryWordSelectActivity::resolveRun(const CjkLookupRun& run, const Dictionary::AbortCheck abortCheck,
                                              Dictionary::LookupResult& result) {
  // The search empties speculationMatch before its first probe, so the word the old speculation
  // described has lost its hits: it must not count as resolved if the cursor goes back to it.
  setSpeculation(-1, Speculation::Unknown, 1);
  const bool found = dict.resolvePrefixes(run.text(), speculationMatch, &result, abortCheck);
  if (speculationMatch.aborted) return false;
  Speculation verdict;
  if (found) {
    verdict = Speculation::Found;
  } else if (result == Dictionary::LookupResult::NotFound) {
    verdict = Speculation::Missing;
  } else {
    // No verdict (no scan buffers, an IO error): as on the Latin path, Confirm reports it.
    verdict = Speculation::Unknown;
  }
  // A match that ends inside a word covers that word whole.
  const uint8_t covered = found ? run.wordsCovering(speculationMatch.hits[0].runBytes) : 0;
  setSpeculation(selected, verdict, covered > 0 ? covered : 1);
  return true;
}

bool DictionaryWordSelectActivity::lookUpRun(const bool ok, bool& retryable, std::string& definition,
                                             Dictionary::LookupResult& result, bool& released) {
  CjkLookupRun run;
  buildRun(selected, run);
  result = Dictionary::LookupResult::NotFound;
  bool found = false;
  if (ok) {
    // Searched here only when the cursor did not rest long enough for a verdict. No abort: the
    // reader is waiting for this one. Recorded as the speculation, so the span is there on return.
    if (speculationIdx != selected || speculation == Speculation::Unknown) resolveRun(run, nullptr, result);
    // A known miss needs no SD access at all.
    if (speculation == Speculation::Found) {
      released = releaseDefinitionForRead();
      found = dict.readPrefixDefinitions(speculationMatch, definition, &result);
      if (dropFontCachesToRetry(renderer, retryable, found, result)) {
        found = dict.readPrefixDefinitions(speculationMatch, definition, &result);
      }
    }
  }
  Dictionary::logLookup(SETTINGS.dictionaryName, run.text(),
                        ok ? Dictionary::resultName(result) : "open_or_index_failed",
                        found ? speculationMatch.hits[0].headword.c_str() : nullptr);
  return found;
}

int DictionaryWordSelectActivity::definitionFontId(const CjkLookupRun::Script script) const {
  return script == CjkLookupRun::Script::Other ? DICTIONARY_FONT_ID : fontId;
}

const std::vector<DictionaryEntry>& DictionaryWordSelectActivity::installedDictionaries() {
  if (!dictionariesDiscovered) {
    dictionariesDiscovered = true;
    DictionaryRegistry::discover(dictionaries);
  }
  return dictionaries;
}

void DictionaryWordSelectActivity::switchDictionary(const int direction) {
  const auto& list = installedDictionaries();
  if (list.size() < 2) return;

  int current = -1;
  for (size_t i = 0; i < list.size(); i++) {
    if (list[i].name == SETTINGS.dictionaryName) {
      current = static_cast<int>(i);
      break;
    }
  }
  // An unknown current entry (the setting names a folder no longer on the card)
  // starts the cycle at the beginning rather than refusing to move.
  const int count = static_cast<int>(list.size());
  const int next = (current < 0) ? 0 : ((current + direction) % count + count) % count;

  strncpy(SETTINGS.dictionaryName, list[next].name.c_str(), sizeof(SETTINGS.dictionaryName) - 1);
  SETTINGS.dictionaryName[sizeof(SETTINGS.dictionaryName) - 1] = '\0';
  SETTINGS.saveToFile();

  // Force the next lookup to open the new dictionary, and drop everything that
  // described the old one.
  dictOpenAttempted = false;
  dictOpenOk = false;
  dictNeedsIndex = false;
  dict.releaseCaches();
  setSpeculation(-1, Speculation::Unknown, 1);
  speculationDisabled = false;

  performLookup();
}

bool DictionaryWordSelectActivity::makeRoomForRead(const bool lent) {
  // A found word in a .dict.dz inflates through dictzip's 32 KB window (DictZip::Scratch), one
  // contiguous block: from the lent framebuffer when it could be lent, else from the heap. On a CJK
  // page the font cache holds most of the heap; the page and the busy popup are drawn, so when the
  // heap lacks the block this read still asks of it, let the cache go -- glyphs load on demand
  // after. With the lend that is only the definition text.
  const size_t heapBlockBytes = lent ? LENT_LOOKUP_DEFINITION_BYTES : LOOKUP_CONTIGUOUS_BYTES;
  if (heapHasBlockFor(heapBlockBytes)) {
    // A lent read that kept the caches may still need them gone for a long definition: see dropFontCachesToRetry().
    return lent;
  }
  renderer.releaseFontCaches();
  LOG_INF("DICT", "Released the font caches for the lookup: no %u byte block for the %s",
          static_cast<unsigned>(heapBlockBytes), lent ? "definition" : "inflate window");
  return false;
}

void DictionaryWordSelectActivity::performLookup(const char* const chosenHeadword, const bool announce) {
  if (SETTINGS.dictionaryName[0] == '\0') {
    popup = Popup::Error;
    popupMsg = StrId::STR_DICT_NO_DICT_SET;
    popupTime = millis();
    requestUpdate();
    return;
  }

  ensureDictionaryOpen();
  // An index build takes seconds and always says so. A plain lookup takes a few SD reads: the long press that asked
  // for it has just been answered by the word's highlight, and a popup would cost a whole refresh more before the
  // definition replaces it.
  if (announce || dictNeedsIndex) {
    popup = Popup::Busy;
    popupMsg = dictNeedsIndex ? StrId::STR_DICT_INDEXING : StrId::STR_DICT_LOOKING_UP;
    requestUpdateAndWait();  // paint the page + busy popup before blocking on SD
  }

  // The dictionary switch arrives here with the arrays released: the repaint above rebuilt them.
  // A refused rebuild left the popup extractWords() set and nothing to look up.
  if (words.empty()) {
    if (popup == Popup::Busy) popup = Popup::None;
    requestUpdate();
    return;
  }

  // The secondary framebuffer for the window, its state and the chunk table, from here until the
  // outcome is known: the page and the busy popup are on screen, and nothing draws until then.
  LentLookupScratch lent(*this, renderer, dict);
  bool retryable = makeRoomForRead(lent.active());

  bool ok = dictOpenOk;
  Dictionary::IndexResult indexResult = Dictionary::IndexResult::Ok;
  if (ok && dictNeedsIndex) {
    ok = dict.buildIndex(&indexBuildYield, nullptr, &indexResult);
    dictNeedsIndex = !ok;  // a successful build leaves the sidecar fresh; a failed one retries
    // speculateForSelection() switched itself off for the missing index. With it built, the idle
    // search runs again without the screen being reopened, and a CJK span can grow.
    if (ok) speculationDisabled = false;
  }

  std::string definition;
  // Stays empty for a CJK lookup, whose definition opens on its headword lines instead.
  std::string headword;
  DictEntries entries;
  Dictionary::LookupResult result = Dictionary::LookupResult::NotFound;
  bool found = false;
  // The definition the word was selected in went back to the heap for this one's read (releaseDefinitionForRead).
  bool released = false;
  // Filled on a miss: "Did you mean", and the word it is for.
  DictSuggestions suggestions;
  std::string suggestedFor;
  // Not before the busy repaint: after a dictionary switch, that repaint is what rebuilt the words. A chosen headword
  // came from the suggestions for a word of the Latin path.
  const CjkLookupRun::Script script = chosenHeadword ? CjkLookupRun::Script::Other : scriptAt(selected);
  if (script != CjkLookupRun::Script::Other) {
    found = lookUpRun(ok, retryable, definition, result, released);
  } else {
    char text[WORD_TEXT_CAPACITY];
    if (chosenHeadword) {
      snprintf(text, sizeof(text), "%s", chosenHeadword);
    } else {
      buildWordText(selected, text, sizeof(text), true);
    }
    // Where the word's entries are: from the index search that already ran while the cursor sat here, else from one
    // now. A known miss needs no SD access at all. Found or not is settled before anything is read, so a definition
    // the word was selected in is let go only for one that is there.
    bool resolved = false;
    if (!chosenHeadword && ok && speculationIdx == selected && speculation != Speculation::Unknown) {
      if (speculation == Speculation::Found) {
        headword = speculationHeadword;
        entries = speculationEntries;
        resolved = true;
      } else {
        result = Dictionary::LookupResult::NotFound;
      }
    } else if (ok) {
      resolved = dict.resolve(text, entries, headword, &result);
      if (!chosenHeadword && !resolved && result == Dictionary::LookupResult::NotFound && isHyphenJoined(selected)) {
        buildWordText(selected, text, sizeof(text), false);
        resolved = dict.resolve(text, entries, headword, &result);
      }
    }
    if (resolved) {
      released = releaseDefinitionForRead();
      found = dict.readResolved(entries, definition, &result);
      if (dropFontCachesToRetry(renderer, retryable, found, result)) {
        found = dict.readResolved(entries, definition, &result);
      }
    }
    // `text` holds the spelling the last search used.
    Dictionary::logLookup(SETTINGS.dictionaryName, text, ok ? Dictionary::resultName(result) : "open_or_index_failed",
                          found ? headword.c_str() : nullptr);
    // A genuine miss: the headwords near the word, for "Did you mean". Not for a headword picked there, which the
    // index has; and on the word as the page shows it, not the hyphenated retry.
    if (ok && !resolved && !chosenHeadword && result == Dictionary::LookupResult::NotFound) {
      buildWordText(selected, text, sizeof(text), true);
      if (dict.suggest(text, suggestions)) suggestedFor = Dictionary::cleanWord(text);
    }
  }
  // Before the definition or a popup is drawn, and before the render lock below.
  lent.giveBack();

  if (suggestions.count > 0) {
    popup = Popup::None;
    // The list needs nothing of the dictionary's; the lookup of a pick takes the buffers again.
    dict.releaseCaches();
    startActivityForResult(
        std::make_unique<DictionarySuggestionsActivity>(renderer, mappedInput, std::move(suggestedFor), suggestions),
        [this](const ActivityResult& result) {
          // The list overdrew the page; the snapshot no longer matches.
          snapshotIdx = -1;
          if (const auto* pick = std::get_if<DictionarySuggestionResult>(&result.data)) {
            pendingSuggestion = pick->headword;
          }
          requestUpdate();
        });
    return;
  }

  if (found) {
    popup = Popup::None;
    DefinitionStop stop;
    stop.dictionary = SETTINGS.dictionaryName;
    stop.headword = std::move(headword);
    stop.entries = entries;
    // A CJK definition is read again from its matches; without them it could not be come back to, and is not opened.
    if (script != CjkLookupRun::Script::Other) stop.match = makeUniqueNoThrow<DictPrefixMatch>(speculationMatch);
    stop.bodyFontId = definitionFontId(script);
    stop.html = dict.definitionsAreHtml();
    // The viewer's layout may take the styled path through the chapter parser, which wants every contiguous byte it
    // can get. The session buffers are no use while the viewer is on top, so hand them back.
    dict.releaseCaches();
    if ((script == CjkLookupRun::Script::Other || stop.match) &&
        openDefinition(std::move(stop), std::move(definition))) {
      return;
    }
    found = false;
    result = Dictionary::LookupResult::LowMemory;
  }

  if (released) {
    // The definition the word was selected in gave its heap to the one found in it, which did not come: read it again
    // and select in it as before, under the popup below. Failing that, back to the book page.
    if (readDefinitionAgain(chain.back()) == Dictionary::LookupResult::Found) {
      selectInDefinition(-1, -1);
    } else {
      closeDefinitions();
    }
  }

  // Name the failure: a genuine miss is "Not found"; a word that WAS found but
  // couldn't be read is a real error -- and decompression, a low-memory
  // allocation and a generic read error are told apart.
  if (!ok) {
    popup = Popup::Error;
    // An index build allocates a scan buffer, so it fails the same way lookups
    // do on a fragmented heap -- name that rather than a generic error.
    switch (indexResult) {
      case Dictionary::IndexResult::LowMemory:
        popupMsg = StrId::STR_DICT_LOW_MEMORY;
        break;
      case Dictionary::IndexResult::ReadError:
        popupMsg = StrId::STR_DICT_READ_FAILED;
        break;
      case Dictionary::IndexResult::Ok:
      default:
        popupMsg = StrId::STR_DICT_ERROR;  // dict.open() failed, not the index
        break;
    }
  } else if (result == Dictionary::LookupResult::NotFound) {
    popup = Popup::NotFound;
    popupMsg = StrId::STR_DICT_NOT_FOUND;
  } else {
    popup = Popup::Error;
    popupMsg = readFailureMessage(result);
  }
  popupTime = millis();
  requestUpdate();
}

bool DictionaryWordSelectActivity::openDefinition(DefinitionStop stop, std::string definition) {
  constexpr size_t MAX_DEPTH = DictionaryDefinitionActivity::MAX_DEPTH;
  // The viewer refuses a lookup past its depth, so this does not happen.
  if (chain.size() >= MAX_DEPTH) return false;
  // Discovered here, on the loop task and once, for the name the viewer and the header show (dictionaryLabel), which
  // is also what turns the viewer's switch on.
  installedDictionaries();
  {
    // The word arrays are the other big block held. The render task reads them, hence the lock: a render queued for
    // this activity draws nothing from here (pageWithdrawn_).
    RenderLock lock(*this);
    pageWithdrawn_ = true;
    releaseSelectionPage();
    definitionLayoutFailed = !DictionaryDefinitionActivity::layOutBody(renderer, definitionBody, std::move(definition),
                                                                       stop.html, stop.bodyFontId, fontId, hyphenator);
  }
  // A lookup from the book page holds one; the first one inside a definition makes room for every definition the
  // chain can hold (some 1.4 KB), so it never grows past that, and a growth is always checked first: unchecked, a
  // failed one aborts. After the layout, which wants the largest block there is: the 1.4 KB taken before it cost the
  // X3's largest block 1 KB there.
  if (chain.size() == chain.capacity()) {
    const size_t capacity = chain.empty() ? 1 : MAX_DEPTH;
    if (!heapHasBlockFor(capacity * sizeof(DefinitionStop))) {
      LOG_ERR("DICT", "No block for the chain of definitions: the definition is not opened");
      RenderLock lock(*this);
      definitionBody.release();
      pageWithdrawn_ = false;
      return false;
    }
    RenderLock lock(*this);
    chain.reserve(capacity);
  }
  {
    // The render task draws from the chain's last definition.
    RenderLock lock(*this);
    chain.push_back(std::move(stop));
  }
  showDefinitionViewer();
  return true;
}

void DictionaryWordSelectActivity::showDefinitionViewer() {
  const DefinitionStop& stop = chain.back();
  startActivityForResult(std::make_unique<DictionaryDefinitionActivity>(
                             renderer, mappedInput, definitionBody, definitionLayoutFailed, stop.headword,
                             dictionaryLabel(stop), stop.page, static_cast<uint8_t>(chain.size())),
                         [this](const ActivityResult& result) {
                           // The viewer overdrew the page; the snapshot no longer matches.
                           snapshotIdx = -1;
                           if (const auto* closed = std::get_if<DictionaryDefinitionResult>(&result.data)) {
                             definitionResult_ = *closed;
                           } else {
                             definitionResult_ = DictionaryDefinitionResult{};
                             definitionResult_.page = chain.back().page;
                           }
                           definitionResultPending_ = true;
                         });
}

std::string DictionaryWordSelectActivity::dictionaryLabel(const DefinitionStop& stop) const {
  return dictionaries.size() > 1 ? stop.dictionary : std::string();
}

bool DictionaryWordSelectActivity::releaseDefinitionForRead() {
  if (!selectingInDefinition_ || chain.empty()) return false;
  DefinitionStop& stop = chain.back();
  // To come back to this word if the read fails, or when Back returns to this definition.
  stop.selected = static_cast<int16_t>(selected);
  stop.selectedPage = stop.page;
  RenderLock lock(*this);
  pageWithdrawn_ = true;
  releaseSelectionPage();
  definitionBody.release();
  return true;
}

Dictionary::LookupResult DictionaryWordSelectActivity::readDefinitionAgain(const DefinitionStop& stop) {
  if (!ensureDictionaryOpen(stop.dictionary.c_str())) {
    LOG_ERR("DICT", "Could not open %s again for an earlier definition", stop.dictionary.c_str());
    return Dictionary::LookupResult::ReadError;
  }
  {
    RenderLock lock(*this);
    pageWithdrawn_ = true;
    releaseSelectionPage();
    definitionBody.release();
  }
  // As the lookup read it: in the lent framebuffer, with the font caches let go when the heap asks it.
  LentLookupScratch lent(*this, renderer, dict);
  bool retryable = makeRoomForRead(lent.active());
  std::string definition;
  Dictionary::LookupResult result = Dictionary::LookupResult::NotFound;
  const auto read = [&] {
    return stop.match ? dict.readPrefixDefinitions(*stop.match, definition, &result)
                      : dict.readResolved(stop.entries, definition, &result);
  };
  bool found = read();
  if (dropFontCachesToRetry(renderer, retryable, found, result)) found = read();
  lent.giveBack();
  dict.releaseCaches();
  if (!found) {
    LOG_ERR("DICT", "Could not read an earlier definition again from %s: %s", stop.dictionary.c_str(),
            Dictionary::resultName(result));
    return result == Dictionary::LookupResult::NotFound ? Dictionary::LookupResult::ReadError : result;
  }
  RenderLock lock(*this);
  definitionLayoutFailed = !DictionaryDefinitionActivity::layOutBody(renderer, definitionBody, std::move(definition),
                                                                     stop.html, stop.bodyFontId, fontId, hyphenator);
  return Dictionary::LookupResult::Found;
}

void DictionaryWordSelectActivity::releaseSelectionPage() {
  releaseWordArrays();
  // A definition page is the body's, or built here; the book page stays, to come back to.
  if (selectingInDefinition_) activePage_ = nullptr;
  plainDefinitionPage_.reset();
}

void DictionaryWordSelectActivity::selectInDefinition(const int x, const int y) {
  const DefinitionStop& stop = chain.back();
  {
    RenderLock lock(*this);
    if (!selectingInDefinition_) bookSelected_ = selected;
    releaseSelectionPage();
    // The styled layout's page is the body's own; a plain one is built, its words where the viewer drew them.
    const Page* source = definitionBody.styledPage(stop.page);
    if (source == nullptr && !definitionLayoutFailed) {
      plainDefinitionPage_ = definitionBody.buildPlainPage(renderer, stop.page);
      source = plainDefinitionPage_.get();
    }
    const DictionaryDefinitionActivity::BodyArea area = DictionaryDefinitionActivity::bodyArea(renderer);
    activePage_ = source;
    activeFontId_ = definitionBody.drawFontId();
    activeLeft_ = area.x;
    activeTop_ = area.y;
    selectingInDefinition_ = true;
    pageWithdrawn_ = false;
    // A first build on this page: it picks the word to start on.
    wordsBuiltOnce = false;
    selected = 0;
    initialWord_ = stop.selectedPage == stop.page ? stop.selected : -1;
    pointX_ = x;
    pointY_ = y;
    lookUpOnOpen_ = false;
    // The verdicts were about the words of another page.
    speculationIdx = -1;
    speculation = Speculation::Unknown;
    speculationSpan = 1;
    speculationRepaintPending = false;
    if (source == nullptr) {
      LOG_ERR("DICT", "No memory for the words of the definition's page %d", stop.page);
      popup = Popup::Error;
      popupMsg = StrId::STR_DICT_LOW_MEMORY;
      popupTime = millis();
    }
  }
  lastMoveMs = millis();
  requestUpdate();
}

void DictionaryWordSelectActivity::closeDefinitions() {
  {
    RenderLock lock(*this);
    if (selectingInDefinition_) {
      releaseSelectionPage();
      selectingInDefinition_ = false;
      selected = bookSelected_;
      // The verdicts were about a definition's words.
      speculationIdx = -1;
      speculation = Speculation::Unknown;
      speculationSpan = 1;
    }
    activePage_ = page.get();
    activeFontId_ = fontId;
    activeLeft_ = marginLeft;
    activeTop_ = marginTop;
    // The book page's words come back as they were: a rebuild keeps `selected`.
    wordsBuiltOnce = true;
    pageWithdrawn_ = false;
    definitionBody.release();
    std::vector<DefinitionStop>().swap(chain);
  }
  requestUpdate();
}

void DictionaryWordSelectActivity::handleDefinitionResult(const DictionaryDefinitionResult& result) {
  using Action = DictionaryDefinitionResult::Action;
  if (!chain.empty()) chain.back().page = result.page;
  // An earlier definition that will not read again ends the chain, with the popup saying why.
  const auto backToPreviousFailed = [this](const Dictionary::LookupResult failure) {
    closeDefinitions();
    popup = Popup::Error;
    popupMsg = readFailureMessage(failure);
    popupTime = millis();
  };
  switch (result.action) {
    case Action::Close:
      closeDefinitions();
      // A word looked up from a long press on the page: its definition closed, the page is what the reader was
      // reading. The pop runs on the manager's next pass, which then draws the reader and not this overlay.
      if (closeWithDefinition_) finish();
      return;
    case Action::CloseAll:
      closeDefinitions();
      finish();
      return;
    case Action::Previous: {
      // The viewer asks for this only above the first definition.
      if (chain.size() < 2) {
        closeDefinitions();
        return;
      }
      {
        RenderLock lock(*this);
        chain.pop_back();
      }
      const Dictionary::LookupResult read = readDefinitionAgain(chain.back());
      if (read != Dictionary::LookupResult::Found) {
        backToPreviousFailed(read);
        return;
      }
      showDefinitionViewer();
      return;
    }
    case Action::Select:
      selectInDefinition(result.x, result.y);
      return;
    case Action::SwitchDictionary:
      // The same word in the next dictionary. Its definition opens where this one did: over the book page, or over the
      // definition it was selected in, whose word is selected again for the switch to look up.
      if (chain.size() > 1) {
        {
          RenderLock lock(*this);
          chain.pop_back();
        }
        const Dictionary::LookupResult read = readDefinitionAgain(chain.back());
        if (read != Dictionary::LookupResult::Found) {
          backToPreviousFailed(read);
          return;
        }
        selectInDefinition(-1, -1);
      } else {
        closeDefinitions();
      }
      pendingDictionarySwitch = true;
      return;
  }
}

void DictionaryWordSelectActivity::loop() {
  // Acted on here rather than in the result handlers that set them: a handler
  // runs while the activity stack is being popped, and starting another
  // activity from inside it would re-enter the manager mid-transition.
  if (definitionResultPending_) {
    definitionResultPending_ = false;
    // A long Confirm fires while still held, and the viewer took it: the hold is not this screen's to search the book
    // with, nor its release a lookup.
    if (mappedInput.isPressed(MappedInputManager::Button::Confirm)) confirmLongHandled_ = true;
    handleDefinitionResult(definitionResult_);
    return;
  }
  if (pendingDictionarySwitch) {
    pendingDictionarySwitch = false;
    switchDictionary(1);
    return;
  }
  if (!pendingSuggestion.empty()) {
    const std::string chosen = std::move(pendingSuggestion);
    pendingSuggestion.clear();
    performLookup(chosen.c_str());
    return;
  }

  if (popup == Popup::NotFound || popup == Popup::Error) {
    if (millis() - popupTime >= POPUP_DURATION_MS) {
      popup = Popup::None;
      requestUpdate();
    }
    return;
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    if (selectingInDefinition_) {
      // Back to the definition the words are in, as it was left, coming back to this word if Confirm returns here.
      DefinitionStop& stop = chain.back();
      stop.selected = static_cast<int16_t>(selected);
      stop.selectedPage = stop.page;
      {
        RenderLock lock(*this);
        pageWithdrawn_ = true;
        releaseSelectionPage();
      }
      showDefinitionViewer();
      return;
    }
    finish();
    return;
  }
  // Until the rebuild after a definition has been drawn there is nothing to move over or look up.
  if (!wordsExtracted || words.empty()) return;
#if CP_TOUCH_UI
  if (lookUpOnOpen_) {
    lookUpOnOpen_ = false;
    performLookup(nullptr, /*announce=*/false);
    return;
  }
#endif
  // A hold the viewer acted on may end while another screen is on top, which then takes its release.
  if (confirmLongHandled_ && !mappedInput.isPressed(MappedInputManager::Button::Confirm) &&
      !mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    confirmLongHandled_ = false;
  }
  // A long Confirm searches the book for the word (BookSearchActivity); a short one looks it up.
  if (!confirmLongHandled_ && mappedInput.isPressed(MappedInputManager::Button::Confirm) &&
      mappedInput.getHeldTime() >= SEARCH_HOLD_MS) {
    confirmLongHandled_ = true;
    char text[WORD_TEXT_CAPACITY];
    // The word as a lookup takes it, without the punctuation at its edges: `happens.”` searched as itself finds only
    // the places it ends a quoted sentence.
    std::string word = buildWordText(selected, text, sizeof(text), /*dropJoinHyphen=*/true) > 0
                           ? Dictionary::cleanWord(text)
                           : std::string();
    if (!word.empty()) {
      setResult(WordSearchResult{std::move(word)});
      finish();
      return;
    }
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    if (confirmLongHandled_) {
      confirmLongHandled_ = false;
      return;
    }
    performLookup();
    return;
  }

  const bool hasNextWord = selected + 1 < static_cast<int>(words.size());
  const int before = selected;

  // A tap moves the cursor onto the word under the finger; a second tap on the word it is
  // already on looks that word up. Point-then-confirm, as everywhere else, and it earns its keep
  // here more than most: a lookup searches the dictionary index off the SD card and opens a
  // whole activity, while a mis-tap on a page of small print costs one more tap.
  //
  // Resolved before the buttons and, when it moves the cursor, deliberately falls THROUGH to the
  // shared tail below -- the debounce restart and speculateForSelection() are the same for a
  // cursor moved by a finger as for one moved by a button.
  const WordTouch touch = consumeWordTouch();
  if (touch == WordTouch::Activate) {
    performLookup();
    return;
  }
  if (touch == WordTouch::Moved) {
    requestUpdate();
  } else if (touch == WordTouch::None) {
    // The cursor travels over the page as the reader sees it, so it follows the logical
    // directions: whichever button pair lies along the line picks the neighbouring word, and
    // whichever runs across it changes line -- across the screen and up and down it, or on a
    // vertical page the other way round.
    const CursorKeys keys = cursorKeys(activePage_->isVertical());
    if (mappedInput.wasLogicalPressed(keys.previousWord) && selected > 0) {
      selected--;
      requestUpdate();
    } else if (mappedInput.wasLogicalPressed(keys.nextWord) && hasNextWord) {
      selected++;
      requestUpdate();
    } else if (mappedInput.wasLogicalPressed(keys.previousRow)) {
      moveVertical(-1);
    } else if (mappedInput.wasLogicalPressed(keys.nextRow)) {
      moveVertical(1);
    }
  }
  // WordTouch::Consumed lands here having changed nothing, which is the point: a contact still
  // down claims the tap so nothing else reads it, and the tail is a no-op when the cursor has
  // not moved.
  //
  // Restart the debounce on every move, so holding a direction down resolves
  // once at the end instead of at every word passed through.
  if (selected != before) lastMoveMs = millis();

  speculateForSelection();
}

// Saves the pixels under the highlight, then draws it over words [selected, selected +
// spanWordCount()): the selected word, or the CJK match that starts on it. Returns false when
// the boxes could not all be saved (no buffer, more rows than MAX_SNAPSHOT_RUNS, more pixels
// than SNAPSHOT_CAPACITY) -- the highlight is drawn regardless, but the next cursor move must do
// a full repaint.
bool DictionaryWordSelectActivity::drawHighlightWithSnapshot() {
  // `selected` read once, and the span clamped from it: the loop task moves the cursor without
  // the render lock, and the boxes saved here have to be the ones drawn.
  const int first = selected;
  const int spanWords = std::min(spanWordCount(), static_cast<int>(words.size()) - first);

  // A word the speculative resolve has already proved absent gets an outline instead of the
  // inverse fill: the cursor is still obviously here, but the reader can see there is nothing
  // to look up without pressing Confirm and waiting for a "Not found" popup. Anything not yet
  // resolved keeps the plain highlight -- absence is only ever claimed on a verdict.
  const bool knownMissing = speculationIdx == first && speculation == Speculation::Missing;

  // The boxes are saved, drawn and restored in the reader's frame; a vertical page's fragments are in the turned one.
  const bool vertical = activePage_->isVertical();
  const int readerWidth = renderer.getScreenWidth(renderer.getHeldOrientation());

  snapshotRunCount = 0;
  size_t used = 0;
  bool saved = snapshot != nullptr;
  bool overflowed = false;  // a box found no run, or no room, left in the snapshot
  unsigned rows = 0;

  // One row's box over fragments [begin, end): `draw` false saves the pixels under it, true
  // draws it.
  const auto visitBox = [&](const uint16_t begin, const uint16_t end, const bool draw) {
    if (!draw) rows++;
    const Fragment& firstPiece = fragments[begin];
    int left = firstPiece.x;
    int top = firstPiece.y;
    int right = firstPiece.x + firstPiece.width;
    int bottom = firstPiece.y + drawStyleOf(firstPiece).height;
    for (uint16_t f = begin + 1; f < end; f++) {
      const Fragment& piece = fragments[f];
      left = std::min(left, static_cast<int>(piece.x));
      top = std::min(top, static_cast<int>(piece.y));
      right = std::max(right, piece.x + piece.width);
      bottom = std::max(bottom, piece.y + drawStyleOf(piece).height);
    }

    // The box is the row's exact advance box, in the reader's frame, grown by 2px so the highlight has
    // a little air around the glyphs. Clamped to the panel so save, draw and
    // restore all use the same rectangle.
    const turnedframe::Rect box = readerBox(vertical, readerWidth, {left, top, right - left, bottom - top});
    WordOutlineBox outline;
    if (!wordOutlineBox(box.x, box.y, box.width, box.height, renderer.getScreenWidth(), renderer.getScreenHeight(),
                        outline)) {
      return;
    }
    const int hx = outline.x;
    const int hy = outline.y;
    const int hw = outline.width;
    const int hh = outline.height;

    if (!draw) {
      if (!saved) return;
      // Boxes share the one buffer back to back. One that finds no run or no room left is still
      // drawn, but gives up the differential path for the whole highlight rather than restoring
      // part of it.
      size_t written = 0;
      if (snapshotRunCount < MAX_SNAPSHOT_RUNS) {
        // cppcheck-suppress arithOperationsOnVoidPointer ; get() is uint8_t*, cppcheck
        // mis-deduces the concept-constrained makeUniqueNoThrow<uint8_t[]> return type
        written = renderer.readFramebufferRegion(hx, hy, hw, hh, snapshot.get() + used, SNAPSHOT_CAPACITY - used);
      }
      if (written == 0) {
        saved = false;
        overflowed = true;
        return;
      }
      snapshotRuns[snapshotRunCount] = {static_cast<int16_t>(hx), static_cast<int16_t>(hy), static_cast<int16_t>(hw),
                                        static_cast<int16_t>(hh), static_cast<uint16_t>(used)};
      snapshotRunCount++;
      used += written;
      return;
    }

    if (knownMissing) {
      renderer.drawRect(hx, hy, hw, hh, true);
    } else {
      renderer.fillRect(hx, hy, hw, hh, true);
    }
    // The text in the page's frame, the turned one on a vertical page: the scope switches to it and back. Its offsets
    // go unused; the fragments already hold where the page drew them.
    int frameX = activeLeft_;
    int frameY = activeTop_;
    const PageFrameScope frame(renderer, *activePage_, frameX, frameY);
    for (uint16_t f = begin; f < end; f++) {
      const Fragment& piece = fragments[f];
      const DrawStyle& drawStyle = drawStyleOf(piece);
      char scratch[WORD_TEXT_CAPACITY];
      const char* text = fragmentText(piece, scratch, sizeof(scratch));
      const GlyphRun glyphs = (drawStyle.flags & DRAW_GLYPHS) != 0
                                  ? glyphFormOf(renderer, *activePage_, activeFontId_, piece.text)
                                  : GlyphRun{};
      drawPiece(renderer, drawStyle.fontId, piece.x, piece.y, text, glyphs, piece.style, drawStyle.scale,
                drawStyle.flags, drawStyle.letterSpacing, knownMissing);
    }
  };

  // The span's fragments are one contiguous range of the array, in reading order, so a row's box
  // closes where the next piece sits on another row. A fragment is on its word's row, except the
  // pieces of a hyphen-joined word past its hyphen, which are on the row below.
  const auto forEachRow = [&](const bool draw) {
    int boxRow = -1;
    uint16_t boxBegin = 0;
    uint16_t boxEnd = 0;
    for (int w = first; w < first + spanWords; w++) {
      const Word& word = words[w];
      for (uint8_t f = 0; f < word.fragmentCount; f++) {
        const int row = word.row + (word.hyphenFragment != NO_HYPHEN && f > word.hyphenFragment ? 1 : 0);
        const auto index = static_cast<uint16_t>(word.firstFragment + f);
        if (row != boxRow) {
          if (boxRow >= 0) visitBox(boxBegin, boxEnd, draw);
          boxRow = row;
          boxBegin = index;
        }
        boxEnd = static_cast<uint16_t>(index + 1);
      }
    }
    if (boxRow >= 0) visitBox(boxBegin, boxEnd, draw);
  };

  // Every box is saved before any is drawn: where line spacing is tight, a row's box can overlap
  // the one above, and saving it after that one was drawn would put its ink back on the restore.
  forEachRow(false);
  forEachRow(true);

  if (overflowed) {
    LOG_DBG("DICT", "Highlight over %u words takes the full repaint (%u rows)", static_cast<unsigned>(spanWords), rows);
  }
  if (!saved) snapshotRunCount = 0;
  snapshotIdx = saved ? first : -1;
  return saved;
}

// One prewarm per font and style, with every fragment of the span drawn in it: an SD-card font
// rebuilds a style's cache on each call, so a call per fragment would leave only the last one's
// glyphs warm. The span is a few words, so the scans stay short.
void DictionaryWordSelectActivity::prewarmHighlight(FontCacheManager& fcm) const {
  const int first = selected;
  const int spanWords = std::min(spanWordCount(), static_cast<int>(words.size()) - first);
  const Word& last = words[first + spanWords - 1];
  const uint16_t begin = words[first].firstFragment;
  const auto end = static_cast<uint16_t>(last.firstFragment + last.fragmentCount);
  // The prewarm's style bit is the regular/bold/italic index; the flags above it (underline,
  // sub/superscript, small caps) draw from the same glyphs.
  const auto styleIndex = [](const Fragment& piece) { return static_cast<uint8_t>(piece.style) & 0x03; };
  const auto sameFace = [&](const Fragment& a, const Fragment& b) {
    return drawStyleOf(a).fontId == drawStyleOf(b).fontId && styleIndex(a) == styleIndex(b);
  };

  for (uint16_t i = begin; i < end; i++) {
    const Fragment& lead = fragments[i];
    bool loaded = false;  // by an earlier fragment in the same face
    for (uint16_t j = begin; j < i && !loaded; j++) loaded = sameFace(fragments[j], lead);
    if (loaded) continue;

    // A word's whole text, and far more than a CJK run's 12 code points; a face whose text is cut
    // short loads the rest of its glyphs on demand. A vertical face's column em and ： go first, so
    // neither is cut: the highlight's clearCache() dropped what the page's scan loaded.
    bool holdsSemicolon = false;
    for (uint16_t j = i; j < end && !holdsSemicolon; j++) {
      const Fragment& piece = fragments[j];
      holdsSemicolon = sameFace(piece, lead) &&
                       std::string_view(piece.text, piece.length).find(kSemicolonUtf8) != std::string_view::npos;
    }
    char text[WORD_TEXT_CAPACITY];
    static_assert(kColumnLeadBytes < WORD_TEXT_CAPACITY);
    size_t length =
        columnLeadText(renderer, drawStyleOf(lead).fontId, lead.style, drawStyleOf(lead).flags, holdsSemicolon, text);
    for (uint16_t j = i; j < end; j++) {
      const Fragment& piece = fragments[j];
      if (!sameFace(piece, lead)) continue;
      const size_t take = std::min(static_cast<size_t>(piece.length), sizeof(text) - 1 - length);
      memcpy(text + length, piece.text, take);
      length += take;
    }
    text[length] = '\0';
    fcm.prewarmCache(drawStyleOf(lead).fontId, text, static_cast<uint8_t>(1u << styleIndex(lead)));
  }
}

// Front-button bar. Drawn last on every repaint path, including the
// differential highlight-only one, so it always ends up as the top layer even
// when a highlighted word's box falls under a hint's screen area. No
// side-button hints: the full-bleed reader page has no spare gutter for them,
// so a hint box there would hide text.
void DictionaryWordSelectActivity::drawHints() const {
  // No selectable word on this page: Confirm and navigation are all no-ops
  // (guarded by words.empty() in loop()), so only Back is hinted.
  if (words.empty()) {
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    return;
  }
  // The cursor moves in all four directions; the front strip carries two of them and the side
  // buttons the other two, so the arrows have to be routed rather than fixed.
  const auto labels =
      mappedInput
          .mapHints(tr(STR_BACK), tr(STR_LOOKUP), tr(STR_DIR_LEFT), tr(STR_DIR_RIGHT), tr(STR_DIR_UP), tr(STR_DIR_DOWN))
          .front;
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void DictionaryWordSelectActivity::render(RenderLock&&) {
  // The viewer is open over this, or the page the words were on has gone back to the heap: nothing here to draw.
  if (pageWithdrawn_) return;

  // Differential fast path: only the highlight moved and the framebuffer still
  // holds a clean page (no popup or sub-activity since the last full repaint).
  // Restore the pixels under the old highlight, draw the new one, and push --
  // skipping the two-pass page render entirely.
  // `selected != snapshotIdx` is the cursor-moved case; the snapshot is also
  // stale when the cursor stayed put and only the speculation verdict changed,
  // which is what repaints a word as absent, or grows the box over a CJK match,
  // a moment after landing on it.
  const bool highlightMoved = !words.empty() && (selected != snapshotIdx || speculationRepaintPending);
  if (popup == Popup::None && snapshotIdx >= 0 && highlightMoved) {
    // displayBuffer() ends with a buffer swap, so the write framebuffer holds
    // the frame from TWO refreshes ago -- the reader menu the overlay was
    // opened from, or an older cursor position. Patching two word boxes into
    // that and re-displaying it ships the stale frame back to the panel, which
    // is why the menu reappeared and old highlights piled up. Resync to what is
    // actually on screen first; the saved pixels below were read from that same
    // frame, so the restore only lines up after this.
    renderer.syncWriteBufferFromDisplayed();
    for (uint8_t run = 0; run < snapshotRunCount; run++) {
      const SnapshotRun& saved = snapshotRuns[run];
      // cppcheck-suppress arithOperationsOnVoidPointer ; get() is uint8_t*, cppcheck
      // mis-deduces the concept-constrained makeUniqueNoThrow<uint8_t[]> return type
      renderer.writeFramebufferRegion(saved.x, saved.y, saved.width, saved.height, snapshot.get() + saved.offset);
    }
    // Batch-load just the highlight's glyphs before drawing them
    // white-on-black. clearCache() FIRST: prewarmCache() appends into the page
    // slots and deliberately never clears them -- that clear normally happens
    // once per page inside endScanAndPrewarm(), which this path skips. Without
    // it every cursor move took another ~4-5 KB slot and never gave it back,
    // walking the heap down from ~60 KB to ~14 KB in a dozen moves and making
    // the first lookup fail with "Low heap for N byte definition".
    //
    // Dropping the page's warmed glyphs costs this path nothing: it does not
    // re-render the page, only the two highlights and the hints.
    auto* fcm = renderer.getFontCacheManager();
    fcm->clearCache();
    prewarmHighlight(*fcm);
    speculationRepaintPending = false;
    if (drawHighlightWithSnapshot()) {
      drawHints();
      renderer.displayBuffer(HalDisplay::FAST_REFRESH);
      return;
    }
    // Snapshot failed (a highlight over too many rows or pixels) -- fall through to a full repaint.
  }

  renderer.clearScreen();

  // Same prewarm-scan-then-render pass the reader uses, so SD-card font glyphs
  // hit the in-RAM cache during the real draw -- and, on the first render, so
  // extractWords() measures against a warm cache instead of the card.
  auto* fcm = renderer.getFontCacheManager();
  if (selectingInDefinition_) {
    // The viewer's screen as it was left, its header and its page, with the cursor over the words.
    const DefinitionStop& stop = chain.back();
    DictionaryDefinitionActivity::drawHeader(renderer, stop.headword, dictionaryLabel(stop), stop.page,
                                             definitionBody.pageCount());
    auto scope = fcm->createPrewarmScope();
    definitionBody.draw(renderer, stop.page, activeLeft_, activeTop_);
    scope.endScanAndPrewarm();
    definitionBody.draw(renderer, stop.page, activeLeft_, activeTop_);
  } else {
    auto scope = fcm->createPrewarmScope();
    page->renderTextOnly(renderer, fontId, marginLeft, marginTop);
    scope.endScanAndPrewarm();
    page->render(renderer, fontId, marginLeft, marginTop);
  }
  // After the draw: extraction may release the font caches to make room for its arrays.
  if (!wordsExtracted) extractWords();

  speculationRepaintPending = false;
  if (!words.empty()) drawHighlightWithSnapshot();
  drawHints();

  if (popup != Popup::None) {
    // The popup overdraws the page, so the snapshot no longer matches the
    // framebuffer -- force the next render onto the full-repaint path.
    snapshotIdx = -1;
    // drawPopup overlays the framebuffer and refreshes the display itself.
    // I18N.get directly: tr() only accepts literal key names.
    GUI.drawPopup(renderer, I18N.get(popupMsg));
    return;
  }
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}

#if SERIAL_TEST_API
void DictionaryWordSelectActivity::appendDebugState(std::string& out) const {
  using SerialCommandGrammar::appendField;
  if (selectingInDefinition_) appendField(out, "in_def", static_cast<long>(chain.size()));
  if (!wordsExtracted || words.empty()) return;
  appendField(out, "sel", static_cast<long>(selected));
  char text[WORD_TEXT_CAPACITY];
  buildWordText(selected, text, sizeof(text), true);
  appendField(out, "label", text);
  // The speculation describes the word under the cursor only when it was made for it.
  const Speculation verdict = speculationIdx == selected ? speculation : Speculation::Unknown;
  const bool found = verdict == Speculation::Found;
  appendField(out, "spec", found ? "found" : (verdict == Speculation::Missing ? "missing" : "unknown"));
  appendField(out, "span", static_cast<long>(spanWordCount()));
  const char* match = "";
  if (found) {
    match = scriptAt(selected) != CjkLookupRun::Script::Other ? speculationMatch.hits[0].headword.c_str()
                                                              : speculationHeadword.c_str();
  }
  appendField(out, "match", match);
}
#endif  // SERIAL_TEST_API
