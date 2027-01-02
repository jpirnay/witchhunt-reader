#include "ChapterHtmlSlimParser.h"

#include <ArabicScripts.h>
#include <Arduino.h>
#include <BuildArena.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <HeapFit.h>
#include <ImageScale.h>
#include <IndicScripts.h>
#include <Logging.h>
#include <Memory.h>
#include <MyanmarScript.h>
#include <SaxParser/HtmlEntities.h>
#include <SaxParser/SaxParser.h>
#include <Utf8.h>
#include <esp_heap_caps.h>
#include <strings.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <numeric>
#include <utility>

#include "../../Epub.h"
#include "../AnchorRecords.h"
#include "../BidiLine.h"
#include "../HashUtils.h"
#include "../HeapGrowth.h"
#include "../Page.h"
#include "../SpacedGap.h"
#include "../VerticalDraw.h"
#include "../converters/ImageDecoderFactory.h"
#include "../converters/ImageToFramebufferDecoder.h"
#include "HtmlDirectionality.h"

namespace {
// An entry whose name has no extension at all: FB2-to-EPUB conversions write <img
// src="images/img_32"/>. Only its bytes can say whether it is an image we decode.
bool hasNoFileExtension(const std::string& resolvedPath) {
  const size_t slash = resolvedPath.rfind('/');
  return resolvedPath.find('.', slash == std::string::npos ? 0 : slash + 1) == std::string::npos;
}

// Cache filename for an image extracted out of the EPUB, keyed by the archive entry it came from.
//
// The entry path is the only thing that identifies these bytes. It is deliberately NOT the parse
// order: imageCounter used to serve that role, but buildCellImage() bails before incrementing it
// when an image's dimensions cannot be resolved, and dimension resolution depends on images.bin
// filling in over time -- so the same document could number its images differently between runs
// and hand a block the file belonging to a different image. Hashing the entry cannot drift.
//
// The extension is the entry name's, or .img when the name has none. The decoder goes by the bytes
// (ImageBlock::render), but the pixel-cache names are cut at the last dot: with none in the file
// name the cut would land on the one in /.crosspoint, and every such image would share one .pxc.
std::string imageCachePathFor(const std::string& imageBasePath, const std::string& resolvedPath) {
  std::string ext = ".img";
  if (!hasNoFileExtension(resolvedPath)) ext = resolvedPath.substr(resolvedPath.rfind('.'));
  char hash[17];
  snprintf(hash, sizeof(hash), "%016llx", static_cast<unsigned long long>(HashUtils::fnvHash64(resolvedPath)));
  return imageBasePath + hash + ext;
}

// Whether an image reference is worth resolving. A known extension goes by its name, as before; a
// name without one is let through and judged by its bytes when its dimensions are read (the image
// manifest and the ZIP header read both sniff the format, and neither answers for an unknown one),
// so a non-image still ends as alt text. A name with some other extension (.svg, .webp) is still
// turned away by name, without a ZIP read.
// Based on crosspoint-reader PR #2386 (artwen, @artwem).
bool isImageCandidate(const std::string& resolvedPath) {
  return hasNoFileExtension(resolvedPath) || ImageDecoderFactory::isFormatSupported(resolvedPath);
}

// The size a tag's width and height give its picture: nothing unless it has both.
ImageDimensions declaredSize(const int width, const int height) {
  if (width <= 0 || height <= 0) return {0, 0};
  return {static_cast<int16_t>(std::min<int>(width, INT16_MAX)),
          static_cast<int16_t>(std::min<int>(height, INT16_MAX))};
}
}  // namespace

const char* const HEADER_TAGS[] = {"h1", "h2", "h3", "h4", "h5", "h6"};
constexpr int NUM_HEADER_TAGS = sizeof(HEADER_TAGS) / sizeof(HEADER_TAGS[0]);

// Size thresholds (bytes of XHTML) controlling indexing popup behavior.
// Each progress callback costs ~640ms of e-ink refresh, so we trade granularity off
// against indexing time based on expected duration.
//   < 15KB:  no popup at all - indexing finishes faster than the popup would draw
//   < 30KB:  popup only (one refresh up-front, no mid-parse updates)
//   < 80KB:  popup + one heartbeat at 50%
//   >= 80KB: popup + ticks at 25/50/75%
constexpr size_t MIN_SIZE_FOR_POPUP = 15 * 1024;
constexpr size_t SIZE_FOR_PROGRESS_HEARTBEAT = 30 * 1024;
constexpr size_t SIZE_FOR_PROGRESS_FINE = 80 * 1024;
constexpr size_t MIN_FREE_HEAP_FOR_INDEXING_POPUP = 32 * 1024;
constexpr size_t MIN_CONTIG_HEAP_FOR_INDEXING_POPUP = 12 * 1024;

constexpr size_t PARSE_BUFFER_SIZE = 1024;

// The ids recorded per chapter, for contents entries, notes and cross references. They go to the card as they come
// (setMarkSpillPath), so their number costs no memory; the bound is the map's count, a uint16_t, shared with the
// span ids below. An encyclopedia or a notes file in one document has thousands. An id takes about 14 bytes of the
// chapter's file, and a jump reads those before its own through a window (AnchorRecords.h). TOC anchors bypass this.
constexpr size_t MAX_ANCHORS_PER_CHAPTER = 32767;
// Ids on <span> recorded per chapter, on top of MAX_ANCHORS_PER_CHAPTER (takeId): books put note targets on
// them (FB2 conversions wrap every note in one). Counted apart, so that a converter that tags every run of text with
// one takes no place from the ids of the other elements.
constexpr size_t MAX_SPAN_ANCHORS_PER_CHAPTER = 32767;
// Write buffer for the marks (writeMark): about twenty of them go to the card at a time.
constexpr size_t MARK_SPILL_BUFFER_BYTES = 512;

// Image extraction is now deferred to render time (ImageBlock::ensureExtracted).
// No heap guard needed at parse time — only a ZIP header read (~4 KB buffer on stack in
// getDimensionsFromZipEntry) happens during createSectionFile.

#ifndef EHP_TEXT_LAYOUT_SOFT_MIN_FREE_HEAP
#define EHP_TEXT_LAYOUT_SOFT_MIN_FREE_HEAP (18 * 1024)
#endif

#ifndef EHP_TEXT_LAYOUT_SOFT_MIN_MAX_ALLOC
#define EHP_TEXT_LAYOUT_SOFT_MIN_MAX_ALLOC (12 * 1024)
#endif

#ifndef EHP_TEXT_LAYOUT_HARD_MIN_FREE_HEAP
#define EHP_TEXT_LAYOUT_HARD_MIN_FREE_HEAP (9 * 1024)
#endif
// A shaped store stops growing above this floor, so shaping degrades before the parse aborts (HeapGrowth.h).
static_assert(heap_growth::kShapedFreeFloor > EHP_TEXT_LAYOUT_HARD_MIN_FREE_HEAP,
              "the shaped store's floor must stay above the parse's hard floor");

#ifndef EHP_TEXT_LAYOUT_HARD_MIN_MAX_ALLOC
#define EHP_TEXT_LAYOUT_HARD_MIN_MAX_ALLOC (6 * 1024)
#endif

// The hard contiguous floor for a build whose line bytes live in the build arena (setBuildArena):
// there the largest heap request phase (b) makes of every paragraph is the word vector of a 97-word
// block (the long-block split bound), 97 * sizeof(std::string) = 2,328 B, or 2,712 B once a split
// word has grown it by 16 entries. A longer block's asks first (ParsedText::reserveWords,
// reserveSplitRemainder). The 6 KB floor above was sized when every
// line's TextBlock bytes came from the heap too; keeping it for arena builds aborted Strange
// Pictures' Chapter 3 at page 146 with 3,956 B contiguous and 14 KB free (device run 10), and
// the released rebuild that followed is what fragments the heap for the rest of the session.
// Bionic reading makes two tokens of most words, more of one with punctuation inside, so it keeps a
// higher floor: room for 2 * 97 entries. More than that asks first (applyBionicReadingTransform).
#ifndef EHP_TEXT_LAYOUT_HARD_MIN_MAX_ALLOC_ARENA
#define EHP_TEXT_LAYOUT_HARD_MIN_MAX_ALLOC_ARENA (3584)
#endif
#ifndef EHP_TEXT_LAYOUT_HARD_MIN_MAX_ALLOC_ARENA_BIONIC
#define EHP_TEXT_LAYOUT_HARD_MIN_MAX_ALLOC_ARENA_BIONIC (5 * 1024)
#endif

// Reading an image header straight out of the ZIP
// (ImageDecoderFactory::getDimensionsFromZipEntry) — the only allocation in image handling big
// enough to be worth gating, see the image branch in startElement.
//
// 40/34 KB -> 16/8 KB. The old numbers were sized for a ~32 KB inflate ring that this path no
// longer takes: ZipFile::readBytesFromStat now sizes the ring to the bytes actually wanted
// (see the comment there, and its own device measurement), which for a 4 KB header read is a
// 4 KB ring. The gate was never retuned with it, so it went on demanding three times what the
// operation costs.
//
// That was not merely conservative. A refusal drops the image to alt text, and the section is
// then CACHED that way under an unchanged property hash — nothing ever rebuilds it. Background-B
// builds with the framebuffer borrowed, which is exactly when the largest free block is small,
// so on X4 the old gate refused at 50168 free / 30708 contig and baked a missing image into a
// chapter permanently. What the read actually needs: a 4 KB header buffer, a 512 B read buffer,
// a ring of up to 4 KB, and (unprimed) a 4 KB EOCD scan window — ~13 KB total, largest single
// block 4 KB. 16/8 covers that with room to spare and is reachable from a borrowed-buffer build.
#ifndef EHP_IMAGE_HEADER_MIN_FREE_HEAP
#define EHP_IMAGE_HEADER_MIN_FREE_HEAP (16 * 1024)
#endif
#ifndef EHP_IMAGE_HEADER_MIN_MAX_ALLOC
#define EHP_IMAGE_HEADER_MIN_MAX_ALLOC (8 * 1024)
#endif
constexpr size_t MIN_FREE_HEAP_FOR_IMAGE_HEADER = EHP_IMAGE_HEADER_MIN_FREE_HEAP;
constexpr size_t MIN_MAX_ALLOC_FOR_IMAGE_HEADER = EHP_IMAGE_HEADER_MIN_MAX_ALLOC;

// Largest-free-block readings land a few bytes UNDER the round number -- the allocator's own
// bookkeeping, documented at ensureHeapForTextLayout below. Any contiguous threshold that DROPS
// CONTENT when it is missed subtracts this, so a block genuinely of the required size is never
// read as short. Thresholds that only warn do not need it.
constexpr uint32_t LARGEST_FREE_BLOCK_SLACK = 16;

constexpr size_t MIN_FREE_HEAP_FOR_TEXT_LAYOUT = EHP_TEXT_LAYOUT_SOFT_MIN_FREE_HEAP;
constexpr size_t MIN_MAX_ALLOC_FOR_TEXT_LAYOUT = EHP_TEXT_LAYOUT_SOFT_MIN_MAX_ALLOC;
constexpr size_t MIN_FREE_HEAP_FOR_TEXT_LAYOUT_HARD = EHP_TEXT_LAYOUT_HARD_MIN_FREE_HEAP;
constexpr size_t MIN_MAX_ALLOC_FOR_TEXT_LAYOUT_HARD = EHP_TEXT_LAYOUT_HARD_MIN_MAX_ALLOC;
constexpr size_t MIN_MAX_ALLOC_FOR_TEXT_LAYOUT_HARD_ARENA = EHP_TEXT_LAYOUT_HARD_MIN_MAX_ALLOC_ARENA;
constexpr size_t MIN_MAX_ALLOC_FOR_TEXT_LAYOUT_HARD_ARENA_BIONIC = EHP_TEXT_LAYOUT_HARD_MIN_MAX_ALLOC_ARENA_BIONIC;

// heapAllowsTableRowLayout() guards the row-layout allocations (cell wrapping allocates
// TextBlock vectors). It deliberately reuses the TEXT LAYOUT thresholds above rather than
// carrying its own: a bespoke
// 20 KB free-only floor used to live here, which was wrong twice over. It ignored
// getMaxAllocHeap(), unlike every other gate in this file, while the allocations it guards are
// contiguous ones and contiguous runs far below free on this device (a device trace of this
// chapter: free=41244 contig=20468). And 20 KB free was STRICTER than the gate on paragraph
// layout, which is strictly more work -- ensureHeapForTextLayout lays out at 18 KB/12 KB and
// keeps going in degraded mode down to 9 KB/6 KB. Under pressure that inversion sacrificed the
// table on a page while never losing a word of the prose beside it, which is exactly how
// appendix-b of Roosevelt's "Through the Brazilian Wilderness" lost its tables.
//
// Sampled ONLY here, immediately before the allocations. The old copy of this check at <td>
// open sampled while the paragraph machinery was at ITS peak (a full page of PageLines awaiting
// emit), so it read another subsystem's trough and degraded a row that could afford itself. The
// deterministic buffered-byte budget below is what bounds a row as it accumulates.

// Size bound on the buffered row (the gate that actually fires in time).
//
// A heap sample cannot bound a row that grows into the margin. This file used to take one at
// every <td> as well; it could not: X3 alice spine 2 opened its table at ~30 KB free, passed
// every per-cell check, and was at 9776 free / 5364 max alloc by the time </table> drained it as
// paragraphs -- 20 KB consumed in 61 ms with no switch. By construction a heap check only trips
// once enough memory is ALREADY committed to buffers that still have to be drained; on a
// fragmented session (contig 15860 instead of 27636) the same table hard-abort()ed instead of
// degrading. That per-<td> sample is gone; the pre-allocation one in commitPendingRow() remains.
//
// So bound the quantity we can actually measure as it accumulates -- attributed buffered bytes --
// instead of sampling the heap. Deterministic, book-independent, and it fires BEFORE the memory
// is committed. It can act at the next <td>, or with a cell still open via
// degradeRowAtOpenCell(), which is what a one-cell row needs.
#ifndef EHP_TABLE_BUFFER_BUDGET_BYTES
#define EHP_TABLE_BUFFER_BUDGET_BYTES (12 * 1024)
#endif
// Now a per-ROW budget: rows are laid out and freed at </tr>, so the table as a whole no longer
// accumulates. The budget stays because streaming bounds residency at table scope, not at row
// scope -- one row of 8 cells each holding the 189-word cell that caused the original X3 abort()
// is ~72 KB, and nothing else bounds it. Keeping the same number makes this strictly tighter than
// the whole-table budget it replaces, and it fires far more rarely.
constexpr size_t MAX_TABLE_ROW_BUFFER_BYTES = EHP_TABLE_BUFFER_BUDGET_BYTES;

// Attributed cost of one buffered token: the std::string header in ParsedText::words (24 B under
// 32-bit libstdc++) plus the four parallel per-token vectors (wordStyles, wordBoundaries, wordSizes,
// wordVisibleOffsets: 8 B), 32 B in all, and half again for the growth headroom the vectors carry on
// average (they double when full). Deliberately a fixed constant rather than sizeof(std::string) so
// host goldens and device builds make the SAME switch decision -- a host-derived width (32 B) would
// charge more per token and trip earlier than the device. A CJK word is one token per character,
// and each is charged.
constexpr size_t TABLE_BUFFER_BYTES_PER_WORD = 48;
// Words past the SSO capacity additionally allocate their own heap block.
constexpr size_t TABLE_BUFFER_SSO_CAPACITY = 15;
// One buffered cell: BufferedTableCell (its picture list, colSpan/isHeader, the owning
// pointer) plus the heap-allocated ParsedText and its five empty vectors.
constexpr size_t TABLE_BUFFER_BYTES_PER_CELL = 128;
// One picture of a cell: its CellPicture (two std::string, a size and a link, 56 B on the device) and a part of the
// list's growth headroom. A path or a name past the strings' own room is charged beside it.
constexpr size_t TABLE_BUFFER_BYTES_PER_PICTURE = 80;

// The separate 96-word bound on a single cell is gone. It existed only because the old whole-table
// budget could not act with a cell open, so a one-cell table -- X3 alice spine 2's
// <table class="rabbithole">, ONE row, ONE cell, 189 words / 9200 attributed bytes -- had no next
// <td> at which to switch, and buffered to the hard floor. The row budget is charged per word and
// acts with a cell open via degradeRowAtOpenCell(), so it covers that case directly.

// "caption" belongs here even though it only ever appears inside a <table>: it is a block in
// its own right, and without block treatment its text joins whatever inline context preceded
// the table instead of getting its own style, spacing and font-size normalization.
//
// The rest are HTML's other block elements, as ChapterXPathIndexerInternal's isBlockTag() knows them. Left off this
// list an element is inline text: nothing ended a word at </dt>, so <dt>Term</dt><dd>Meaning</dd> was the one word
// "TermMeaning", and <center>* * *</center> joined the paragraph before it. Each can hold text as well as blocks, so
// each is a <div> here, in INSET_CONTAINER_TAGS too.
const char* const BLOCK_TAGS[] = {"p",       "li",      "div",      "br",     "blockquote", "pre",
                                  "caption", "dl",      "dt",       "dd",     "figure",     "figcaption",
                                  "center",  "address", "header",   "footer", "nav",        "hgroup",
                                  "details", "summary", "fieldset", "legend", "form"};
constexpr int NUM_BLOCK_TAGS = sizeof(BLOCK_TAGS) / sizeof(BLOCK_TAGS[0]);

// Elements whose background picture becomes a picture of its own (noteBackgroundImage). Containers
// only: on body/html a background is a page texture, on li/span/a a bullet, an icon or an ornament.
const char* const BACKGROUND_PICTURE_TAGS[] = {"div",   "p",          "table",   "section", "figure",
                                               "aside", "blockquote", "article", "center"};
constexpr int NUM_BACKGROUND_PICTURE_TAGS = sizeof(BACKGROUND_PICTURE_TAGS) / sizeof(BACKGROUND_PICTURE_TAGS[0]);
// A smaller background picture is decoration -- a flourish, a rule, a corner -- not an illustration.
constexpr uint16_t MIN_BACKGROUND_PICTURE_SIDE = 96;
// Background scopes open at once; a deeper one is ignored rather than tracked.
constexpr size_t MAX_BACKGROUND_PICTURE_SCOPES = 4;

// Elements whose own horizontal inset also applies to the blocks nested inside them
// (blockInsetStack_). Everything that can hold another block belongs here, plus <p>/<li>/<pre>,
// whose <br>-separated lines each become a block of their own and must keep the inset of the
// paragraph they belong to. <ul>/<ol> are how a list's items get their indent: in CSS an item
// starts at the list's content edge, and its own margin-left only adds to that.
const char* const INSET_CONTAINER_TAGS[] = {"div",    "blockquote", "section", "article",  "aside",  "main",   "p",
                                            "li",     "pre",        "ul",      "ol",       "dl",     "dt",     "dd",
                                            "figure", "figcaption", "center",  "address",  "header", "footer", "nav",
                                            "hgroup", "details",    "summary", "fieldset", "legend", "form"};
constexpr int NUM_INSET_CONTAINER_TAGS = sizeof(INSET_CONTAINER_TAGS) / sizeof(INSET_CONTAINER_TAGS[0]);

// A list's padding-left when the book states none -- the stand-in for the browser default
// `padding-inline-start: 40px`, which is what indents an unstyled list. Nested lists each add it.
// A list's default start padding, 1.5 em, in halves of an em.
constexpr int LIST_DEFAULT_PADDING_HALF_EMS = 3;

const char* const BOLD_TAGS[] = {"b", "strong"};
constexpr int NUM_BOLD_TAGS = sizeof(BOLD_TAGS) / sizeof(BOLD_TAGS[0]);

const char* const ITALIC_TAGS[] = {"i", "em"};
constexpr int NUM_ITALIC_TAGS = sizeof(ITALIC_TAGS) / sizeof(ITALIC_TAGS[0]);

const char* const UNDERLINE_TAGS[] = {"u", "ins"};
constexpr int NUM_UNDERLINE_TAGS = sizeof(UNDERLINE_TAGS) / sizeof(UNDERLINE_TAGS[0]);

const char* const STRIKETHROUGH_TAGS[] = {"s", "del", "strike"};
constexpr int NUM_STRIKETHROUGH_TAGS = sizeof(STRIKETHROUGH_TAGS) / sizeof(STRIKETHROUGH_TAGS[0]);

const char* const IMAGE_TAGS[] = {"img", "image"};
constexpr int NUM_IMAGE_TAGS = sizeof(IMAGE_TAGS) / sizeof(IMAGE_TAGS[0]);

// Inline formatting: the text on both sides of one of these elements' tags is in one inline
// formatting context. CSS removes a segment break only between two CJK characters inside one inline
// formatting context; a block boundary or an element the parser does not lay out inline (<br>,
// <img>, table parts, <li>, <dt>, <dd>, <div>, <section>, <figure>, ...) is a word boundary, so
// every element not listed here ends the CJK segment (endCjkSegment) at its start and its end.
const char* const INLINE_FORMATTING_TAGS[] = {
    "span",    "a",     "b",    "strong", "i",   "em",   "u",   "ins", "s",    "del", "strike", "sup",
    "sub",     "small", "big",  "ruby",   "rb",  "rt",   "rp",  "rtc", "font", "q",   "cite",   "abbr",
    "acronym", "code",  "mark", "dfn",    "kbd", "samp", "var", "tt",  "bdi",  "bdo", "time",   "data"};
constexpr int NUM_INLINE_FORMATTING_TAGS = sizeof(INLINE_FORMATTING_TAGS) / sizeof(INLINE_FORMATTING_TAGS[0]);

bool isWhitespace(const char c) { return c == ' ' || c == '\r' || c == '\n' || c == '\t'; }

// A CJK run has no spaces to end its words, so consumeText flushes it, glued to the next chunk,
// before the CJK codepoint that would take its count past this many tokens. Counted: each CJK
// codepoint, and each run of non-CJK characters (digits, Latin) between them at its first character,
// since CjkLineBreak splits every such run from the CJK around it. One flush then adds about this
// many tokens, and a paragraph's word lists stay within their 128-entry steady state (96 tokens
// before a mid-block layout, plus one flush); a 200-byte flush would add up to 66 and double them to
// 256 entries, a 6 KB block.
constexpr int kCjkRunCodepoints = 32;

// The codepoint whose first byte is s[0], or 0 when its sequence runs past the `avail` bytes in hand. characterData
// hands consumeText whole sequences (cutSequenceTail), so that is malformed text: a lead byte with its sequence
// missing.
static uint32_t codepointAt(const char* s, const int avail) {
  const auto lead = static_cast<uint8_t>(s[0]);
  const int length = lead < 0x80 ? 1 : lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : 2;
  if (length > avail) return 0;
  const auto* p = reinterpret_cast<const unsigned char*>(s);
  return utf8NextCodepoint(&p);
}

// The bytes at the end of the `len` bytes at s that start a UTF-8 sequence cut off there (1 to 3), or 0 when the last
// sequence is whole, or when no lead byte starts it (malformed text goes on as it came).
static int cutSequenceTail(const char* s, const int len) {
  for (int back = 1; back <= 3 && back <= len; ++back) {
    const auto byte = static_cast<uint8_t>(s[len - back]);
    if ((byte & 0xC0) == 0x80) continue;  // a continuation byte: its lead is further back
    return byte >= 0xC0 && utf8CodepointLen(byte) > back ? back : 0;
  }
  return 0;
}

// The first and the last codepoint of the `len` bytes at s, which end on a sequence boundary, past the controls that
// count nowhere (BidiLine::isUncountedControl) at either end; 0 when there is none. The parse-time reads of a word's
// edges see what they saw when the parser dropped those controls: a pass that needs no bidi drops them still.
static uint32_t firstCodepointOf(const char* s, const int len) {
  for (int at = 0; at < len; at += utf8CodepointLen(static_cast<uint8_t>(s[at]))) {
    const uint32_t cp = codepointAt(s + at, len - at);
    if (!BidiLine::isUncountedControl(cp)) return cp;
  }
  return 0;
}

static uint32_t lastCodepointOf(const char* s, int len) {
  while (len > 0) {
    int i = len - 1;
    for (int back = 0; back < 3 && i > 0 && (static_cast<uint8_t>(s[i]) & 0xC0) == 0x80; ++back) --i;
    const auto* p = reinterpret_cast<const unsigned char*>(s + i);
    const uint32_t cp = utf8NextCodepoint(&p);
    if (!BidiLine::isUncountedControl(cp)) return cp;
    len = i;
  }
  return 0;
}

// An upper bound on the tokens ParsedText::addWord makes of `word`: its codepoint count when it has a
// CJK codepoint (CjkLineBreak splits it at most between every two), 0 when it has none (one token).
static size_t cjkTokenBound(const char* word) {
  size_t codepoints = 0;
  bool cjk = false;
  const auto* p = reinterpret_cast<const unsigned char*>(word);
  while (*p) {
    const uint32_t cp = utf8NextCodepoint(&p);
    if (cp == 0) break;
    if (utf8IsCjkBreakable(cp)) cjk = true;
    ++codepoints;
  }
  return cjk ? codepoints : 0;
}

// Punctuation that goes with the letter after it into a ::first-letter (CSS Pseudo-Elements 4, 3.2): an opening quote
// or bracket, the Spanish ¡ and ¿, and the other ASCII punctuation.
static bool leadsFirstLetter(const uint32_t cp) {
  switch (cp) {
    case 0x00A1:  // ¡
    case 0x00AB:  // «
    case 0x00BB:  // »
    case 0x00BF:  // ¿
    case 0x201A:  // ‚
    case 0x201E:  // „
    case 0x2039:  // ‹
    case 0x203A:  // ›
      return true;
    default:
      break;
  }
  return (cp < 0x80 && std::ispunct(static_cast<int>(cp)) != 0) || (cp >= 0x2018 && cp <= 0x201F);
}

// Whether a text that starts with `cp` starts with a quotation mark of any language: not the apostrophe's ' and U+2019,
// which start words.
static bool opensQuotation(const uint32_t cp) {
  switch (cp) {
    case '"':
    case 0x00AB:  // «
    case 0x00BB:  // »
    case 0x2018:  // ‘
    case 0x201A:  // ‚
    case 0x201C:  // “
    case 0x201D:  // ”
    case 0x201E:  // „
    case 0x201F:  // ‟
    case 0x2039:  // ‹
    case 0x203A:  // ›
    case 0x300C:  // 「
    case 0x300E:  // 『
    case 0xFF02:  // ＂
      return true;
    default:
      return false;
  }
}

static bool closesQuotation(const uint32_t cp) {
  return cp == 0x2019 || cp == 0x300D || cp == 0x300F || (opensQuotation(cp) && cp != 0x300C && cp != 0x300E);
}

// Quotation marks. In CJK text they are CJK punctuation, so a source line break between one and
// unspaced CJK text vanishes as one between two CJK characters does (cjkSegmentBreakPending_). With a
// quote on both sides, or Latin on either, the line break stays a space.
static bool isQuotationMark(const uint32_t cp) {
  switch (cp) {
    case '"':
    case '\'':
    case 0x2018:  // ‘
    case 0x2019:  // ’
    case 0x201C:  // “
    case 0x201D:  // ”
    case 0xFF02:  // ＂
    case 0xFF07:  // ＇
      return true;
    default:
      return false;
  }
}

// Reads an attribute that holds a whole number, as HTML does: digits after an optional sign, whatever follows them.
// False, and `out` as it was, without one or past nine digits.
bool readIntAttribute(const char* value, int& out) {
  if (value == nullptr) return false;
  char* end = nullptr;
  const long number = strtol(value, &end, 10);
  if (end == value || number < -999999999L || number > 999999999L) return false;
  out = static_cast<int>(number);
  return true;
}

// The style an <ol type> asks for; numbers without one.
CssListStyle listStyleOfTypeAttribute(const char* type) {
  if (type == nullptr || type[0] == '\0' || type[1] != '\0') return CssListStyle::Decimal;
  switch (type[0]) {
    case 'a':
      return CssListStyle::LowerAlpha;
    case 'A':
      return CssListStyle::UpperAlpha;
    case 'i':
      return CssListStyle::LowerRoman;
    case 'I':
      return CssListStyle::UpperRoman;
    default:
      return CssListStyle::Decimal;
  }
}

// Writes `number` in letters (1 a, 26 z, 27 aa) from `first`, 'a' or 'A', and a full stop. `number` is above 0.
void formatLetters(char* out, const size_t size, const char first, int number) {
  char letters[8];  // seven letters go past a counter's nine digits
  size_t at = sizeof(letters);
  letters[--at] = '\0';
  for (; number > 0 && at > 0; number = (number - 1) / 26) letters[--at] = static_cast<char>(first + (number - 1) % 26);
  snprintf(out, size, "%s.", letters + at);
}

// Writes `number`, 1 to 3999, in Roman numerals and a full stop.
void formatRoman(char* out, const size_t size, const bool upper, int number) {
  struct Numeral {
    uint16_t value;
    char letters[3];
  };
  static constexpr Numeral kNumerals[] = {{1000, "m"}, {900, "cm"}, {500, "d"}, {400, "cd"}, {100, "c"},
                                          {90, "xc"},  {50, "l"},   {40, "xl"}, {10, "x"},   {9, "ix"},
                                          {5, "v"},    {4, "iv"},   {1, "i"}};
  size_t at = 0;
  for (const Numeral& numeral : kNumerals) {
    for (; number >= numeral.value; number -= numeral.value) {
      for (const char* c = numeral.letters; *c != '\0' && at + 2 < size; ++c) {
        out[at++] = upper ? static_cast<char>(*c - 'a' + 'A') : *c;
      }
    }
  }
  out[at++] = '.';
  out[at] = '\0';
}

// The marker of the item numbered `number`; empty for none. A number that letters or Roman numerals cannot write is
// written in digits, as CSS has it.
void formatListMarker(char* out, const size_t size, const CssListStyle style, const int number) {
  switch (style) {
    case CssListStyle::None:
      out[0] = '\0';
      return;
    case CssListStyle::Disc:
      snprintf(out, size, "\xe2\x80\xa2");
      return;
    case CssListStyle::LowerAlpha:
    case CssListStyle::UpperAlpha:
      if (number < 1) break;
      return formatLetters(out, size, style == CssListStyle::UpperAlpha ? 'A' : 'a', number);
    case CssListStyle::LowerRoman:
    case CssListStyle::UpperRoman:
      if (number < 1 || number > 3999) break;
      return formatRoman(out, size, style == CssListStyle::UpperRoman, number);
    case CssListStyle::Decimal:
      break;
  }
  snprintf(out, size, "%d.", number);
}

// Length in bytes of the Default_Ignorable UTF-8 sequence starting at s[i], or 0 if there
// isn't one. They encode as 2 bytes (U+034F, U+061C), 3 bytes, or, from U+E0000 on, 4 bytes that start F3 A0.
//
// A sequence that runs past `len` returns 0 rather than matching on a prefix. characterData hands
// consumeText whole sequences, so such a sequence is malformed text, and answering "not ignorable"
// is the safe direction: the bytes stay in the word buffer, as the U+00A0 / U+202F checks further
// down leave them too.
int defaultIgnorableLen(const char* s, const int i, const int len) {
  const auto b0 = static_cast<uint8_t>(s[i]);
  // All default-ignorables are >= U+034F, whose lead byte is 0xCD. Anything below that (ASCII,
  // Latin-1 supplement, Latin Extended-A) cannot be one, and that is nearly every byte here.
  if (b0 < 0xCD) return 0;

  if ((b0 & 0xE0) == 0xC0) {  // 2-byte form
    if (i + 1 >= len) return 0;
    const auto b1 = static_cast<uint8_t>(s[i + 1]);
    if ((b1 & 0xC0) != 0x80) return 0;
    const uint32_t cp = ((b0 & 0x1Fu) << 6) | (b1 & 0x3Fu);
    return utf8IsDefaultIgnorable(cp) ? 2 : 0;
  }

  if ((b0 & 0xF0) == 0xE0) {  // 3-byte form
    if (i + 2 >= len) return 0;
    const auto b1 = static_cast<uint8_t>(s[i + 1]);
    const auto b2 = static_cast<uint8_t>(s[i + 2]);
    if ((b1 & 0xC0) != 0x80 || (b2 & 0xC0) != 0x80) return 0;
    const uint32_t cp = ((b0 & 0x0Fu) << 12) | ((b1 & 0x3Fu) << 6) | (b2 & 0x3Fu);
    return utf8IsDefaultIgnorable(cp) ? 3 : 0;
  }

  // U+E0000-E0FFF, all of them ignorable: F3 A0 80 80 to F3 A0 BF BF.
  if (b0 == 0xF3 && i + 3 < len && static_cast<uint8_t>(s[i + 1]) == 0xA0 &&
      (static_cast<uint8_t>(s[i + 2]) & 0xC0) == 0x80 && (static_cast<uint8_t>(s[i + 3]) & 0xC0) == 0x80) {
    return 4;
  }

  return 0;
}

// Where in `s` the first character stands that is neither space nor ignorable; `len` if none does.
int firstShown(const char* s, const int len) {
  int at = 0;
  while (at < len) {
    const int ignorable = isWhitespace(s[at]) ? 1 : defaultIgnorableLen(s, at, len);
    if (ignorable <= 0) break;
    at += ignorable;
  }
  return at;
}

// Length in bytes of the bidi control that counts nowhere (BidiLine::isUncountedControl) starting at s[i], or 0 if
// there isn't one. Each is U+061C (D8 9C) or a 3-byte sequence led by E2; one that runs past `len` is not matched, as
// in defaultIgnorableLen. A literal isolate (U+2066-2069) is text.
static int uncountedControlLen(const char* s, const int i, const int len) {
  const auto b0 = static_cast<uint8_t>(s[i]);
  if (b0 != 0xE2 && b0 != 0xD8) return 0;
  return BidiLine::isUncountedControl(codepointAt(s + i, len - i)) ? (b0 == 0xE2 ? 3 : 2) : 0;
}

// Deviation 8: a lone ZWJ or ZWNJ stays in the text after a letter of a script the shaper reads it in (a half form, a
// chillu, a cluster kept apart, Persian's half-space ZWNJ, a Myanmar stack or medial the joiner steers); after anything
// else it is dropped with the other default-ignorables. The Indic blocks, the Arabic ones and the Myanmar ones.
static bool keepsJoinerAfter(const uint32_t cp) {
  return (cp >= 0x0900 && cp <= 0x0DFF) || arabic::takesJoiner(cp) || myanmar::isRunMember(cp);
}

// U+200C or U+200D when the 3 bytes at s[i] are one, else 0 (also when the sequence runs past `len`: characterData
// completes a split one before consumeText sees it).
static uint32_t joinerAt(const char* s, const int i, const int len) {
  if (static_cast<uint8_t>(s[i]) != 0xE2 || i + 2 >= len || static_cast<uint8_t>(s[i + 1]) != 0x80) return 0;
  const auto last = static_cast<uint8_t>(s[i + 2]);
  return last == 0x8C || last == 0x8D ? 0x2000u | (last & 0x3Fu) : 0;  // 0x8C is U+200C, 0x8D is U+200D
}

// The most bytes of controls held for one word: eight, as many as the line pass keeps open
// (BidiLine::kMaxOpenControls). A longer run is cut there, so a buffer of held controls always has room for the word.
// Only the closers of the markup's controls go in past it (closeBidiEdges).
constexpr int kMaxHeldControlBytes = 3 * BidiLine::kMaxOpenControls;

bool hasAttributeToken(const char* value, const char* token) {
  if (!value || !token) return false;
  const size_t tokenLen = strlen(token);
  const char* cursor = value;
  while (*cursor != '\0') {
    while (*cursor != '\0' && isWhitespace(*cursor)) ++cursor;
    const char* start = cursor;
    while (*cursor != '\0' && !isWhitespace(*cursor)) ++cursor;
    if (static_cast<size_t>(cursor - start) == tokenLen && strncmp(start, token, tokenLen) == 0) return true;
  }
  return false;
}

bool isBlank(const std::string& text) {
  return VisibleText::visibleBytes(text.data(), static_cast<int>(text.size())) == 0;
}

// given the start and end of a tag, check to see if it matches a known tag
bool matches(const char* tag_name, const char* const possible_tags[], const int possible_tag_count) {
  for (int i = 0; i < possible_tag_count; i++) {
    if (strcmp(tag_name, possible_tags[i]) == 0) {
      return true;
    }
  }
  return false;
}

const char* getAttribute(const char** atts, const char* attrName) {
  if (!atts) return nullptr;
  for (int i = 0; atts[i]; i += 2) {
    if (strcmp(atts[i], attrName) == 0) return atts[i + 1];
  }
  return nullptr;
}

std::string ChapterHtmlSlimParser::abbreviateInlineFootnote(const char* text) const {
  if (!text || *text == '\0') return {};
  const int maxAdvance = static_cast<int>(viewportWidth) * 2;
  // The note is set in the text around it: with the reader's spacing, where there is some.
  const int8_t letters = textSpacing_.letterHundredths;
  const int spaceAdvance = textSpacing_.isDefault()
                               ? renderer.getSpaceWidth(fontId)
                               : spacedGap(renderer, fontId, TextScale(), textSpacing_,
                                           renderer.spaceGlyphAdvanceFP(fontId, EpdFontFamily::REGULAR), true);
  int usedAdvance = 0;
  std::string result;
  const char* cursor = text;
  while (*cursor != '\0') {
    while (*cursor == ' ') ++cursor;
    if (*cursor == '\0') break;
    const char* wordStart = cursor;
    while (*cursor != '\0' && *cursor != ' ') ++cursor;
    const std::string previewWord(wordStart, static_cast<size_t>(cursor - wordStart));
    const int wordAdvance =
        TextBlock::horizontalWidth(renderer, fontId, previewWord.c_str(), EpdFontFamily::REGULAR, TextScale(), letters);
    const int separatorAdvance = result.empty() ? 0 : spaceAdvance;
    if (!result.empty() && usedAdvance + separatorAdvance + wordAdvance > maxAdvance) {
      result += "...";
      break;
    }
    if (!result.empty()) result += ' ';
    result += previewWord;
    usedAdvance += separatorAdvance + wordAdvance;
  }
  return result;
}

bool isInternalEpubLink(const char* href) {
  if (!href || href[0] == '\0') return false;
  if (strncmp(href, "http://", 7) == 0 || strncmp(href, "https://", 8) == 0) return false;
  if (strncmp(href, "mailto:", 7) == 0) return false;
  if (strncmp(href, "ftp://", 6) == 0) return false;
  if (strncmp(href, "tel:", 4) == 0) return false;
  if (strncmp(href, "javascript:", 11) == 0) return false;
  return true;
}

bool isHeaderOrBlock(const char* name) {
  return matches(name, HEADER_TAGS, NUM_HEADER_TAGS) || matches(name, BLOCK_TAGS, NUM_BLOCK_TAGS);
}

// HTML's align on a table's row or cell, under the author's CSS. Markup, as dir is, so it holds with the book's CSS
// off; a Markdown table's columns are aligned by it. Null: the element has none.
void applyHtmlCellAlign(CssStyle& style, const char* name, const char* align) {
  if (align == nullptr || style.hasTextAlign()) return;
  if (strcmp(name, "td") != 0 && strcmp(name, "th") != 0 && strcmp(name, "tr") != 0) return;
  if (strcasecmp(align, "right") == 0) {
    style.textAlign = CssTextAlign::Right;
  } else if (strcasecmp(align, "center") == 0) {
    style.textAlign = CssTextAlign::Center;
  } else if (strcasecmp(align, "left") == 0) {
    style.textAlign = CssTextAlign::Left;
  } else if (strcasecmp(align, "justify") == 0) {
    style.textAlign = CssTextAlign::Justify;
  } else {
    return;
  }
  style.defined.textAlign = 1;
}

// A block whose start or end ends the paragraph of a table's cell (ChapterHtmlSlimParser::endCellParagraph). Not a
// <br>, which ends only a line, nor a <caption>, which a nested table opens as a cell of its own.
bool endsCellParagraph(const char* name) {
  return isHeaderOrBlock(name) && strcmp(name, "br") != 0 && strcmp(name, "caption") != 0;
}

// Returns true if the HTML element is a purely inline wrapper whose ids are mostly not
// navigation targets. Reading-system converters (Kobo KePub, Calibre, etc.) frequently inject
// thousands of such IDs for progress tracking or internal bookkeeping -- but some books do put
// their note targets on one, so these ids are recorded under a budget of their own
// (ChapterHtmlSlimParser::takeId) rather than dropped.
// Block-level, sectioning, and structural elements are always considered navigable.
bool isNonNavigableInlineElement(const char* name) { return strcmp(name, "span") == 0; }

// Whether a reader would see the page as blank: it holds no more than lines of no-break spaces, the spacer paragraphs
// (<p>&nbsp;</p>) that word processors set above a heading. Such a space is a word " " of its own.
bool showsNothing(const Page& page) {
  return std::all_of(page.elements.begin(), page.elements.end(), [](const auto& element) {
    if (element->getTag() != TAG_PageLine) return false;
    const TextBlock* const line = static_cast<const PageLine&>(*element).getBlock();
    if (!line || line->hasAnnotations()) return false;
    for (uint16_t i = 0; i < line->wordCount(); ++i) {
      if (strcmp(line->wordText(i), " ") != 0) return false;
      if ((line->wordStyle(i) & (EpdFontFamily::UNDERLINE | EpdFontFamily::STRIKETHROUGH)) != 0) return false;
    }
    return true;
  });
}

bool isTableStructuralTag(const char* name) {
  return strcmp(name, "table") == 0 || strcmp(name, "tr") == 0 || strcmp(name, "td") == 0 || strcmp(name, "th") == 0;
}

// Of a table, and holds only other parts of it (ChapterHtmlSlimParser::betweenTableParts).
bool holdsTableParts(const char* name) {
  if (name[0] == 'c') return strcmp(name, "colgroup") == 0;
  return name[0] == 't' && (strcmp(name, "table") == 0 || strcmp(name, "tr") == 0 || strcmp(name, "tbody") == 0 ||
                            strcmp(name, "thead") == 0 || strcmp(name, "tfoot") == 0);
}

std::string buildTextBlockPreview(const TextBlock* line, const size_t maxLen = 120) {
  if (!line) {
    return {};
  }

  std::string preview;
  const uint16_t wordCount = line->wordCount();
  for (uint16_t i = 0; i < wordCount; ++i) {
    if (i > 0) {
      preview.push_back(' ');
    }
    preview += line->wordText(i);
    if (preview.size() >= maxLen) {
      preview.resize(maxLen);
      preview += "...";
      break;
    }
  }
  return preview;
}

// Calibre sometimes injects empty <p style="margin:0; border:0; height:0">...</p>
// spacers inside running prose. Keep them as paragraph boundaries, but ignore
// their inner text payload (usually NBSP) to avoid no-break-space glue artifacts.
bool isZeroHeightSpacerParagraph(const char* name, const std::string& styleAttr) {
  if (strcmp(name, "p") != 0 || styleAttr.empty()) {
    return false;
  }

  std::string normalized;
  normalized.reserve(styleAttr.size());
  for (const char ch : styleAttr) {
    if (!isWhitespace(ch)) {
      normalized.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
  }

  const bool hasZeroHeight = normalized.find("height:0") != std::string::npos;
  const bool hasZeroMargin = normalized.find("margin:0") != std::string::npos;
  const bool hasZeroBorder = normalized.find("border:0") != std::string::npos;
  return hasZeroHeight && hasZeroMargin && hasZeroBorder;
}

namespace {
// Half-width, in percent, of the "this is really body text" band around 100%.
// Wide when font-size normalization is on (publisher near-body sizing snaps to native
// glyphs), otherwise a tight float-rounding cleanup. Shared by the per-word channel
// (updateEffectiveInlineStyle) and the block channel (normalizeFontSizeForElement) so a
// publisher's near-body size is treated the same whichever one it arrives on.
constexpr int nearBodyDeadZonePct(const bool normalizationEnabled) { return normalizationEnabled ? 10 : 3; }
}  // namespace

// Update effective bold/italic/underline from the style stack. Blocks are on it too
// (pushBlockStyleEntry), so a block's emphasis reaches the blocks nested inside it.
void ChapterHtmlSlimParser::updateEffectiveInlineStyle() {
  effectiveBold = false;
  effectiveItalic = false;
  effectiveUnderline = false;
  effectiveStrikethrough = false;
  effectiveSup = false;
  effectiveSub = false;
  effectiveSmallCaps = false;
  effectiveTextEmphasis_ = 0;
  effectiveTextCombine_ = 0;
  effectiveCode_ = false;
  effectiveInlineMarginLeft = 0;
  effectiveFontFamily_ = 0;
  // Inline font-size composes multiplicatively through the stack (em is relative to
  // the parent element); the block's own font-size lives in BlockStyle, so 100 here
  // means "the block size". Tracked in integer percent to match the per-word channel.
  int sizePct = 100;
  effectiveSizeFromRoot_ = false;
  // A body-relative size (rem, px, pt) starts over from the body: it is put relative to the
  // block's own size rather than multiplied in, so nested rem or px spans do not compound.
  // A block whose own size is body-relative ignores the sizes of the elements it sits in, too.
  const int blockPct = currentBlockSizePct();
  const int blockSizeFromDepth = currentBlockSizeFromRoot_ ? currentBlockOwnerDepth_ : -1;

  // Apply inline style stack in order
  for (const auto& entry : inlineStyleStack) {
    if (entry.hasBold) {
      effectiveBold = entry.bold;
    }
    if (entry.hasItalic) {
      effectiveItalic = entry.italic;
    }
    if (entry.hasUnderline) {
      effectiveUnderline = entry.underline;
    }
    if (entry.hasStrikethrough) {
      effectiveStrikethrough = entry.strikethrough;
    }
    if (entry.hasSup) {
      effectiveSup = entry.sup;
      if (entry.sup) effectiveSub = false;
    }
    if (entry.hasSub) {
      effectiveSub = entry.sub;
      if (entry.sub) effectiveSup = false;
    }
    if (entry.hasSmallCaps) {
      effectiveSmallCaps = entry.smallCaps;
    }
    if (entry.hasTextEmphasis) {
      effectiveTextEmphasis_ = entry.textEmphasis;
    }
    if (entry.hasTextCombine) {
      effectiveTextCombine_ = entry.textCombine;
    }
    if (entry.code) effectiveCode_ = true;
    if (entry.hasMarginLeft) {
      effectiveInlineMarginLeft = entry.marginLeftPx;
    }
    if (entry.hasFontFamily) effectiveFontFamily_ = entry.fontFamily;
    if (entry.hasFontSize && entry.depth >= blockSizeFromDepth) {
      sizePct = entry.fontSizeFromRoot ? (entry.fontSizePct * 100 + blockPct / 2) / blockPct
                                       : sizePct * entry.fontSizePct / 100;
      if (entry.fontSizeFromRoot) effectiveSizeFromRoot_ = entry.fontSizePct != 100;
    }
  }
  // Snap composed word sizes near body to plain body text. When font-size normalization is
  // enabled the band is wide (±10%): publishers routinely wrap whole paragraphs in a
  // <span style="font-size:0.92em"> (etc.), where the per-glyph shrink is below the size
  // just-noticeable threshold yet tiring across a page and forces per-glyph resampling.
  // Snapping here — before any block split — keeps such text native regardless of length,
  // and keeps these lines on the zero-cost uniform paths (no per-word size array, no
  // scaled draws). Genuinely distinct sizes (footnotes ~0.8, captions, sup/sub) fall
  // outside the band and survive. Deliberate <10% per-word gradients lose their faintest
  // steps, an accepted trade for body-text comfort. When disabled, only a tight ±3% band
  // is applied (float-rounding cleanup), so publisher near-body wrappers are preserved.
  const int deadZone = nearBodyDeadZonePct(fontSizeNormalization);
  if (sizePct >= 100 - deadZone && sizePct <= 100 + deadZone) {
    sizePct = 100;
  }
  effectiveSizePct = static_cast<uint8_t>(
      std::min<int>(std::max<int>(sizePct, ParsedText::MIN_WORD_SIZE_PCT), ParsedText::MAX_WORD_SIZE_PCT));
}

int ChapterHtmlSlimParser::currentBlockSizePct() const {
  if (!currentTextBlock) return 100;
  // A resolved block keeps only its residual over a ladder font; scaleOf gives the full size back. (Not over a face
  // of the book's other families: a block is resolved before its words are laid out, so only a block long enough
  // to be laid out in parts sees one, and a rem span in it is sized as in a body-size block.)
  const BlockStyle& bs = currentTextBlock->getBlockStyle();
  return std::max(1, (fontSizeLadder_.scaleOf(bs.headingFontId) * bs.fontSizeMultiplier).apply(100));
}

void ChapterHtmlSlimParser::countCensusWord(BodySize::Census& census) {
  // Running text only: a heading is set apart from it, and a short chapter's titles could outweigh its prose.
  if (depth > headingDepth_) return;
  uint32_t chars = 0;
  const int end = partWordTextEnd();
  for (int i = partWordTextBegin_; i < end; ++i) {
    if ((static_cast<uint8_t>(partWordBuffer[i]) & 0xC0) != 0x80) ++chars;  // a UTF-8 lead byte: one character
  }
  if (chars == 0) return;
  // The size the word is set at, the block's times its own. Text whose size Normalize Font Size cannot reach counts as
  // body text: a block without a size of its own, its words at most scaled by em or % spans (a book wrapping every
  // paragraph's text in <span style="font-size: 0.8em">). The body size is taken out of block sizes and body-relative
  // sizes only (normalizeFontSizeForElement), so such text would stay as it is while the headings around it grew.
  const int blockPct = currentBlockSizePct();
  const int pct = blockPct != 100 || effectiveSizeFromRoot_ ? (blockPct * effectiveSizePct + 50) / 100 : 100;
  census.add(pct, chars);
}

void ChapterHtmlSlimParser::applyCssFontSizeToEntry(StyleStackEntry& entry, const CssStyle& cssStyle) {
  if (!cssStyle.hasFontSizeMultiplier()) return;
  const int pct = cssStyle.fontSizeMultiplier.apply(100);
  entry.hasFontSize = true;
  entry.fontSizeFromRoot = cssStyle.fontSizeRootRelative;
  entry.fontSizePct = static_cast<uint8_t>(
      std::min<int>(std::max<int>(pct, ParsedText::MIN_WORD_SIZE_PCT), ParsedText::MAX_WORD_SIZE_PCT));
}

void ChapterHtmlSlimParser::applyCssEmphasisToEntry(StyleStackEntry& entry, const CssStyle& cssStyle) {
  if (cssStyle.hasFontWeight()) {
    entry.hasBold = true;
    entry.bold = cssStyle.fontWeight == CssFontWeight::Bold;
  }
  if (cssStyle.hasFontStyle()) {
    entry.hasItalic = true;
    entry.italic = cssStyle.fontStyle == CssFontStyle::Italic;
  }
  if (cssStyle.hasTextDecoration()) {
    const uint8_t dec = static_cast<uint8_t>(cssStyle.textDecoration);
    if (dec == static_cast<uint8_t>(CssTextDecoration::None)) {
      entry.hasUnderline = true;
      entry.underline = false;
      entry.hasStrikethrough = true;
      entry.strikethrough = false;
    } else {
      if (dec & static_cast<uint8_t>(CssTextDecoration::Underline)) {
        entry.hasUnderline = true;
        entry.underline = true;
      }
      if (dec & static_cast<uint8_t>(CssTextDecoration::LineThrough)) {
        entry.hasStrikethrough = true;
        entry.strikethrough = true;
      }
    }
  }
  if (cssStyle.hasSmallCaps()) {
    entry.hasSmallCaps = true;
    entry.smallCaps = cssStyle.smallCaps;
  }
  applyCssTextEmphasisToEntry(entry, cssStyle);
  applyCssTextCombineToEntry(entry, cssStyle);
}

void ChapterHtmlSlimParser::applyCssTextEmphasisToEntry(StyleStackEntry& entry, const CssStyle& cssStyle) {
  if (!cssStyle.hasTextEmphasis()) return;
  entry.hasTextEmphasis = true;
  entry.textEmphasis = cssStyle.textEmphasis;
}

void ChapterHtmlSlimParser::applyCssTextCombineToEntry(StyleStackEntry& entry, const CssStyle& cssStyle) {
  if (!cssStyle.hasTextCombine()) return;
  entry.hasTextCombine = true;
  entry.textCombine = static_cast<uint8_t>(cssStyle.textCombine);
}

// A block's emphasis used to sit in one slot (currentCssStyle) that each nested block overwrote
// and each block end cleared, so <div style="font-style:italic"><p>..</p>tail</div> came out
// upright, and the slot sat under the stack, so an italic <section> beat its own <p
// style="font-style:normal">. On the stack, in document order, both inherit and override as in
// CSS. Based on crosspoint-reader PR #3891 (Justin Mitchell, @itsthisjustin), whose
// pushBlockTextStyleEntry does the same for every block.
void ChapterHtmlSlimParser::pushBlockStyleEntry(const CssStyle& cssStyle, const bool boldByItself) {
  StyleStackEntry entry;
  entry.depth = depth;
  entry.hasBold = entry.bold = boldByItself && !cssStyle.inheritsFontWeight();
  // text-combine-upright only down a column: on a horizontal page it changes nothing, not even the stack.
  if (!applyCssFontFamilyToEntry(entry, cssStyle) && !entry.hasBold && !cssStyle.hasFontWeight() &&
      !cssStyle.hasFontStyle() && !cssStyle.hasTextDecoration() && !cssStyle.hasSmallCaps() &&
      !cssStyle.hasTextEmphasis() && !(vertical_ && cssStyle.hasTextCombine())) {
    return;
  }
  applyCssEmphasisToEntry(entry, cssStyle);
  (void)pushOrStop(inlineStyleStack, entry, "the inline style stack");
}

void ChapterHtmlSlimParser::pushCellStyleEntry(const CssStyle& cssStyle, const bool boldByItself) {
  StyleStackEntry entry;
  entry.depth = depth;
  entry.hasBold = cssStyle.hasFontWeight() || (boldByItself && !cssStyle.inheritsFontWeight());
  entry.bold = cssStyle.hasFontWeight() ? cssStyle.fontWeight == CssFontWeight::Bold : entry.hasBold;
  entry.hasItalic = cssStyle.hasFontStyle();
  entry.italic = entry.hasItalic && cssStyle.fontStyle == CssFontStyle::Italic;
  if (!entry.hasBold && !entry.hasItalic) return;
  if (pushOrStop(inlineStyleStack, entry, "the inline style stack")) updateEffectiveInlineStyle();
}

void ChapterHtmlSlimParser::popStyleEntry() {
  if (inlineStyleStack.empty() || inlineStyleStack.back().depth != depth) return;
  inlineStyleStack.pop_back();
  updateEffectiveInlineStyle();
}

bool ChapterHtmlSlimParser::applyCssFontFamilyToEntry(StyleStackEntry& entry, const CssStyle& cssStyle) const {
  if (!fontFamilies_ || !cssStyle.defined.fontFamily) return false;
  entry.hasFontFamily = true;
  entry.fontFamily = cssStyle.fontFamily;
  return true;
}

void ChapterHtmlSlimParser::noteWordFamily() {
  if (blockFamilyState_ == 0) {
    blockFirstFamily_ = effectiveFontFamily_;
    // The family of the element that opened the block: the innermost one at its depth or above. Text after a
    // block closed, owned by no element, is its own words'.
    blockOwnFamily_ = effectiveFontFamily_;
    if (currentBlockOwnerDepth_ >= 0) {
      blockOwnFamily_ = 0;
      for (const StyleStackEntry& entry : inlineStyleStack) {
        if (entry.hasFontFamily && entry.depth <= currentBlockOwnerDepth_) blockOwnFamily_ = entry.fontFamily;
      }
    }
    blockFamilyState_ = 1;
  } else if (effectiveFontFamily_ != blockFirstFamily_) {
    blockFamilyState_ = 2;
  }
}

void ChapterHtmlSlimParser::applySupSubDefaultSize(StyleStackEntry& entry) {
  if ((entry.hasSup && entry.sup) || (entry.hasSub && entry.sub)) {
    entry.hasFontSize = true;
    entry.fontSizePct = kSupSubDefaultSizePct;
  }
}

void ChapterHtmlSlimParser::applyInlineCssToEntry(StyleStackEntry& entry, const CssStyle& cssStyle,
                                                  const bool readVerticalAlign) const {
  applyCssFontFamilyToEntry(entry, cssStyle);
  applyCssEmphasisToEntry(entry, cssStyle);
  if (readVerticalAlign) applyVerticalAlignToEntry(entry, cssStyle);
  applySupSubDefaultSize(entry);  // before the element's own font-size, which wins over the 50%
  applyCssFontSizeToEntry(entry, cssStyle);
}

void ChapterHtmlSlimParser::applyVerticalAlignToEntry(StyleStackEntry& entry, const CssStyle& cssStyle) {
  if (!cssStyle.hasVerticalAlign()) return;
  switch (cssStyle.verticalAlign) {
    case CssVerticalAlign::Super:
      entry.hasSup = true;
      entry.sup = true;
      break;
    case CssVerticalAlign::Sub:
      entry.hasSub = true;
      entry.sub = true;
      break;
    case CssVerticalAlign::Baseline:
      // A length places an inline image; on text it changes nothing, as before it was read.
      if (cssStyle.verticalAlignShift != 0) break;
      // baseline: explicitly cancel any inherited sup/sub
      entry.hasSup = true;
      entry.sup = false;
      entry.hasSub = true;
      entry.sub = false;
      break;
    case CssVerticalAlign::Middle:
    case CssVerticalAlign::TextTop:
    case CssVerticalAlign::TextBottom:
    case CssVerticalAlign::Top:
    case CssVerticalAlign::Bottom:
      // These place an inline image in its line; on text they change nothing, as before they were read at all.
      break;
  }
}

namespace {
bool isRootFontSizeElement(const char* tagName) { return strcmp(tagName, "html") == 0 || strcmp(tagName, "body") == 0; }
// What the page leaves out, asked by the layout (startElement) and by the measuring of a table's columns ahead of it
// (cellStyleBelow): an element with all that is in it, or only its words. The HTML `hidden` attribute means
// display:none, and outranks the CSS. EPUBs use it to carry notes, answers and alternate-language blocks that must not
// be shown. Ported from crosspoint-reader PR #3390 (Joe Harpham / @jjharpham).
bool isLeftOut(const CssStyle& style, const bool hiddenAttr) {
  return hiddenAttr || (style.hasDisplay() && style.display == CssDisplay::None) || style.isElementHidden();
}
bool hidesWords(const CssStyle& style, const char* tagName) {
  return style.isTextTransparent() || (style.isFontSizeInvisible() && !isRootFontSizeElement(tagName));
}

TextScale saneFontSizeBaseline(const TextScale value) {
  if (value < TextScale::percent(25) || value > TextScale::ratio(4, 1)) return TextScale();
  return value;
}
}  // namespace

void ChapterHtmlSlimParser::initializeFontSizeBaseline() {
  if (!cssParser) return;

  if (!hasRootFontSizeBaseline_) {
    const CssStyle bodyStyle = cssParser->resolveStyle("body", "");
    if (bodyStyle.hasFontSizeMultiplier() && !bodyStyle.fontSizeMultiplier.isOne()) {
      rootFontSizeBaseline_ = saneFontSizeBaseline(bodyStyle.fontSizeMultiplier);
      hasRootFontSizeBaseline_ = !rootFontSizeBaseline_.isOne();
    } else {
      const CssStyle htmlStyle = cssParser->resolveStyle("html", "");
      if (htmlStyle.hasFontSizeMultiplier() && !htmlStyle.fontSizeMultiplier.isOne()) {
        rootFontSizeBaseline_ = saneFontSizeBaseline(htmlStyle.fontSizeMultiplier);
        hasRootFontSizeBaseline_ = !rootFontSizeBaseline_.isOne();
      }
    }
  }

  if (!hasMainTextFontSizeBaseline_) {
    const CssStyle paragraphStyle = cssParser->resolveStyle("p", "");
    if (paragraphStyle.hasFontSizeMultiplier() && !paragraphStyle.fontSizeMultiplier.isOne()) {
      mainTextFontSizeBaseline_ = saneFontSizeBaseline(paragraphStyle.fontSizeMultiplier);
      hasMainTextFontSizeBaseline_ = !mainTextFontSizeBaseline_.isOne();
      return;
    }

    const CssStyle listStyle = cssParser->resolveStyle("li", "");
    if (listStyle.hasFontSizeMultiplier() && !listStyle.fontSizeMultiplier.isOne()) {
      mainTextFontSizeBaseline_ = saneFontSizeBaseline(listStyle.fontSizeMultiplier);
      hasMainTextFontSizeBaseline_ = !mainTextFontSizeBaseline_.isOne();
    }
  }
}

void ChapterHtmlSlimParser::observeFontSizeBaseline(const char* tagName, const CssStyle& cssStyle) {
  if (!cssStyle.hasFontSizeMultiplier()) return;

  // Only the root context (html/body, including class/inline sizing such as the
  // Calibre `body.calibreN { font-size: … }` wrapper) is observed live. The
  // main-text baseline stays tag-level (see initializeFontSizeBaseline): a
  // class-styled paragraph like a decorative opener is indistinguishable here
  // from ordinary prose, so treating the first sized <p> as the baseline would
  // wrongly shrink/grow the real body text.
  if (!hasRootFontSizeBaseline_ && isRootFontSizeElement(tagName) && !cssStyle.fontSizeMultiplier.isOne()) {
    rootFontSizeBaseline_ = saneFontSizeBaseline(cssStyle.fontSizeMultiplier);
    hasRootFontSizeBaseline_ = !rootFontSizeBaseline_.isOne();
  }
}

CssStyle ChapterHtmlSlimParser::normalizeFontSizeForElement(const char* tagName, const CssStyle& cssStyle) const {
  if (!cssStyle.hasFontSizeMultiplier()) return cssStyle;

  CssStyle normalized = cssStyle;
  if (hasRootFontSizeBaseline_ && isRootFontSizeElement(tagName)) {
    normalized.fontSizeMultiplier = TextScale();
  }
  const bool blockLevel = isHeaderOrBlock(tagName) && strcmp(tagName, "br") != 0;
  // A body-relative size on an inline element is on the blocks' scale too (a 1rem span is the
  // prose size), so it takes the same main-text normalisation.
  const bool onTextScale = blockLevel || cssStyle.fontSizeRootRelative;
  if (hasMainTextFontSizeBaseline_ && onTextScale) {
    normalized.fontSizeMultiplier = normalized.fontSizeMultiplier / mainTextFontSizeBaseline_;
  }
  const bool bodyBlock = blockLevel && !matches(tagName, HEADER_TAGS, NUM_HEADER_TAGS);
  // A size that undoes the dropped root size is the book's body text: Calibre sets <body> to its base size and
  // sizes every paragraph back down by a class (1.125em x 0.88889em = 1). Dropping only the root's factor left
  // such paragraphs at 0.889 of the reader's size, drawn as the body face shrunk. Only an exact undo, within 1%:
  // a size its designer chose below the body text's (0.85em under a 1.2em body, 1.02) is kept. Told by the size as
  // the book states it, before its body size is taken out below.
  const TextScale fromRoot = normalized.fontSizeMultiplier * rootFontSizeBaseline_;
  if (bodyBlock && hasRootFontSizeBaseline_ && fromRoot > TextScale::percent(99) &&
      fromRoot < TextScale::percent(101)) {
    normalized.fontSizeMultiplier = TextScale();
  }
  // The size of the book's running text (setBodySizePct) is the reader's size: a book that sets all its text smaller
  // or larger is read at the size chosen, its headings and small print in proportion. Every size on the text's scale,
  // a block's or a body-relative one, is taken relative to it, before the band below; an em or % size of an inline
  // element is relative to its parent, which already is. Not html's or body's: theirs is the context, made 1 above.
  if (!bodyScale_.isOne() && onTextScale && !isRootFontSizeElement(tagName)) {
    normalized.fontSizeMultiplier = normalized.fontSizeMultiplier / bodyScale_;
  }
  // Block twin of the per-word near-body snap in updateEffectiveInlineStyle. The same
  // publisher sizing arrives either as a <span style="font-size:1.1em"> wrapping the
  // paragraph or as the paragraph's own class (`p.body { font-size: 1.1em }`), and the
  // two must land identically — otherwise a whole book's prose renders as resampled
  // glyphs (or, via FontSizeLadder, on the wrong sibling font) with normalization on.
  // Applied here, on the element's own size, so a nested run keeps its size relative to
  // the now-body block: a 0.8 footnote span inside a 1.1 paragraph resolves to 0.8, not
  // 0.88. Headings are exempt: a heading is meant to stand apart from the prose, so the
  // size its author gave it is kept even when the margin is slim — the point of the band
  // is to spare BODY text a scale nobody asked for, not to flatten the page's hierarchy.
  // (The main-text baseline division and the body size above still apply to them, as the former always has.)
  if (bodyBlock) {
    const int deadZone = nearBodyDeadZonePct(fontSizeNormalization);
    // Rounded to integer percent like the per-word channel (applyCssFontSizeToEntry), so the
    // same declared size lands the same side of the band edge on either channel — a float
    // 1.1em multiplies out a hair either side of 110.
    const int pct = normalized.fontSizeMultiplier.apply(100);
    if (pct >= 100 - deadZone && pct <= 100 + deadZone) {
      normalized.fontSizeMultiplier = TextScale();
    }
  }
  return normalized;
}

void ChapterHtmlSlimParser::setBodySizePct(const uint8_t pct) {
  // Only with the wide band: off, the book's sizes stay as it states them. A size no word can take is no body size.
  const bool usable = fontSizeNormalization && pct >= ParsedText::MIN_WORD_SIZE_PCT &&
                      pct <= ParsedText::MAX_WORD_SIZE_PCT && pct != 100;
  bodyScale_ = usable ? TextScale::percent(pct) : TextScale();
}

// Resolves so far that may have gone without rules the book has (as Section tells a degraded build). One more after a
// resolveStyle(): its style is good for the element at hand and not to be kept, as the next resolve may find the rest.
static uint32_t incompleteResolves(const CssParser& css) {
  return css.isArenaResident() ? 0 : css.getResolveStats().lowHeapSkips;
}

void ChapterHtmlSlimParser::rememberStyle(StyleMemo& memo, const StyleMemo::Key& key, const CssStyle& style) const {
  if (buildArena_ != nullptr) {
    if (memo.size() >= kStyleMemoMaxEntriesArena) return;
  } else if (!heapHasFree(EHP_TEXT_LAYOUT_SOFT_MIN_FREE_HEAP)) {
    // The text comes first: what a memo takes now is missing at the next paragraph, which ends the chapter there.
    return;
  }
  // Full, or no block for it: resolved again the next time.
  (void)memo.keep(key, style);
}

CssStyle ChapterHtmlSlimParser::inlineStyleFor(const std::string& styleAttr) {
  const StyleMemo::Key key = StyleMemo::keyOf(styleAttr);
  if (const CssStyle* known = inlineStyleCache_.find(key)) return *known;
  const CssStyle parsed = CssParser::parseInlineStyle(styleAttr);
  rememberStyle(inlineStyleCache_, key, parsed);
  return parsed;
}

CssStyle ChapterHtmlSlimParser::resolvedImgStyle(const std::string& classAttr) {
  const StyleMemo::Key key = StyleMemo::keyOf("img", classAttr);
  if (const CssStyle* known = cssStyleCache_.find(key)) return *known;
  // `figure img`, `div.illustration > img`: the image is the element opening at `depth`.
  const CssParser::Ancestry ancestry = cssAncestry("img", classAttr, {}, depth);
  bool dependsOnAncestors = false;
  const uint32_t incomplete = incompleteResolves(*cssParser);
  CssStyle resolved = cssParser->resolveStyle("img", classAttr, {}, &ancestry, &dependsOnAncestors);
  if (!dependsOnAncestors && incompleteResolves(*cssParser) == incomplete) {
    rememberStyle(cssStyleCache_, key, resolved);
  }
  return resolved;
}

ChapterHtmlSlimParser::FlowEntry ChapterHtmlSlimParser::enterFlow(const CssStyle& style) {
  while (flowCount_ > 0 && flows_[flowCount_ - 1].depth >= depth) --flowCount_;
  const FlowEntry inherited = flowCount_ > 0 ? flows_[flowCount_ - 1] : FlowEntry{};
  FlowEntry element = inherited;
  element.depth = static_cast<int16_t>(depth);
  if (style.hasWritingMode()) element.writingMode = style.writingMode;
  if (style.hasDirection()) element.direction = style.direction;
  if (style.hasLineHeight()) element.lineHeightEm = style.lineHeightEm;
  if (style.hasWhiteSpace()) element.whiteSpace = style.whiteSpace;
  if (style.hasTextTransform()) {
    element.textTransform =
        style.textTransform == CssTextTransform::None ? CssTextTransform::Unset : style.textTransform;
  }
  if (style.hasTextAlign()) element.textAlign = style.textAlign;
  const bool flowChanges = element.writingMode != inherited.writingMode || element.direction != inherited.direction;
  if (!flowChanges && element.lineHeightEm == inherited.lineHeightEm && element.whiteSpace == inherited.whiteSpace &&
      element.textTransform == inherited.textTransform && element.textAlign == inherited.textAlign) {
    return element;
  }
  if (flowCount_ == kMaxFlowEntries) {
    if (!flowOverflowLogged_)
      LOG_ERR("EHP",
              "More than %u nested changes of writing-mode, direction, line-height, white-space, text-transform or "
              "text-align; deeper ones dropped",
              kMaxFlowEntries);
    flowOverflowLogged_ = true;
    return inherited;
  }
  flows_[flowCount_++] = element;
  if (flowChanges && !flowLogged_) {
    LOG_INF("EHP", "Text runs %s, %s from depth %d",
            element.writingMode == CssWritingMode::VerticalRl   ? "vertical-rl"
            : element.writingMode == CssWritingMode::VerticalLr ? "vertical-lr"
                                                                : "horizontal",
            element.direction == CssDirection::Rtl    ? "rtl"
            : element.direction == CssDirection::Auto ? "auto"
                                                      : "ltr",
            depth);
    flowLogged_ = true;
  }
  return element;
}

ChapterHtmlSlimParser::FlowEntry ChapterHtmlSlimParser::openFlow() const { return flowAround(depth); }

void ChapterHtmlSlimParser::decideFrame(const CssWritingMode rootMode) {
  frameDecided_ = true;
  vertical_ = FlowContext::verticalFor(verticalRequest_, rootMode, pageProgression_);
  if (vertical_) {
    std::swap(viewportWidth, viewportHeight);
    // A bare "zh" book is set as Traditional Chinese down its columns (TypographyProfile::forColumns).
    typography_ = typography_.forColumns();
  }
  // The block setup() opened before <body> measures as the section does.
  if (currentTextBlock) {
    currentTextBlock->setTypography(typography_);
    currentTextBlock->setVertical(vertical_);
  }
  LOG_INF("EHP", "Section set %s (request %u, root %u, ppd %u)", vertical_ ? "vertical-rl" : "horizontal-tb",
          static_cast<unsigned>(verticalRequest_), static_cast<unsigned>(rootMode),
          static_cast<unsigned>(pageProgression_));
}

CssParser::Ancestry ChapterHtmlSlimParser::cssAncestry(const std::string& tagName, const std::string& classAttr,
                                                       const std::string& idAttr, const int atDepth) const {
  CssParser::Ancestry ancestry;
  if (!cssParser->hasComplexRules()) return ancestry;
  ancestry.self = cssParser->compoundMask(tagName, classAttr, idAttr);
  if (atDepth >= 0 && static_cast<size_t>(atDepth) <= kMaxCssAncestors) {
    ancestry.masks = cssAncestorMasks_;
    ancestry.depth = static_cast<size_t>(atDepth);
  }
  return ancestry;
}

CssStyle ChapterHtmlSlimParser::elementStyle(const std::string& name, const std::string& classAttr,
                                             const std::string& idAttr, const std::string& styleAttr,
                                             const int atDepth) {
  CssStyle cssStyle;
  // Descendant and child selectors: what this element matches is kept for its descendants.
  const CssParser::Ancestry ancestry = cssAncestry(name, classAttr, idAttr, atDepth);
  if (static_cast<size_t>(atDepth) < kMaxCssAncestors) cssAncestorMasks_[atDepth] = ancestry.self;
  // An element with an id is resolved but NOT cached. The key would have to carry the id --
  // the style can legitimately differ per id, that is what a #id selector is for -- and an id
  // is unique in a document, so such an entry can never be hit again. It is pure cost.
  //
  // "ID-bearing elements are uncommon" was the assumption here, and it is wrong of exactly
  // the documents that can least afford it. A converted book's endnotes chapter carries one
  // generated id per note: 349 of them in the chapter this was measured on, each adding a
  // ~40-char key plus a 116-byte CssStyle plus a map node to a cache that is unbounded and
  // never evicted. That is ~70 KB held for the whole build, with a zero percent hit rate,
  // and it was the single largest thing in a build that then ran out of heap and truncated
  // the chapter at page 31 of 90 -- which silently cost the anchor map, and with it every
  // footnote jump into the second half of the chapter.
  //
  // Skipping the cache costs nothing it was buying: unique keys never hit. Elements without
  // an id are unaffected and still share entries by tag|class, which is where the hits are.
  // An id only affects the answer when some rule matches on one. When none does -- neither of
  // this book's stylesheets has a single # selector, nor the other edition's -- the id is
  // dropped from the key entirely and the element shares the tag|class entry, so a chapter of
  // uniquely-id'd notes gets cache HITS instead of a re-resolve (and its SD reads) per note.
  if (!idAttr.empty() && cssParser->hasIdSelectors()) {
    cssStyle = cssParser->resolveStyle(name, classAttr, idAttr, &ancestry);
  } else {
    const StyleMemo::Key key = StyleMemo::keyOf(name, classAttr);
    if (const CssStyle* known = cssStyleCache_.find(key)) {
      cssStyle = *known;
    } else {
      bool dependsOnAncestors = false;
      const uint32_t incomplete = incompleteResolves(*cssParser);
      CssStyle resolved = cssParser->resolveStyle(name, classAttr, idAttr, &ancestry, &dependsOnAncestors);
      // An empty result stays out so future calls can re-resolve; anything else is memoised
      // while the memo has room (rememberStyle). Either way the element uses `resolved`.
      // A style a descendant or child rule could reach is not memoised at all: the next
      // element with this tag and class may stand elsewhere. Whether that can happen depends
      // on the tag and class alone, so such a key is never in the memo and never hit.
      // Nor is one the heap was too low to read the rules on the card for: with those held in memory it is not
      // empty, and the class would stay without the rest to the chapter's end, however much memory came back.
      if (resolved.anyDefined() && !dependsOnAncestors && incompleteResolves(*cssParser) == incomplete) {
        rememberStyle(cssStyleCache_, key, resolved);
      }
      cssStyle = resolved;
    }
  }
  if (!styleAttr.empty()) cssStyle.applyOver(inlineStyleFor(styleAttr));
  return cssStyle;
}

bool ChapterHtmlSlimParser::ensureHeapForTextLayout(const char* phase, const ParsedText* block) {
  if (streamFailed) {
    return false;
  }

  // A block that could not grow its word vectors is already missing words; laying it out would
  // write a silently truncated paragraph into the cache. Same exit as the floors below.
  if (block != nullptr && block->wordGrowthRefused()) {
    LOG_ERR("EHP", "Word vector growth refused (%u free, %u max alloc), aborting parse before %s", ESP.getFreeHeap(),
            ESP.getMaxAllocHeap(), phase);
    streamFailed = true;
    layoutFailed = true;
    saxParser_.stop();
    return false;
  }

  const uint32_t freeHeap = ESP.getFreeHeap();
  const uint32_t maxAllocHeap = ESP.getMaxAllocHeap();
  if (freeHeap >= MIN_FREE_HEAP_FOR_TEXT_LAYOUT && maxAllocHeap >= MIN_MAX_ALLOC_FOR_TEXT_LAYOUT) {
    return true;
  }

  // Soft low-memory zone: keep parsing in degraded mode and only hard-abort when
  // both free and contiguous heap fall to critical levels.
  //
  // The contiguous floor carries the same slack the comment below describes, because on THIS
  // branch being a few bytes short does not merely warn -- it falls through to streamFailed and
  // saxParser_.stop(), and the half-built section is written to cache. Device log, appendix-b:
  //
  //   Table row layout skipped (16864 free, 6132 max alloc); row falls back to paragraphs
  //   [ERR] Low heap (16596 free, 6132 max alloc), aborting parse before table cell paragraph
  //   [ERR] Parse incomplete; keeping partial section cache with 30 pages
  //
  // 6132 against a 6144 floor. Free heap was 16596, nearly double its own floor of 9216; nothing
  // was actually exhausted. Losing half a chapter to twelve bytes of allocator bookkeeping is the
  // one outcome this gate exists to prevent.
  // See EHP_TEXT_LAYOUT_HARD_MIN_MAX_ALLOC_ARENA: with line bytes in the arena the heap floor
  // only has to cover the per-paragraph vectors.
  const size_t hardContigFloor = buildArena_ == nullptr ? MIN_MAX_ALLOC_FOR_TEXT_LAYOUT_HARD
                                 : bionicReadingEnabled ? MIN_MAX_ALLOC_FOR_TEXT_LAYOUT_HARD_ARENA_BIONIC
                                                        : MIN_MAX_ALLOC_FOR_TEXT_LAYOUT_HARD_ARENA;
  if (freeHeap >= MIN_FREE_HEAP_FOR_TEXT_LAYOUT_HARD && maxAllocHeap >= hardContigFloor - LARGEST_FREE_BLOCK_SLACK) {
    // Deliberately does NOT latch image handling off any more. This gate trips on a transient dip
    // — and trips often, because the soft floor (12 * 1024) is a value the allocator can never
    // report: every largest-free-block it returns is 512k - 12, so the neighbours are 12276 and
    // 12788 and the effective floor is the latter. A single 12-bytes-short reading used to
    // disable images for the REST OF THE CHAPTER, and because the parse writes the section cache,
    // that alt-text stood in for every later image until the cache was invalidated. Image cost is
    // now judged where it is actually incurred (heapAllowsImageHeaderRead).
    LOG_DBG("EHP", "Low heap (%u free, %u max alloc) before %s; continuing in degraded mode", freeHeap, maxAllocHeap,
            phase);
    return true;
  }

  LOG_ERR("EHP", "Low heap (%u free, %u max alloc), aborting parse before %s", freeHeap, maxAllocHeap, phase);
  streamFailed = true;
  layoutFailed = true;
  saxParser_.stop();
  return false;
}

// The SOFT text-layout thresholds (18 KB free / 12 KB contig), and deliberately NOT the hard pair
// that ensureHeapForTextLayout aborts on.
//
// The obvious-looking argument for the hard pair is wrong, and it was tried on device. It runs:
// the soft floor is only where text layout WARNS, it keeps laying out below that, so gating the
// grid on the soft floor makes a table more fragile than the prose beside it. Every step of that
// is true and the conclusion still destroys the chapter. What it misses is that these two floors
// are not interchangeable -- the higher one is the RESERVE FOR THE LOWER one. The grid path is
// what drives the heap down (it holds every cell's lines at once until the row is packed); the
// paragraph path survives lower because it drains and frees one cell at a time. Gate the grid
// where text layout dies and the grid eats the margin the fallback needs, so when a row finally
// does decline there is nothing left to fall back INTO:
//
//   Table row layout skipped (9436 free, 6132 max alloc); row falls back to paragraphs
//   [ERR] Low heap (9216 free, 6132 max alloc), aborting parse before table cell paragraph
//   createSectionFile spine=18 parse done: pages=33          <-- 70 with the soft pair
//
// That is a truncated section written to cache: half of appendix-b of Roosevelt's "Through the
// Brazilian Wilderness" silently gone. The soft pair costs a handful of degraded rows on that
// same chapter and keeps every page.
//
// (Note the 6132 against a 6144 bar -- 12 short. Largest-free-block readings come back 12 bytes
// under the round number, so a threshold on a power of two is close to unreachable. Another
// reason not to set a bespoke one here.)
//
// See the note by MAX_TABLE_ROW_BUFFER_BYTES for why the heap is sampled here, immediately before
// the allocations, rather than as cells accumulate.
bool ChapterHtmlSlimParser::heapAllowsTableRowLayout() const {
  const uint32_t freeHeap = ESP.getFreeHeap();
  const uint32_t maxAllocHeap = ESP.getMaxAllocHeap();
  // Free heap uses the SOFT text-layout floor (see the note by MAX_TABLE_ROW_BUFFER_BYTES for why
  // not the hard one). The contiguous bar is deliberately NOT the matching soft value.
  //
  // It was, briefly, and it made tables disappear completely. MIN_MAX_ALLOC_FOR_TEXT_LAYOUT
  // (12 KB) guards laying out a whole PARAGRAPH; a table cell line allocates one TextBlock word
  // arena, tens to a few hundred bytes. Requiring 12 KB contiguous to place a 200-byte line is
  // disproportionate, and it is fatal on the Background-C path, where the secondary buffer is lent
  // to the build arena and contig sits structurally at 8-12 KB: every row of every table was
  // refused while free heap sat at a comfortable 22-33 KB. Every measurement that missed this ran
  // blocking with the framebuffer released, where contig is 30-57 KB.
  //
  // So the contiguous bar is the HARD floor -- the order of magnitude a row actually allocates --
  // while the free-heap bar stays soft and keeps the margin the paragraph fallback needs. The
  // slack term is the allocator's own bookkeeping: largest-free-block readings land a few bytes
  // under the round number (a row was once refused at 12276 against a 12288 bar, twelve short,
  // with the memory plainly there), so neither bar sits on a power of two.
  //
  // Arena builds (buildArena_ set): the cell lines' bytes come from the lent region (layoutTableRow
  // sets the cells' line arena), so what a grid row takes from the heap is the TextBlock objects,
  // the row/cell vectors and the cells' layout scratch -- a few KB -- and the free bar drops to
  // the hard text-layout floor plus a margin. The 18 KB soft bar was sized for heap-resident
  // lines; kept there it demoted every row of the Roosevelt appendix on the X3 at 11-18 KB free
  // while 38 KB of the arena sat idle (X3, 2026-09-26).
  // The next X3 run: with the rows in the arena the first row of the Roosevelt appendix was still
  // refused, 192 bytes under a 12 KB bar, and that one refusal cost a released rebuild. A grid
  // row's heap share is now the TextBlock objects and the row/cell vectors, ~2-3 KB, so the bar
  // sits one KB above the floor at which the parse itself gives up.
  const uint32_t freeFloor = buildArena_ ? MIN_FREE_HEAP_FOR_TEXT_LAYOUT_HARD + 1024 : MIN_FREE_HEAP_FOR_TEXT_LAYOUT;
  const uint32_t contigFloor =
      (buildArena_ ? MIN_MAX_ALLOC_FOR_TEXT_LAYOUT_HARD_ARENA : MIN_MAX_ALLOC_FOR_TEXT_LAYOUT_HARD) -
      LARGEST_FREE_BLOCK_SLACK;
  const bool ok = freeHeap >= freeFloor && maxAllocHeap >= contigFloor;
  if (!ok) {
    LOG_DBG("EHP", "Table row layout skipped (%u free, %u max alloc); row falls back to paragraphs", freeHeap,
            maxAllocHeap);
  }
  return ok;
}

bool ChapterHtmlSlimParser::heapAllowsImageHeaderRead() const {
  const uint32_t freeHeap = ESP.getFreeHeap();
  const uint32_t maxAllocHeap = ESP.getMaxAllocHeap();
  // Content-dropping floor (alt text instead of the image), so it carries the allocator slack
  // like every other one in this file: a largest-free-block reading is never the round number.
  const bool ok = freeHeap >= MIN_FREE_HEAP_FOR_IMAGE_HEADER &&
                  maxAllocHeap >= MIN_MAX_ALLOC_FOR_IMAGE_HEADER - LARGEST_FREE_BLOCK_SLACK;
  if (!ok) {
    LOG_DBG("EHP", "Skipping ZIP image-header read (%u free, %u max alloc); image falls back to alt text", freeHeap,
            maxAllocHeap);
  }
  return ok;
}

size_t ChapterHtmlSlimParser::imageWalkBudget() const {
  const uint32_t freeHeap = ESP.getFreeHeap();
  const uint32_t maxAllocHeap = ESP.getMaxAllocHeap();
  // The ring is one contiguous block, so contig is the hard bar; free keeps the same margin the
  // header-read gate keeps for the paragraph fallback, on top of what the walk itself takes.
  if (freeHeap <= MIN_FREE_HEAP_FOR_IMAGE_HEADER || maxAllocHeap <= LARGEST_FREE_BLOCK_SLACK) return 1;
  return std::min<size_t>(freeHeap - MIN_FREE_HEAP_FOR_IMAGE_HEADER, maxAllocHeap - LARGEST_FREE_BLOCK_SLACK);
}

bool ChapterHtmlSlimParser::recoverHeapForImageHeader() {
  if (fontCachesReleasedForImageHeader) return false;
  fontCachesReleasedForImageHeader = true;
  const uint32_t freeBefore = ESP.getFreeHeap();
  const uint32_t allocBefore = ESP.getMaxAllocHeap();
  // Safe mid-parse: freeStyleMiniData() repoints each style at its stub and leaves the
  // miss handler wired, so glyphs re-fault on demand. Metrics are re-read, not recomputed,
  // so measurement values — and therefore the layout this build produces — are unchanged.
  if (!renderer.releaseFontCaches()) return false;
  LOG_DBG("EHP", "Released font caches for image header: free %u->%u, maxAlloc %u->%u", freeBefore, ESP.getFreeHeap(),
          allocBefore, ESP.getMaxAllocHeap());
  return true;
}

ParsedText* ChapterHtmlSlimParser::wordTarget() {
  if (currentTableCell && currentTableCell->text) return currentTableCell->text.get();
  return currentTextBlock.get();
}

bool ChapterHtmlSlimParser::atWordStart() const {
  // After an inline element's edge the word goes on from the one flushed there.
  const bool goesOn = nextWordContinues && (TextTransform::isWordCharacter(lastTextCodepoint_) ||
                                            TextTransform::isWordNeutral(lastTextCodepoint_));
  const int length = partWordHasText() ? partWordTextEnd() - partWordTextBegin_ : 0;
  return TextTransform::startsWord(partWordBuffer + partWordTextBegin_, length, !goesOn);
}

bool ChapterHtmlSlimParser::appendPartWordCodepoint(const uint32_t cp, const uint32_t offset) {
  std::string bytes;  // four at most: no allocation
  utf8AppendCodepoint(bytes, cp);
  if (partWordBufferIndex + static_cast<int>(bytes.size()) > MAX_WORD_SIZE) {
    if (!flushPartWordBuffer()) return false;
    nextWordContinues = true;
  }
  for (const char byte : bytes) appendPartWordText(byte, offset);
  return true;
}

void ChapterHtmlSlimParser::closeRt() {
  rtDepth_ = -1;
  // consumeText collapsed the whitespace runs; the ends are trimmed here.
  std::string text = std::move(rubyText_);
  rubyText_.clear();
  // The census keeps a block's first word only, so a reading would find no bases to go over and be counted as text.
  if (census_) return;
  // A character cut by the byte cap is dropped whole, then the end is trimmed.
  text.resize(static_cast<size_t>(utf8SafeTruncateBuffer(text.data(), static_cast<int>(text.size()))));
  if (!text.empty() && text.back() == ' ') text.pop_back();

  ParsedText* target = wordTarget();
  bool taken = false;
  if (!text.empty() && target && rubyGroupStart_ != kNoRubyGroup) {
    if (target->size() > rubyGroupStart_) {
      const size_t tokens = target->size() - rubyGroupStart_;
      if (target->addRubyGroup(rubyGroupStart_, tokens, text)) {
        rubyGroupStart_ = target->size();
        rubyHasGroup_ = true;
        taken = true;
        if (currentTableCell && currentTableCell->text && currentTable && !currentTable->degraded &&
            !currentTable->rowDegraded) {
          currentTable->pendingRowBytes += TABLE_BUFFER_BYTES_PER_WORD;
          if (text.size() > TABLE_BUFFER_SSO_CAPACITY) currentTable->pendingRowBytes += text.size() + 1;
          if (currentTable->pendingRowBytes >= MAX_TABLE_ROW_BUFFER_BYTES && !degradeRowAtOpenCell("row size budget")) {
            return;
          }
        }
      }
    } else if (rubyHasGroup_ && target->appendRubyText(text)) {
      taken = true;
    }
  }
  if (!taken && !text.empty()) {
    // Nothing to put it over: the reading is text like any other, at the offset it had in the source.
    consumeText(this, text.c_str(), static_cast<int>(text.size()), rtVisibleOffset_, /*source=*/false);
    if (partWordBufferIndex > 0 && !flushPartWordBuffer()) return;
  }
  target = wordTarget();
  if (target && !target->isEmpty()) nextWordContinues = true;
  // A split inside this ruby took the group start with it; the bases still to come anchor at the block's new end.
  if (rubyDepth_ >= 0 && rubyGroupStart_ == kNoRubyGroup && target) rubyGroupStart_ = target->size();
}

// flush the contents of partWordBuffer to currentTextBlock
// The word ends at an inline tag: what follows is glued to it, as it is in the source. Whether a line may end at the
// seam is ParsedText::addWord's to say.
bool ChapterHtmlSlimParser::flushPartWordGlued() {
  if (!flushPartWordBuffer()) return false;
  nextWordContinues = true;
  return true;
}

bool ChapterHtmlSlimParser::flushPartWordBuffer() {
  partWordCjkCodepoints_ = 0;  // the run being counted ends with this flush
  partWordLastWasCjk_ = false;
  if (streamFailed) {
    partWordBufferIndex = 0;
    partWordControlsOnly_ = false;
    nextWordContinues = false;
    return false;
  }
  // Nothing but bidi controls: no word yet. They stay in the buffer and open the next one.
  if (partWordControlsOnly_) return true;
  // What this places ahead of the word (its list marker, a pending float) stands before the word,
  // wherever in the chunk the flush happens. A table row degraded here pins its own offsets.
  const PinnedPlacement atWord(*this, partWordVisibleOffset_);

  // Determine font style from depth-based tracking and CSS effective style
  const bool isBold = effectiveBold;
  const bool isItalic = italicUntilDepth < depth || effectiveItalic;
  const bool isUnderline = underlineUntilDepth < depth || effectiveUnderline;
  const bool isStrikethrough = strikethroughUntilDepth < depth || effectiveStrikethrough;

  // Combine style flags using bitwise OR
  EpdFontFamily::Style fontStyle = EpdFontFamily::REGULAR;
  if (isBold) {
    fontStyle = static_cast<EpdFontFamily::Style>(fontStyle | EpdFontFamily::BOLD);
  }
  if (isItalic) {
    fontStyle = static_cast<EpdFontFamily::Style>(fontStyle | EpdFontFamily::ITALIC);
  }
  if (isUnderline) {
    fontStyle = static_cast<EpdFontFamily::Style>(fontStyle | EpdFontFamily::UNDERLINE);
  }
  if (isStrikethrough) {
    fontStyle = static_cast<EpdFontFamily::Style>(fontStyle | EpdFontFamily::STRIKETHROUGH);
  }
  if (effectiveSup) {
    fontStyle = static_cast<EpdFontFamily::Style>(fontStyle | EpdFontFamily::SUP);
  } else if (effectiveSub) {
    fontStyle = static_cast<EpdFontFamily::Style>(fontStyle | EpdFontFamily::SUB);
  }
  if (effectiveSmallCaps) {
    fontStyle = static_cast<EpdFontFamily::Style>(fontStyle | EpdFontFamily::SMALL_CAPS);
  }

  if (waitingBox_) openWaitingBox();
  // The item's first word: its marker goes in front of it.
  emitPendingListMarker();

  // flush the buffer — route to table cell text when inside a <td>/<th>
  partWordBuffer[partWordBufferIndex] = '\0';
  // The CJK segment-break decisions are made here, where the word is whole: a SAX chunk may end
  // inside a codepoint, so consumeText can see half a character. They read the word's text, without the controls
  // around it (partWordTextBegin_).
  if (partWordBufferIndex > 0) {
    if (cjkSegmentBreakPending_) {
      // The line break before this word vanishes when the text on both sides is unspaced CJK, or
      // when a quote meets unspaced CJK (lastTextCodepoint_ is still the previous word's last
      // character): the word is glued to the previous one, and ParsedText turns the seam into a CJK
      // gap where the rules allow a break there.
      const uint32_t first =
          firstCodepointOf(partWordBuffer + partWordTextBegin_, partWordTextEnd() - partWordTextBegin_);
      if (utf8IsUnspacedCjk(first) || (isQuotationMark(first) && utf8IsUnspacedCjk(lastTextCodepoint_))) {
        nextWordContinues = true;
      }
      cjkSegmentBreakPending_ = false;
    }
    lastTextCodepoint_ = lastCodepointOf(partWordBuffer, partWordTextEnd());
  }
  const TokenBoundary::CodeRun codeRun = partWordBufferIndex > 0 ? takeCodeRun() : TokenBoundary::CodeRun::None;
  const bool keptSpaces = CssWhiteSpaces::keepsSpaces(whiteSpace_);
  if (keptSpaces) {
    for (int k = partWordTextBegin_; k < partWordTextEnd(); ++k) {
      if ((static_cast<uint8_t>(partWordBuffer[k]) & 0xC0) != 0x80) ++lineColumn_;
    }
  }
  // A word with CJK characters becomes up to one token per character, reserved at once. Charged only
  // after addWord, a run that takes the row past its budget would first double the cell's word lists
  // (256 to 512 entries, ~16 KB). Degrade the row before adding it instead; the word then goes in
  // behind the line that the open cell has kept. A word without CJK is one
  // token and keeps the check after addWord.
  if (currentTableCell && currentTableCell->text && currentTable && !currentTable->degraded &&
      !currentTable->rowDegraded) {
    if (const size_t bound = cjkTokenBound(partWordBuffer); bound > 0) {
      size_t charge = TABLE_BUFFER_BYTES_PER_WORD * bound;
      if (static_cast<size_t>(partWordBufferIndex) > TABLE_BUFFER_SSO_CAPACITY) charge += partWordBufferIndex + 1;
      if (currentTable->pendingRowBytes + charge >= MAX_TABLE_ROW_BUFFER_BYTES) {
        const bool continues = nextWordContinues;  // the degrade starts a text block, which clears it
        if (!degradeRowAtOpenCell("row size budget")) {
          partWordBufferIndex = 0;
          nextWordContinues = false;
          return false;
        }
        nextWordContinues = continues;
      }
    }
  }
  if (currentTableCell && currentTableCell->text) {
    // text is null only for a cell already consumed by the streaming path; currentTableCell is
    // cleared alongside that, so this is belt-and-braces against a future reordering.
    const size_t tokensBefore = currentTableCell->text->size();
    currentTableCell->text->addWord(partWordBuffer, fontStyle, false, nextWordContinues, effectiveSizePct,
                                    partWordVisibleOffset_, 0, effectiveTextEmphasis_, effectiveTextCombine_,
                                    keptSpaces, codeRun);
    // Charge every token the word became against the row budget (a CJK word is one per character).
    // Only a row still headed for the grid accumulates — a degraded cell is drained and freed at </td>.
    if (currentTable && !currentTable->degraded && !currentTable->rowDegraded) {
      currentTable->pendingRowBytes += TABLE_BUFFER_BYTES_PER_WORD * (currentTableCell->text->size() - tokensBefore);
      if (static_cast<size_t>(partWordBufferIndex) > TABLE_BUFFER_SSO_CAPACITY) {
        currentTable->pendingRowBytes += partWordBufferIndex + 1;
      }
      // A row past the budget cannot wait for the next <td> — a one-cell row has none. Drain here,
      // with the cell still open.
      if (currentTable->pendingRowBytes >= MAX_TABLE_ROW_BUFFER_BYTES) {
        if (!degradeRowAtOpenCell("row size budget")) {
          partWordBufferIndex = 0;
          nextWordContinues = false;
          return false;
        }
      }
    }
    // A cell laid out as the page's paragraphs has no such budget, and a nested table's cell can hold a chapter (#832):
    // it goes out in parts at the main block's threshold, its last line kept for the words to come, as a long block
    // does (splitLongBlock). Not inside a ruby, whose bases wait for their reading.
    currentTableCell->splitTextBytes += static_cast<uint32_t>(partWordBufferIndex);
    if (paragraphCellOpen() && rubyDepth_ < 0 &&
        (currentTableCell->text->size() > splitThresholdAfter(currentTableCell->splitKept) ||
         currentTableCell->splitTextBytes > kSplitTextBytes) &&
        !layOutParagraphCell(/*whole=*/false)) {
      partWordBufferIndex = 0;
      nextWordContinues = false;
      return false;
    }
  } else if (currentTextBlock && census_) {
    // Counted, and kept only as the block's first word: what follows depends on whether the block is empty, never on
    // its words, and a block that is never laid out must not grow with its paragraph. A run of kept spaces is no text:
    // a book's code would weigh its spaces into the body size.
    if (!carried_ && (!keptSpaces || partWordBuffer[partWordTextBegin_] != ' ')) countCensusWord(*census_);
    if (currentTextBlock->isEmpty()) {
      currentTextBlock->addWord(partWordBuffer, fontStyle, false, nextWordContinues, effectiveSizePct,
                                partWordVisibleOffset_);
    }
  } else if (currentTextBlock) {
    // The build's sample of the book's body size (setBuildCensus): the word as the census counts it, set as it is laid
    // out here, before the block's font is resolved, as there.
    if (buildCensus_ && !carried_ && (!keptSpaces || partWordBuffer[partWordTextBegin_] != ' ')) {
      countCensusWord(*buildCensus_);
    }
    // If a float image is pending and the block is still empty, attach it now so the
    // first word (and all subsequent words) are laid out beside the image.
    // This handles <p><img style="float:left"/>text...</p>: pendingInlineImage_ is set
    // while the block is empty, but no startNewTextBlock() fires before the first word.
    if (pendingInlineImage_.active && currentTextBlock->isEmpty()) {
      attachPendingFloatImage(currentTextBlock->getBlockStyle());
    }
    uint8_t fontSlot = 0;
    if (fontFamilies_) {
      noteWordFamily();
      fontSlot = fontFamilySlot(effectiveFontFamily_);
    }
    const bool newFontSlot = (currentTextBlock->fontSlotsUsed() & (1u << fontSlot)) == 0;
    currentTextBlock->addWord(partWordBuffer, fontStyle, false, nextWordContinues, effectiveSizePct,
                              partWordVisibleOffset_, fontSlot, effectiveTextEmphasis_, effectiveTextCombine_,
                              keptSpaces, codeRun);
    // A block laid out in parts has its font already: a family its later words bring in gets its face now.
    if (newFontSlot && wordFontsSize_.raw() != 0) resolveWordFont(fontSlot);

    // A split waits for a ruby that is open, up to kRubyGroupSlack tokens, so its group is made whole. It also waits
    // for the block to grow kSplitRegrowth tokens past what the last split kept (the last line): a line of more
    // than 96 tokens would otherwise leave the block above 96 and split it again on every following word. A kept
    // line of kSplitRegrowth tokens or fewer leaves the threshold at 96, as before. Long words (addresses, phrases of
    // a script without spaces) split it by their bytes before that.
    splitTextBytes_ += static_cast<uint32_t>(partWordBufferIndex);
    const size_t threshold = splitThreshold();
    if ((currentTextBlock->size() > threshold || splitTextBytes_ > kSplitTextBytes) &&
        !(rubyDepth_ >= 0 && currentTextBlock->size() <= threshold + kRubyGroupSlack) && !splitLongBlock()) {
      partWordBufferIndex = 0;
      nextWordContinues = false;
      return false;
    }
  }
  partWordBufferIndex = 0;
  nextWordContinues = false;
  flushedWordTarget_ = wordTarget();
  return true;
}

bool ChapterHtmlSlimParser::splitLongBlock() {
  // The bases waiting for their reading are the block's last tokens, and the layout keeps the last line: a base
  // that is still there after the split stays the start of its group.
  size_t pendingBases = kNoRubyGroup;
  if (rubyDepth_ >= 0 && rubyGroupStart_ <= currentTextBlock->size()) {
    pendingBases = currentTextBlock->size() - rubyGroupStart_;
  }
  if (rubyDepth_ >= 0) rubyGroupStart_ = kNoRubyGroup;
  if (!ensureHeapForTextLayout("long-block split", currentTextBlock.get())) return false;
  if (!placeWaitingRows()) return false;
  LOG_DBG("EHP", "Text block too long, splitting into multiple pages");
  auto& splitBlockStyle = currentTextBlock->getBlockStyle();
  // First layout of this block happens here, so resolve its font now; the later
  // makePages() call for the remainder is a no-op via fontResolved. Per-word sizes
  // are NOT folded mid-block: more words with the same span size may still stream
  // in after this flush, and folding now would double-scale them.
  resolveBlockFont(splitBlockStyle);
  // Before the float code below reads currentPageNextY: the first line starts under the spacing.
  if (!applyBlockTopSpacing()) {
    currentTextBlock.reset();
    return false;
  }

  // A long paragraph (>96 words) beside a tall float lays out here, bypassing
  // makePages(). Inject the active float so it keeps wrapping in this mid-block
  // flush too — otherwise its first chunk renders full-width over the image.
  const bool splitIsOriginating = static_cast<bool>(deferredPageImage_) || static_cast<bool>(deferredDropCapLine_);
  if (!splitIsOriginating && activeFloatBottom_ > 0 && currentPageNextY < activeFloatBottom_ &&
      splitBlockStyle.floatZoneCount == 0) {
    auto& z = splitBlockStyle.floatZones[splitBlockStyle.floatZoneCount++];
    z.top = activeFloatTop_;  // absolute image coordinates (no re-anchor below)
    z.bottom = activeFloatBottom_;
    z.width = activeFloatWidth_;
    z.isRight = activeFloatIsRight_;
  }

  const int horizontalInset = splitBlockStyle.totalHorizontalInset();
  const uint16_t effectiveWidth =
      (horizontalInset < viewportWidth) ? static_cast<uint16_t>(viewportWidth - horizontalInset) : viewportWidth;
  const int splitLineHeight = (splitBlockStyle.floatZoneCount > 0) ? effectiveLineHeight(splitBlockStyle) : 0;
  // Re-anchor only the originating block's zone to the first line; injected
  // zones already carry absolute image coordinates and must not be moved.
  if (splitIsOriginating && splitBlockStyle.floatZoneCount > 0) {
    for (int zi = 0; zi < splitBlockStyle.floatZoneCount; ++zi) {
      const int imgH = splitBlockStyle.floatZones[zi].bottom - splitBlockStyle.floatZones[zi].top;
      splitBlockStyle.floatZones[zi].top = static_cast<int16_t>(currentPageNextY);
      splitBlockStyle.floatZones[zi].bottom = static_cast<int16_t>(currentPageNextY + imgH);
    }
    // As in makePages(): the top spacing moved the float below where it was attached, and the
    // blocks after this one wrap against the active-float extent, so it must move too.
    activeFloatTop_ = static_cast<int16_t>(currentPageNextY);
    activeFloatBottom_ = static_cast<int16_t>(
        currentPageNextY + (splitBlockStyle.floatZones[0].bottom - splitBlockStyle.floatZones[0].top));
  }
  endFloatRowsWithThePage(splitBlockStyle, splitLineHeight);
  // The bases are counted from the end below: the pass must not merge them (deviation 7) before their reading
  // makes them a group.
  if (pendingBases != kNoRubyGroup) currentTextBlock->keepUnmergedFrom(currentTextBlock->size() - pendingBases);
  resolveBackupFont(*currentTextBlock);
  const bool laidOut = currentTextBlock->layoutAndExtractLines(
      renderer, fontId, effectiveWidth,
      [this](std::unique_ptr<TextBlock> textBlock, const bool lineEndsWithHyphenatedWord,
             const bool suppressHyphenationRetry) {
        return addLineToPage(std::move(textBlock), lineEndsWithHyphenatedWord, suppressHyphenationRetry,
                             currentTextBlock->lastLineVisibleOffset(), currentTextBlock->lastLineNextOffset(),
                             currentTextBlock->lastLineTextEnd(), currentTextBlock->lastLineTokenCount());
      },
      false, static_cast<int16_t>(currentPageNextY), splitLineHeight);
  if (!laidOut) {
    stopForHeap("a line", sizeof(TextBlock));
    return false;
  }
  if (pendingBases <= currentTextBlock->size()) rubyGroupStart_ = currentTextBlock->size() - pendingBases;
  splitKeptTokens_ = currentTextBlock->size();
  splitTextBytes_ = 0;
  applySplitCapacity();
  // emitPage() clears floatZoneCount mid-layout when the page overflows — that's
  // intentional: lines on the continuation page should not be narrowed for an
  // image that lives on the previous page.
  return true;
}

bool ChapterHtmlSlimParser::keepBidiControl(const char* bytes, const int length) {
  if (partWordControlsOnly_) {
    if (partWordBufferIndex + length > kMaxHeldControlBytes) return true;  // the run is cut there
  } else if (partWordBufferIndex + length > MAX_WORD_SIZE) {
    // A full word goes out first, the next chunk glued to it, as at the overflow in consumeText.
    if (!flushPartWordBuffer()) return false;
    nextWordContinues = true;
  }
  if (partWordBufferIndex == 0) partWordControlsOnly_ = true;
  memcpy(partWordBuffer + partWordBufferIndex, bytes, static_cast<size_t>(length));
  partWordBufferIndex += length;
  return true;
}

// The 3 UTF-8 bytes of the bidi control `cp` (U+202A-202E or U+2066-2069) at `out`.
static void encodeBidiControl(const uint32_t cp, char* const out) {
  out[0] = static_cast<char>(0xE0 | (cp >> 12));
  out[1] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
  out[2] = static_cast<char>(0x80 | (cp & 0x3F));
}

void ChapterHtmlSlimParser::appendBidiControl(const uint32_t cp) {
  if (partWordHasText() && partWordBufferIndex + 3 > MAX_WORD_SIZE) {
    // A full word goes out first, the next chunk glued to it, as at the overflow in consumeText.
    if (!flushPartWordBuffer()) return;
    nextWordContinues = true;
  }
  if (partWordBufferIndex == 0) partWordControlsOnly_ = true;
  encodeBidiControl(cp, partWordBuffer + partWordBufferIndex);
  partWordBufferIndex += 3;
}

void ChapterHtmlSlimParser::openBidiEdge(const CssStyle& style, const bool inlineElement) {
  // Where the element's text is not laid out, it has no text to bracket.
  if (skipTextUntilDepth <= depth || rtDepth_ >= 0 || svgDepth > 0 || pendingDropCap_.active) {
    return;
  }
  // CSS Writing Modes 3, 2.4.2. `rtl` and `ltr` are the computed direction; isolate's FSI takes auto or none.
  constexpr uint32_t kLre = 0x202A, kRle = 0x202B, kPdf = 0x202C, kLro = 0x202D, kRlo = 0x202E;
  constexpr uint32_t kLri = 0x2066, kRli = 0x2067, kFsi = 0x2068, kPdi = 0x2069;
  const CssDirection direction = elementFlow_.direction;
  const bool rtl = direction == CssDirection::Rtl;
  BidiEdge edge;
  edge.depth = static_cast<int16_t>(depth);
  const auto set = [&](const std::initializer_list<uint32_t> open, const std::initializer_list<uint32_t> close) {
    for (const uint32_t cp : open) edge.openers[edge.openerCount++] = static_cast<uint16_t>(cp);
    for (const uint32_t cp : close) edge.closers[edge.count++] = cp;
  };
  switch (style.unicodeBidi) {
    case CssUnicodeBidi::Embed:
      if (inlineElement) set({rtl ? kRle : kLre}, {kPdf});
      break;
    case CssUnicodeBidi::Isolate:
      if (inlineElement) {
        set({direction == CssDirection::Ltr ? kLri : rtl ? kRli : kFsi}, {kPdi});
      }
      break;
    case CssUnicodeBidi::BidiOverride:
      set({rtl ? kRlo : kLro}, {kPdf});
      break;
    case CssUnicodeBidi::IsolateOverride:
      if (inlineElement) {
        set({kFsi, rtl ? kRlo : kLro}, {kPdf, kPdi});
      } else {
        set({rtl ? kRlo : kLro}, {kPdf});
      }
      break;
    case CssUnicodeBidi::Plaintext:
      if (inlineElement) set({kFsi}, {kPdi});
      break;
    default:
      break;
  }
  if (edge.openerCount == 0) return;
  // Nested past the stack, or past the room a run of held controls has (a word's text takes any), the element inserts
  // nothing: a missing level is better than an opener no closer ends.
  if (bidiEdgeCount_ == kMaxFlowEntries) return;
  if (!partWordHasText() && partWordBufferIndex + 3 * edge.openerCount > kMaxHeldControlBytes) return;
  for (uint8_t i = 0; i < edge.openerCount; ++i) appendBidiControl(edge.openers[i]);
  bidiEdges_[bidiEdgeCount_++] = edge;
}

void ChapterHtmlSlimParser::enterBlockInBidiEdges() {
  for (uint8_t i = 0; i < bidiEdgeCount_; ++i) {
    if (bidiEdges_[i].blockDepth == 0) bidiEdges_[i].blockDepth = static_cast<int16_t>(depth);
  }
}

void ChapterHtmlSlimParser::reopenBidiEdges() {
  for (uint8_t i = 0; i < bidiEdgeCount_; ++i) {
    BidiEdge& edge = bidiEdges_[i];
    if (edge.blockDepth != 0) continue;
    if (partWordHasText() || partWordBufferIndex + 3 * edge.openerCount > kMaxHeldControlBytes) break;
    for (uint8_t j = 0; j < edge.openerCount; ++j) appendBidiControl(edge.openers[j]);
    edge.count = edge.openerCount;  // every element closes what it opens, control for control
  }
}

void ChapterHtmlSlimParser::closeBidiEdges(const int elementDepth) {
  for (uint8_t i = 0; i < bidiEdgeCount_; ++i) {
    if (bidiEdges_[i].blockDepth >= elementDepth) bidiEdges_[i].blockDepth = 0;
  }
  if (bidiEdgeCount_ == 0 || bidiEdges_[bidiEdgeCount_ - 1].depth < elementDepth) return;
  // The closers end the word they follow. When a nested element's end tag sent that word out already and only tags and
  // controls came since (flushedWordTarget_), they go onto its last token, with any controls held after it, rather
  // than open the next word past a space the element does not hold. A no-break space ending the word stays its own
  // token, and the closers are held for the word glued after it.
  ParsedText* const ended = !partWordHasText() && flushedWordTarget_ != nullptr && flushedWordTarget_ == wordTarget()
                                ? flushedWordTarget_
                                : nullptr;
  if (ended != nullptr && partWordControlsOnly_ &&
      ended->appendControlToLastToken(std::string_view(partWordBuffer, static_cast<size_t>(partWordBufferIndex)))) {
    partWordBufferIndex = 0;
    partWordControlsOnly_ = false;
  }
  // A closer always goes in, past kMaxHeldControlBytes too: its opener is in the paragraph, and the run of held
  // controls stays bounded, as no opener goes in past it and each open edge closes once.
  while (bidiEdgeCount_ > 0 && bidiEdges_[bidiEdgeCount_ - 1].depth >= elementDepth) {
    const BidiEdge& edge = bidiEdges_[--bidiEdgeCount_];
    for (uint8_t i = 0; i < edge.count; ++i) {
      char closer[3];
      encodeBidiControl(edge.closers[i], closer);
      if (ended == nullptr || partWordBufferIndex > 0 ||
          !ended->appendControlToLastToken(std::string_view(closer, sizeof(closer)))) {
        appendBidiControl(edge.closers[i]);
      }
    }
  }
}

uint32_t ChapterHtmlSlimParser::adjacentCodepoint() const {
  if (partWordHasText()) return lastCodepointOf(partWordBuffer, partWordTextEnd());
  return nextWordContinues ? lastTextCodepoint_ : 0;
}

void ChapterHtmlSlimParser::openQuote() {
  // The census weighs the book's text, and a deeper quotation than any book has goes without marks.
  if (census_ || openQuoteCount_ == kMaxQuotes) return;
  const bool resumed = resume_ != nullptr;
  openQuotes_[openQuoteCount_++] = {depth, resumed ? OpenQuote::State::Resumed : OpenQuote::State::Waiting};
  if (!resumed) ++waitingQuotes_;
}

void ChapterHtmlSlimParser::markQuotes(const uint32_t next, const uint32_t offset) {
  const uint8_t first = static_cast<uint8_t>(openQuoteCount_ - std::exchange(waitingQuotes_, 0));
  // Many books write the marks themselves, inside the element or around it, against a reader that sets none.
  const bool inside = opensQuotation(next);
  const uint32_t before = adjacentCodepoint();
  const bool around = before != 0x201D && opensQuotation(before);  // ” ends the quotation before
  for (uint8_t i = first; i < openQuoteCount_; ++i) {
    if (inside || (around && i == first)) {
      openQuotes_[i].state = OpenQuote::State::Plain;
      continue;
    }
    openQuotes_[i].state = OpenQuote::State::Marked;
    const QuotationMarks& marks = *typography_.quotationMarks;
    const char* const mark = i % 2 == 0 ? marks.open : marks.innerOpen;
    consumeText(this, mark, static_cast<int>(strlen(mark)), offset, /*source=*/false);
  }
}

void ChapterHtmlSlimParser::closeQuotes(const int elementDepth) {
  while (openQuoteCount_ > 0 && openQuotes_[openQuoteCount_ - 1].depth >= elementDepth) {
    const uint8_t level = --openQuoteCount_;
    const OpenQuote::State state = openQuotes_[level].state;
    if (state == OpenQuote::State::Waiting) --waitingQuotes_;
    if (state == OpenQuote::State::Waiting || state == OpenQuote::State::Plain) continue;
    const bool inWord = partWordHasText();
    // Whether the book writes its own was seen where a resumed one began.
    if (state == OpenQuote::State::Resumed && closesQuotation(inWord ? adjacentCodepoint() : lastTextCodepoint_)) {
      continue;
    }
    // The mark ends the quotation's last word, over a space or a paragraph's end between them. After a table or a
    // picture there is no word, and it would stand on a line alone.
    const ParsedText* const target = wordTarget();
    if (!inWord && (target == nullptr || target->isEmpty())) continue;
    const bool spaceFollows = !inWord && !nextWordContinues;
    if (!inWord) nextWordContinues = true;
    const QuotationMarks& marks = *typography_.quotationMarks;
    const char* const mark = level % 2 == 0 ? marks.close : marks.innerClose;
    consumeText(this, mark, static_cast<int>(strlen(mark)), visibleTextOffset_, /*source=*/false);
    if (spaceFollows && partWordHasText() && !flushPartWordBuffer()) return;
  }
}

bool ChapterHtmlSlimParser::releaseHeldJoiner(const uint32_t offset, const int nextLen) {
  const uint32_t joiner = heldJoiner_;
  heldJoiner_ = 0;
  if (partWordBufferIndex + 3 + nextLen > MAX_WORD_SIZE) {
    if (!flushPartWordBuffer()) return false;
    nextWordContinues = true;  // the word goes on in the next token: glued, no space
  }
  // E2 80 8C or E2 80 8D. The first byte sets the word's offset only when the joiner opens it: at the code point after.
  appendPartWordText('\xE2', offset);
  appendPartWordText('\x80', offset);
  appendPartWordText(joiner == 0x200D ? '\x8D' : '\x8C', offset);
  return true;
}

void ChapterHtmlSlimParser::settleHeldJoiner() {
  if (heldJoiner_ == 0) return;
  const uint32_t joiner = heldJoiner_;
  heldJoiner_ = 0;
  const char bytes[3] = {'\xE2', '\x80', joiner == 0x200D ? '\x8D' : '\x8C'};
  if (partWordHasText()) {
    if (partWordBufferIndex + 3 <= MAX_WORD_SIZE) {
      for (const char byte : bytes) appendPartWordText(byte, partWordVisibleOffset_);
      return;
    }
    // No room left in the buffer: the word goes out now, and the joiner ends its last token below, as at an inline
    // end. It stays in the token of the letter before it (a chillu's virama), and opens no token of its own.
    if (!flushPartWordBuffer()) return;
  }
  // The word went out at an inline end (</b>) and only tags and controls came since: the joiner ends its last token,
  // ahead of any controls held after it. It counts nowhere, so the token's offset stays.
  ParsedText* const ended =
      flushedWordTarget_ != nullptr && flushedWordTarget_ == wordTarget() ? flushedWordTarget_ : nullptr;
  if (ended == nullptr) return;
  ended->appendControlToLastToken(std::string_view(bytes, sizeof(bytes)));
}

void ChapterHtmlSlimParser::deliverSplitTail() {
  if (splitTailLen_ == 0) return;
  const int length = splitTailLen_;
  splitTailLen_ = 0;
  const bool source = xpathBodyDepth >= 0 && nonVisibleTextDepth_ == 0;
  consumeText(this, splitTail_, length, splitTailOffset_, source);
}

bool ChapterHtmlSlimParser::addNoBreakSpace(const uint32_t offset) {
  if (betweenTableParts()) {  // as white space there: a blank line between two rows is nothing to read
    if (partWordBufferIndex > 0 && !flushPartWordBuffer()) return false;
    nextWordContinues = false;
    return true;
  }
  // Controls held for the next word wait out the space: " " stays the token ParsedText knows as a no-break space. The
  // copy takes all a held run can be, kMaxHeldControlBytes and the closers of the open elements' markup, which go in
  // past it (closeBidiEdges), whatever the buffer holds.
  constexpr int kMaxHeldBytes = kMaxHeldControlBytes + 2 * 3 * kMaxFlowEntries;
  char held[kMaxHeldBytes];
  const int heldBytes = partWordControlsOnly_ ? std::min(partWordBufferIndex, kMaxHeldBytes) : 0;
  if (heldBytes > 0) {
    memcpy(held, partWordBuffer, static_cast<size_t>(heldBytes));
    partWordBufferIndex = 0;
    partWordControlsOnly_ = false;
  } else if (partWordBufferIndex > 0 && !flushPartWordBuffer()) {
    return false;
  }
  partWordBuffer[0] = ' ';
  partWordBuffer[1] = '\0';
  partWordBufferIndex = 1;
  partWordTextBegin_ = 0;
  partWordTextEnd_ = 1;
  partWordVisibleOffset_ = offset;
  nextWordContinues = true;  // Attach space to previous word (no break).
  if (!flushPartWordBuffer()) return false;
  nextWordContinues = true;  // Next real word attaches to this space (no break).
  if (heldBytes > 0) {
    memcpy(partWordBuffer, held, static_cast<size_t>(heldBytes));
    partWordBufferIndex = heldBytes;
    partWordControlsOnly_ = true;
  }
  return true;
}

bool ChapterHtmlSlimParser::addKeptSpaces(const char* const run, const int length, const uint32_t offset) {
  // As at a no-break space: controls held for the next word wait out the run.
  constexpr int kMaxHeldBytes = kMaxHeldControlBytes + 2 * 3 * kMaxFlowEntries;
  char held[kMaxHeldBytes];
  const int heldBytes = partWordControlsOnly_ ? std::min(partWordBufferIndex, kMaxHeldBytes) : 0;
  if (heldBytes > 0) {
    memcpy(held, partWordBuffer, static_cast<size_t>(heldBytes));
    partWordBufferIndex = 0;
    partWordControlsOnly_ = false;
  } else if (partWordBufferIndex > 0 && !flushPartWordBuffer()) {
    return false;
  }
  // The run's columns, counted once the word before it is: a tab runs to the next stop. CSS treats a carriage return as
  // a space.
  int columns = 0;
  for (int i = 0; i < length; ++i) {
    columns += run[i] == '\t' ? kTabColumns - (lineColumn_ + columns) % kTabColumns : 1;
  }
  while (columns > 0) {
    const int n = std::min(columns, MAX_WORD_SIZE);
    memset(partWordBuffer, ' ', static_cast<size_t>(n));
    partWordBuffer[n] = '\0';
    partWordBufferIndex = n;
    partWordTextBegin_ = 0;
    partWordTextEnd_ = n;
    partWordVisibleOffset_ = offset;
    if (!flushPartWordBuffer()) return false;
    columns -= n;
  }
  if (heldBytes > 0) {
    memcpy(partWordBuffer, held, static_cast<size_t>(heldBytes));
    partWordBufferIndex = heldBytes;
    partWordControlsOnly_ = true;
  }
  return true;
}

void ChapterHtmlSlimParser::noteElementOnPage(const uint32_t offset) {
  if (currentPageVisibleOffsetSet_) return;
  currentPageVisibleOffset_ = offset;
  currentPageVisibleOffsetSet_ = true;
  // Empty pages emitted just before this one start where this element does.
  for (size_t i = paragraphLutPerPage.size() - pageStartsAwaitingElement_; i < paragraphLutPerPage.size(); ++i) {
    paragraphLutPerPage[i].visibleTextOffset = offset;
  }
  pageStartsAwaitingElement_ = 0;
}

bool ChapterHtmlSlimParser::lookupVisibleOffsetInActiveBuild(const uint32_t offset, uint16_t& page) const {
  // Pages waiting for their first element hold a stand-in start, not a real one.
  const size_t settled = paragraphLutPerPage.size() - pageStartsAwaitingElement_;
  for (size_t i = 0; i < settled; ++i) {
    if (paragraphLutPerPage[i].visibleTextOffset > offset) {
      page = i > 0 ? static_cast<uint16_t>(i - 1) : 0;
      return true;
    }
  }
  return false;
}

std::optional<uint16_t> ChapterHtmlSlimParser::pageOfLaidOutText(const uint32_t offset) const {
  // Pages waiting for their first element hold a stand-in start, not a real one.
  const size_t settled = paragraphLutPerPage.size() - pageStartsAwaitingElement_;
  // The last page that starts at the text or before it.
  size_t from = 0;
  for (size_t end = settled; from + 1 < end;) {
    const size_t middle = (from + end) / 2;
    (paragraphLutPerPage[middle].visibleTextOffset <= offset ? from : end) = middle;
  }
  const auto page = static_cast<uint16_t>(from);
  if (from + 1 < settled) return page;
  if (currentPageVisibleOffsetSet_ && currentPageVisibleOffset_ > offset) return page;
  if (offset >= textLaidOutTo_) return std::nullopt;
  return currentPageVisibleOffsetSet_ ? static_cast<uint16_t>(completedPageCount) : page;
}

bool ChapterHtmlSlimParser::lookupPageStartInActiveBuild(const uint16_t page, uint32_t& offset) const {
  if (page >= paragraphLutPerPage.size() - pageStartsAwaitingElement_) return false;
  offset = paragraphLutPerPage[page].visibleTextOffset;
  return true;
}

bool ChapterHtmlSlimParser::needsNextPage(const int height, const int bottom) {
  if (!currentPage || currentPageNextY + height <= bottom) return false;
  if (!currentPage->elements.empty()) return true;
  currentPageNextY = 0;
  lastBlockMarginBottom = 0;
  if (!boxScopes_.empty()) seatBoxesOnNewPage();
  return false;
}

bool ChapterHtmlSlimParser::makeRoomFor(const int height, BlockStyle* const under) {
  if (!ensurePage()) return false;
  const int space = under != nullptr ? spaceAbove(*under) : 0;
  if (currentPageNextY + space + height <= viewportHeight) return true;
  if (needsNextPage(space + height, viewportHeight)) {
    emitPage(PageEnd::Full);
    if (!currentPage) return false;  // no heap for the next page: emitPage stopped the build
  }
  if (under != nullptr) {
    under->marginTop = 0;
    under->paddingTop = 0;
  }
  return true;
}

int ChapterHtmlSlimParser::spaceAbove(const BlockStyle& style) const {
  // CSS margin collapsing: gap between adjacent blocks = max(prevMarginBottom, thisMarginTop). lastBlockMarginBottom
  // was already added after the previous block; subtract the overlap.
  const int margin = std::max<int>(style.marginTop, 0);
  return margin - std::min<int>(lastBlockMarginBottom, margin) + std::max<int>(style.paddingTop, 0);
}

void ChapterHtmlSlimParser::goDown(const int by) {
  // Past the page's end is past it, however far.
  currentPageNextY = static_cast<int16_t>(std::min<int>(currentPageNextY + by, 2 * viewportHeight));
}

bool ChapterHtmlSlimParser::placeSpaceAbove(const int ownMargin) {
  if (layoutFailed) return false;
  if (census_) return true;
  BlockStyle space;
  if (currentTextBlock && currentTextBlock->isEmpty()) {
    BlockStyle& held = currentTextBlock->getBlockStyle();
    space.marginTop = std::max<int16_t>(held.marginTop, 0);
    space.paddingTop = held.paddingTop;
    held.marginTop = 0;
    held.paddingTop = 0;
    if (resumeTop_) currentTextBlock->startParagraph();  // text after it is no rest of the page before
  }
  // On a page a preview resumes at, that space was lost to the page break before it, or is on the page before a break
  // of the book's own; what stands here has its own margin after such a break.
  const bool resumedTop = takeResumedTop();
  if (resumedTop) space.clearVerticalSpacing();
  if (!resumedTop || resumedAtBreak_) {
    space.marginTop = std::max(space.marginTop, static_cast<int16_t>(std::min<int>(ownMargin, viewportHeight)));
  }
  const int height = spaceAbove(space);
  if (height == 0) return true;
  if (!ensurePage()) return false;
  goDown(height);
  lastBlockMarginBottom = space.paddingTop > 0 ? 0 : std::max(lastBlockMarginBottom, space.marginTop);
  return true;
}

void ChapterHtmlSlimParser::placeSpaceBelow(const BlockStyle& style) {
  const int16_t margin = std::max<int16_t>(style.marginBottom, 0);
  goDown(margin - std::min(lastBlockMarginBottom, margin) + std::max<int>(style.paddingBottom, 0));
  lastBlockMarginBottom = std::max(lastBlockMarginBottom, margin);
}

void ChapterHtmlSlimParser::placeExtraGap(const GapUnder under, const int lineHeight) {
  if (!extraParagraphSpacing) return;
  const int16_t from = currentPageNextY;
  goDown(lineHeight / 2);
  extraGap_ = static_cast<int16_t>(currentPageNextY - from);
  extraGapEnd_ = currentPageNextY;
  extraGapUnder_ = under;
}

void ChapterHtmlSlimParser::placeExtraGap(const GapUnder under) {
  placeExtraGap(under, lineCompression.apply(renderer.getLineHeight(fontId)));
}

bool ChapterHtmlSlimParser::takeBackGapUnderPicture() {
  if (extraGapUnder_ != GapUnder::Picture || extraGapEnd_ != currentPageNextY) return false;
  currentPageNextY = static_cast<int16_t>(currentPageNextY - extraGap_);
  extraGapEnd_ = -1;
  return true;
}

// Emit the current page, keeping paragraphLutPerPage and completedPageCount in lockstep.
// Callers must ensure currentPage is non-null and carries content; the helper resets
// currentPage to a fresh Page and zeroes currentPageNextY so the caller can keep building.
void ChapterHtmlSlimParser::emitPage(const PageEnd end) {
  // Rows packed for a table fragment were laid out for this page, in its arena block, which this emit rewinds: carried
  // over to the next page they would be written and destroyed from overwritten bytes, their lines' arena flags read
  // back as heap pointers to free. What goes into the page's flow places them first (placeWaitingRows), and a page
  // break before a TOC anchor and an <hr> are not taken inside a table. Should a page still end above them, they are
  // dropped while their bytes are live and the build stops, its pages kept. A heap build places them on the next page.
  if (buildArena_ != nullptr && tableRowsWait()) {
    currentTable->packer.reset();
    LOG_ERR("EHP", "On page %d, the page is emitted under a table's packed rows; dropped, stopping the parse",
            completedPageCount);
    streamFailed = true;
    layoutFailed = true;
    saxParser_.stop();
  }
  carriedTop_ = false;
  if (!boxScopes_.empty() && currentPage) sliceBoxesAtPageEnd();
  if (currentPage) linkPicturesOnPage();
  if (pageFill_ && currentPage && end == PageEnd::Full) fillPage();
  // A page with no noted element (nothing but spacing) starts where the next element does, which
  // noteElementOnPage fills in. The counter stands in only if no element ever follows; taken now,
  // mid-chunk, it could lie past the next page's first word.
  const bool awaitingElement = !currentPageVisibleOffsetSet_;
  const uint32_t start = awaitingElement ? visibleTextOffset_ : currentPageVisibleOffset_;
  currentPageVisibleOffsetSet_ = false;
  if (completedPageCount == 1) {
    secondPageStartsWithText_ = pageStartsWithText_;
    secondPageStartsAtBreak_ = pageStartsAtBreak_;
  }
  pageStartsWithText_ = false;
  pageStartsAtBreak_ = false;
  // Both of these borrow elements of the page being handed off, so they must be dropped
  // before it goes -- and the deferred yPos update is moot on a fresh page anyway (a drop
  // cap stays on the emitted page).
  deferredPageImage_ = nullptr;
  deferredDropCapLine_ = nullptr;
  // A vertical page draws in the turned frame across the block extent its columns fill: the reader's viewport width,
  // which the swap made this parser's height.
  if (vertical_) {
    currentPage->verticalBlockExtent = static_cast<uint16_t>(viewportHeight - columnShift());
    // A page of images alone is centred across that extent here: the reader's own centring moves a page along its y,
    // which on a vertical page is along the column, while the block extent is known at build.
    const int shift = currentPage->imageOnlyCentringOffset(viewportHeight);
    if (shift > 0) {
      for (auto& element : currentPage->elements) element->yPos = static_cast<int16_t>(element->yPos + shift);
    }
  }
  // The page is handed over only once both tables have its entry, so this table, the consumer's
  // and completedPageCount move in lockstep or not at all.
  if (pageTableFull_ || !paragraphLutPerPage.push_back({start, xpathParagraphIndex, xpathListItemIndex})) {
    stopOnFullPageTable();
  } else if (!completePageFn(std::move(currentPage))) {
    paragraphLutPerPage.pop_back();
    stopOnFullPageTable();
  } else {
    if (awaitingElement) pageStartsAwaitingElement_++;  // bounded by MAX_PAGES_PER_SECTION
    completedPageCount++;
    textOnPagesTo_ = textLaidOutTo_;
  }
  releasePageBlock();  // the page and its lines are gone: rewind their arena bytes
  // The load side refuses a section past this many pages; stop here with the truncated status
  // (the pages so far are kept) rather than build a cache that is rebuilt on every open.
  if (completedPageCount >= Page::MAX_PAGES_PER_SECTION && !streamFailed) {
    noteCapOverflow(kCapPagesPerSection, "pages per section");
    streamFailed = true;
    layoutFailed = true;
    saxParser_.stop();
  }
  currentPage.reset();
  if (ensurePage()) heapReserveFor(currentPage->elements, Page::TYPICAL_ELEMENTS);  // a hint: push_back asks again
  currentPageNextY = 0;
  lastBlockMarginBottom = 0;
  paragraphLinesOnPage_ = 0;
  lastGlyphBottom_ = 0;
  lineIsLast_ = false;
  linesEnd_ = 0;
  columnLead_ = 0;
  columnsEnd_ = 0;
  extraGapEnd_ = -1;
  if (!boxScopes_.empty()) seatBoxesOnNewPage();
  lineImagesOnPage_ = 0;

  // A floated image never crosses a page boundary, so any active float ended on the
  // page we just emitted. Clear it and drop stale float zones from the block that
  // continues onto the new page, so its lines are not indented for a prior image.
  activeFloatTop_ = 0;
  activeFloatBottom_ = 0;
  if (currentTextBlock) {
    currentTextBlock->getBlockStyle().floatZoneCount = 0;
  }
}

ChapterHtmlSlimParser::BoxPlan ChapterHtmlSlimParser::planBox(const char* name, const CssStyle& cssStyle,
                                                              const bool floated, const BlockStyle& style) const {
  BoxPlan plan;
  // Publisher styling, so only with the book's style on; with it off, only a fieldset's own outline, which is the
  // browser's styling, as a heading's size is, and the bar beside a <pre>, which is the reader's (addCodeBar). Not in a
  // table: its cells are laid out apart from the page, and their text has no place for a frame of its own (the grid
  // draws theirs).
  const bool ownBox = strcmp(name, "fieldset") == 0 || (codeStyle_ && strcmp(name, "pre") == 0);
  if (!embeddedStyle && !ownBox) return plan;
  if (census_ || currentTable || !cssStyle.box.drawn()) return plan;
  if (boxScopes_.size() >= kMaxBoxScopes) return plan;
  // The elements laid out as blocks of their own: headings, block tags, the containers, and a display:block span
  // where startElement opens one (one at a time).
  const bool blockSpan = strcmp(name, "span") == 0 && cssStyle.hasDisplay() && cssStyle.display == CssDisplay::Block &&
                         !floated && blockSpan_.depth == INT_MAX;
  const bool block = matches(name, HEADER_TAGS, NUM_HEADER_TAGS) ||
                     (matches(name, BLOCK_TAGS, NUM_BLOCK_TAGS) && strcmp(name, "br") != 0) ||
                     matches(name, INSET_CONTAINER_TAGS, NUM_INSET_CONTAINER_TAGS) || blockSpan;
  if (!block) return plan;
  BoxScope& box = plan.scope;
  box.depth = depth;
  box.floated = floated;
  box.shaded = cssStyle.box.shaded();
  for (uint8_t i = 0; i < 4; ++i) {
    const auto side = static_cast<CssBox::Side>(i);
    box.edges[i] = {cssStyle.box.drawnWidth(side), cssStyle.box.style(side)};
  }
  // The border sits between margin and padding, so it joins the padding; and text keeps a gap from a drawn side (or
  // from the edge of a shade) even where the book sets no padding.
  const auto pad = [&box](const int16_t padding, const CssBox::Side side) {
    const uint8_t border = box.edges[side].width;
    if (border == 0 && !box.shaded) return padding;
    return static_cast<int16_t>(std::max(padding, kBoxMinGap) + border);
  };
  box.padTop = pad(std::max<int16_t>(style.paddingTop, 0), CssBox::Top);
  box.padBottom = pad(std::max<int16_t>(style.paddingBottom, 0), CssBox::Bottom);
  box.padLeft = pad(style.paddingLeft, CssBox::Left);
  box.padRight = pad(style.paddingRight, CssBox::Right);
  plan.extraLeft = static_cast<int16_t>(box.padLeft - style.paddingLeft);
  plan.extraRight = static_cast<int16_t>(box.padRight - style.paddingRight);
  plan.boxed = true;
  return plan;
}

void ChapterHtmlSlimParser::holdBox(const BoxPlan& plan, const BlockStyle& style) {
  if (!currentTextBlock || !currentTextBlock->isEmpty()) return;
  WaitingBox box;
  box.plan = plan;
  box.y = currentPageNextY;
  box.page = static_cast<uint16_t>(completedPageCount);
  const BlockStyle& pending = currentTextBlock->getBlockStyle();
  box.marginAbove = pending.marginTop;
  // The element's own is the frame's to place (BoxScope::padTop).
  box.paddingAbove = static_cast<int16_t>(std::max(0, pending.paddingTop - std::max<int>(style.paddingTop, 0)));
  waitingBox_ = box;
}

void ChapterHtmlSlimParser::openWaitingBox() {
  const WaitingBox box = *waitingBox_;
  waitingBox_.reset();
  if (currentTable || !currentTextBlock || !currentTextBlock->isEmpty()) return;
  if (currentPageNextY != box.y || completedPageCount != box.page) return;
  // Beside a picture or a drop cap the text has no column of its own to frame.
  if (pendingInlineImage_.active || !earlierFloats_.empty() || activeFloatBottom_ > currentPageNextY ||
      deferredPageImage_ || deferredDropCapLine_) {
    return;
  }
  BlockStyle& style = currentTextBlock->getBlockStyle();
  // An <aside>'s or a <section>'s own text, in no paragraph, stands in the column around it: the frame would run
  // through the text.
  const BoxScope& scope = box.plan.scope;
  const int insideLeft = scope.left + scope.padLeft - box.plan.extraLeft;
  const int insideRight = scope.right - scope.padRight + box.plan.extraRight;
  if (style.leftInset() < insideLeft || viewportWidth - style.rightInset() > insideRight) return;
  style.paddingLeft = static_cast<int16_t>(style.paddingLeft + box.plan.extraLeft);
  style.paddingRight = static_cast<int16_t>(style.paddingRight + box.plan.extraRight);
  for (BlockInsetEntry& inset : blockInsetStack_) {
    if (inset.depth != box.plan.scope.depth) continue;
    inset.left = static_cast<int16_t>(inset.left + box.plan.extraLeft);
    inset.right = static_cast<int16_t>(inset.right + box.plan.extraRight);
  }
  style.marginTop = box.marginAbove;
  style.paddingTop = box.paddingAbove;
  openBox(scope);
  style.marginTop = box.marginInside;
  style.paddingTop = box.paddingInside;
}

void ChapterHtmlSlimParser::dropFloatedBoxes() {
  std::erase_if(boxScopes_, [](const BoxScope& box) { return box.floated; });
}

void ChapterHtmlSlimParser::addCodeBar(CssStyle& style) const {
  const bool right = startSideIsRight();
  const CssBox::Side side = right ? CssBox::Right : CssBox::Left;
  if (!style.box.hasWidth(side)) style.box.setWidth(side, kCodeBarWidth);
  if (!style.box.hasStyle(side)) style.box.setStyle(side, CssBorderStyle::Solid);
  const CssLength padding = CssLength::of(kCodeBarGap, 1, CssUnit::Pixels);
  if (right && !style.hasPaddingRight()) {
    style.paddingRight = padding;
    style.defined.paddingRight = 1;
  } else if (!right && !style.hasPaddingLeft()) {
    style.paddingLeft = padding;
    style.defined.paddingLeft = 1;
  }
}

void ChapterHtmlSlimParser::openBox(BoxScope box) {
  if (layoutFailed || !currentTextBlock) return;
  // All the scopes a build can open, at its first box: one block of kMaxBoxScopes, not a ladder of them.
  if (!heapReserveFor(boxScopes_, boxScopes_.empty() ? kMaxBoxScopes : 1)) {
    LOG_ERR("EHP", "No heap for a box scope; the box is drawn without a frame");
    return;
  }
  if (!currentPage) {
    if (!ensurePage()) return;
    heapReserveFor(currentPage->elements, Page::TYPICAL_ELEMENTS);
  }
  // What the empty block holds of the element's top spacing (and of the wrappers around it) is the margin above the
  // frame: placed now, as applyBlockTopSpacing would, so a child's margin stays inside the frame instead of collapsing
  // through the border with it.
  BlockStyle& pending = currentTextBlock->getBlockStyle();
  if (!takeResumedTop()) {
    box.spaceAbove = static_cast<int16_t>(
        std::min<int>(std::max<int>(pending.marginTop, 0) + std::max<int>(pending.paddingTop, 0), viewportHeight));
    goDown(spaceAbove(pending));
  }
  pending.marginTop = 0;
  pending.paddingTop = 0;
  lastBlockMarginBottom = 0;
  // The glyphs of a tightly spaced line above can reach below its advance: the frame starts under them. An idea of
  // crosspoint-reader PR #4174 (Sung-jin Brian Hong, @serialx).
  box.top = std::max(currentPageNextY, lastGlyphBottom_);
  box.firstElement = static_cast<uint16_t>(currentPage->elements.size());
  currentPageNextY = static_cast<int16_t>(box.top + box.padTop);
  // The extra paragraph spacing the block above added is above the frame, not in it. Left marked, a box with nothing
  // inside to move the line on (a rule drawn as a bottom border) took it off its own height at closeBox and drew
  // nothing when the spacing was as tall as the frame: a chapter's rule under its heading was lost, while the same rule
  // at a page's top was drawn.
  extraGapEnd_ = -1;
  lineIsLast_ = false;  // the frame's edge is between
  boxScopes_.push_back(box);
}

void ChapterHtmlSlimParser::closeBox() {
  // The box's last paragraph is inside it: laid out now, not when the next block starts. Its spacing below, and any an
  // empty block still holds (a child's margin-bottom, an empty child), are inside the frame too.
  if (partWordBufferIndex > 0) flushPartWordBuffer();
  if (currentTextBlock && !currentTextBlock->isEmpty()) makePages();
  if (layoutFailed || streamFailed || !currentTextBlock) {
    boxScopes_.pop_back();
    return;
  }
  BoxScope& box = boxScopes_.back();
  if (!currentPage) {
    if (!ensurePage()) {
      boxScopes_.pop_back();
      return;
    }
    box.top = 0;
  }
  {
    BlockStyle& pending = currentTextBlock->getBlockStyle();
    goDown(spaceAbove(pending));
    // What follows the box starts clean, in the insets around the box: the laid-out paragraph's spacing, size and
    // floats stay behind.
    BlockStyle after;
    takeTextAlignAround(after, box.depth);
    after.direction = directionAround(box.depth);
    addAncestorInsets(after, renderer.getFontAscenderSize(fontId), box.depth);
    currentTextBlock->setBlockStyle(after);
  }
  // The reader's extra paragraph spacing after the box's last block goes after the frame, as after a paragraph: the
  // frame's top has none either.
  const int trailingGap = extraGapEnd_ == currentPageNextY ? extraGap_ : 0;
  if (box.continued && box.contentBottom < 0) {
    // Nothing of the box reached this page (a break after its last content): the page before closed nothing.
    boxScopes_.pop_back();
    return;
  }
  const int contentEnd = std::max<int>(currentPageNextY - trailingGap, box.contentBottom);
  int bottom = contentEnd + box.padBottom;
  if (bottom > viewportHeight && box.contentBottom < 0 && !box.continued) {
    // A box with nothing in it (a rule drawn as a border) that does not fit goes to the next page whole.
    const int height = bottom - box.top;
    if (needsNextPage(bottom - currentPageNextY, viewportHeight)) {
      emitPage(PageEnd::Full);
      if (!currentPage) {
        boxScopes_.pop_back();
        return;
      }
    }
    bottom = box.top + height;
  }
  bottom = std::min<int>(bottom, viewportHeight);
  const BoxScope closing = box;
  boxScopes_.pop_back();
  lineIsLast_ = false;  // the frame's edge is between
  placeBoxSegment(closing, closing.top, bottom, /*closing=*/true);
  noteBoxContent(bottom);  // the enclosing boxes frame this one
  currentPageNextY = static_cast<int16_t>(std::max<int>(currentPageNextY - trailingGap, bottom) + trailingGap);
  lastBlockMarginBottom = 0;
}

void ChapterHtmlSlimParser::noteBoxContent(const int bottom) {
  for (BoxScope& box : boxScopes_) {
    box.contentBottom = static_cast<int16_t>(std::max<int>(box.contentBottom, std::min<int>(bottom, viewportHeight)));
  }
}

void ChapterHtmlSlimParser::placeBoxSegment(const BoxScope& box, const int top, const int bottom, const bool closing) {
  if (!currentPage || bottom <= top) return;
  PageBox::Edge edges[4] = {box.edges[0], box.edges[1], box.edges[2], box.edges[3]};
  if (box.continued) edges[CssBox::Top].width = 0;
  if (!closing) edges[CssBox::Bottom].width = 0;
  // A slice with no edge left and no shade (a bottom rule's slice above a break) draws nothing: no element.
  if (!box.shaded && edges[0].width == 0 && edges[1].width == 0 && edges[2].width == 0 && edges[3].width == 0) return;
  const int width = std::max(1, box.right - box.left);
  // The element table's slot first: a frame refused its slot after it was made would be destroyed here, which GCC 16
  // reports as a mismatched delete (a false positive; see PageElement's operator delete).
  std::unique_ptr<PageBox> element;
  if (heapReserveFor(currentPage->elements, 1)) {
    element = makeUniqueNoThrow<PageBox>(box.left, static_cast<int16_t>(top), static_cast<uint16_t>(width),
                                         static_cast<uint16_t>(bottom - top), edges, box.shaded);
  }
  if (!element) {
    LOG_ERR("EHP", "No heap for a box's frame; the page is drawn without it");
    return;
  }
  // Before what it frames, so its shade goes under it; inner boxes are placed first, at an index no outer box's is
  // above, which keeps the outer boxes' indices good.
  const size_t at = std::min<size_t>(box.firstElement, currentPage->elements.size());
  currentPage->elements.insert(currentPage->elements.begin() + static_cast<std::ptrdiff_t>(at), std::move(element));
}

void ChapterHtmlSlimParser::sliceBoxesAtPageEnd() {
  for (auto it = boxScopes_.rbegin(); it != boxScopes_.rend(); ++it) {
    if (it->contentBottom < 0) continue;  // nothing of it on this page: its frame starts on the next
    placeBoxSegment(*it, it->top, it->contentBottom, /*closing=*/false);
    it->continued = true;
  }
}

void ChapterHtmlSlimParser::seatBoxesOnNewPage(const bool atBreak) {
  int y = 0;
  for (BoxScope& box : boxScopes_) {
    // Opened on the page before with nothing in it yet: a break of the book's own leaves it the space above it, as it
    // does a block with no frame.
    if (atBreak && !box.continued) y += box.spaceAbove;
    box.top = static_cast<int16_t>(y);
    box.firstElement = 0;
    box.contentBottom = -1;
    // A box that has not been drawn yet starts here, with its top edge and padding; one a break cut goes on without.
    if (!box.continued) y += box.padTop;
  }
  currentPageNextY = static_cast<int16_t>(y);
}

int ChapterHtmlSlimParser::nextPageTop() const {
  // Rows that wait for their page are the boxes' content on it.
  if (currentTable && !currentTable->packer.rows.empty()) return 0;
  int y = 0;
  for (const BoxScope& box : boxScopes_) {
    if (!box.continued && box.contentBottom < 0) y += box.padTop;
  }
  return y;
}

int16_t ChapterHtmlSlimParser::blockPictureX(const int width) const {
  if (boxScopes_.empty()) return static_cast<int16_t>((viewportWidth - width) / 2);
  const BoxScope& box = boxScopes_.back();
  const int left = box.left + box.padLeft;
  const int room = box.right - box.padRight - left;
  return static_cast<int16_t>(left + std::max(0, (room - width) / 2));
}

// Based on crosspoint-reader PR #3891 (Justin Mitchell, @itsthisjustin; the deferral is Uri
// Tauber's), reworked for our parser, which has no block-style stack to carry the flags on.
bool ChapterHtmlSlimParser::ensurePage() {
  if (currentPage) return true;
  currentPage.reset(new (std::nothrow) Page());
#ifdef PAGE_FAULT_INJECTION
  if (pagesLeft() == 0) {
    currentPage.reset();
  } else if (pagesLeft() != SIZE_MAX) {
    --pagesLeft();
  }
#endif
  if (!currentPage) {
    stopForHeap("a page", sizeof(Page));
    return false;
  }
  currentPageNextY = 0;
  return true;
}

bool ChapterHtmlSlimParser::placeUndrawnRuleSpace(const CssStyle& cssStyle, const BlockStyle& rule, const int emSize) {
  // A percentage height is of a container whose height the content decides: it computes to auto, as in CSS. Each part
  // is held to a page, which is all the room a blank can take, and keeps the y below in int16_t.
  const int page = viewportHeight;
  const int height = cssStyle.hasImageHeight() && cssStyle.imageHeight.unit != CssUnit::Percent
                         ? std::clamp(cssStyle.imageHeight.toPixels(emSize, viewportWidth, cssViewport()), 0, page)
                         : 0;
  const int body =
      std::min(height + std::clamp<int>(rule.paddingTop, 0, page) + std::clamp<int>(rule.paddingBottom, 0, page), page);
  const int marginTop = std::clamp<int>(rule.marginTop, 0, page);
  const int marginBottom = std::clamp<int>(rule.marginBottom, 0, page);
  if (body == 0 && marginTop == 0 && marginBottom == 0) return true;
  if (body == 0) return placeSpaceAbove(std::max(marginTop, marginBottom));
  if (!placeSpaceAbove(marginTop) || !ensurePage()) return false;
  goDown(body);
  noteBoxContent(currentPageNextY);  // a box around the rule holds its blank
  goDown(marginBottom);
  lastBlockMarginBottom = static_cast<int16_t>(marginBottom);
  return true;
}

bool ChapterHtmlSlimParser::addPageElement(std::unique_ptr<PageElement> element) {
  // A build the heap refused is over: stopForHeap stops only the SAX parser, and the paragraph being laid out goes on
  // through its lines, which a page the break in flight emitted would otherwise follow with a hole in it.
  if (!currentPage || layoutFailed) return false;
  bool room = heapReserveFor(currentPage->elements, 1);
#ifdef ELEMENT_FAULT_INJECTION
  if (elementsLeft() == 0) {
    room = false;
    if (elementRefusalRecovers()) elementsLeft() = SIZE_MAX;
  } else if (elementsLeft() != SIZE_MAX) {
    --elementsLeft();
  }
#endif
  if (!room) {
    stopForHeap("a page's element table", 2 * currentPage->elements.capacity() * sizeof(std::unique_ptr<PageElement>));
    return false;
  }
  currentPage->elements.push_back(std::move(element));
  lineIsLast_ = false;  // addLineToPage sets it for a line of its own
  return true;
}

void ChapterHtmlSlimParser::stopForHeap(const char* what, const size_t bytes) {
  if (!streamFailed) {
    LOG_ERR("EHP", "No heap for %s (%u B; %u free, %u max alloc); stopping the parse", what,
            static_cast<unsigned>(bytes), ESP.getFreeHeap(), ESP.getMaxAllocHeap());
  }
  streamFailed = true;
  layoutFailed = true;
  saxParser_.stop();
}

void ChapterHtmlSlimParser::applyPendingPageBreak() {
  if (!pageBreakPending_) return;
  pageBreakPending_ = false;
  if (!placeWaitingRows()) return;
  if (currentPage && !currentPage->elements.empty()) emitPageAtBreak();
}

void ChapterHtmlSlimParser::emitPageAtBreak() {
  emitPage(PageEnd::BooksBreak);
  if (!currentPage) return;
  currentPage->startsAtBreak = true;
  pageStartsAtBreak_ = true;
  if (!boxScopes_.empty()) seatBoxesOnNewPage(/*atBreak=*/true);
}

void ChapterHtmlSlimParser::stopOnFullPageTable() {
  // Destroyed before emitPage rewinds the page block its lines live in.
  currentPage.reset();
  if (pageTableFull_) return;
  pageTableFull_ = true;
  // A chunk of a page table could not be had: what the old std::vector growth turned into an
  // abort -- and, since the same chapter rebuilds from page 0 on the next open, a reboot loop.
  // Stopping here instead keeps the pages so far as a truncated section, like any low-heap stop:
  // the reader shows it with its hint, and a background build discards it for a rebuild with the
  // framebuffer released, which has the heap to finish the chapter. Based on crosspoint-reader
  // PR #3027 (Sidney San Martín, @s4y), whose build likewise keeps its pages when the LUT runs out.
  LOG_ERR("EHP", "Page table full at %d pages (%u free, %u max alloc); stopping the parse", completedPageCount,
          ESP.getFreeHeap(), ESP.getMaxAllocHeap());
  streamFailed = true;
  layoutFailed = true;
  saxParser_.stop();
}

void ChapterHtmlSlimParser::stopOnLinesPastTheirPage(const char* what) {
  LOG_ERR("EHP", "On page %d, %s laid out for it does not fit it (the fit tests disagree); dropped, stopping the parse",
          completedPageCount, what);
  streamFailed = true;
  layoutFailed = true;
  saxParser_.stop();
}

void ChapterHtmlSlimParser::noteCapOverflow(const uint8_t flag, const char* what) {
  if (capOverflowFlags_ & flag) return;
  capOverflowFlags_ |= flag;
  LOG_ERR("EHP", "Fixed-capacity limit exceeded (%s); the chapter is cached simplified", what);
}

void ChapterHtmlSlimParser::addMark(std::string label, std::string id, const AfterBlock afterBlock,
                                    const uint16_t page) {
  if (census_ || markSpillPath_.empty()) return;
  // No reader takes one so long, nor what is behind it.
  if (label.size() > serialization::MAX_STRING_LENGTH) label.clear();
  if (id.size() > serialization::MAX_STRING_LENGTH) id.clear();
  if (label.empty() && id.empty()) return;

  WaitingMark waiting;
  waiting.mark.offset = visibleTextOffset_;
  waiting.mark.page = page;
  waiting.mark.label = std::move(label);
  waiting.mark.id = std::move(id);
  waiting.afterBlock = afterBlock;
  waiting.placed = page != PlaceMark::kPageOfOffset;
  if (waitingMarks_.size() >= kMaxWaitingMarks) {
    waitingMarks_.front().placed = true;
    writePlacedMarks();
  }
  if (!heapReserveFor(waitingMarks_, 1)) {
    for (WaitingMark& before : waitingMarks_) before.placed = true;
    writePlacedMarks();
    writeMark(waiting.mark);
    return;
  }
  waitingMarks_.push_back(std::move(waiting));
  writePlacedMarks();
}

void ChapterHtmlSlimParser::placeMarksAtText(const char* s, const int len, uint32_t offset, const bool source) {
  if (waitingMarks_.empty()) return;
  // Before the first character that is drawn: no word starts at the ones before it (consumeText), so a page that starts
  // with them starts behind them.
  int at = 0;
  while (at < len) {
    if (isWhitespace(s[at])) {
      ++at;
      continue;
    }
    const int undrawn = std::max(uncountedControlLen(s, at, len), defaultIgnorableLen(s, at, len));
    if (undrawn == 0) break;
    at += undrawn;
    offset += static_cast<uint32_t>(undrawn);
  }
  if (at == len) return;
  // Text the chapter does not have, a picture's name or a closing quote, is no place in it: pages of nothing else start
  // all at one. Where the block has nothing before it, the line it starts is the place.
  if (!source && !textBeforeInBlock()) {
    holdMarksForImage(kNextLine);
    return;
  }
  for (WaitingMark& waiting : waitingMarks_) {
    if (waiting.placed || waiting.image != kNoImage) continue;
    if (!source) {
      // Else the text before it, on whose line it goes on, or what follows both.
      if (waiting.afterBlock == AfterBlock::WhatComes) waiting.afterBlock = AfterBlock::LastLine;
      continue;
    }
    waiting.mark.offset = offset;
    waiting.placed = true;
  }
  writePlacedMarks();
}

void ChapterHtmlSlimParser::holdMarksForImage(const uint16_t image) {
  for (WaitingMark& waiting : waitingMarks_) {
    if (!waiting.placed && waiting.image == kNoImage) waiting.image = image;
  }
}

void ChapterHtmlSlimParser::placeMarksAtImage(const uint16_t image, const uint32_t offset) {
  if (waitingMarks_.empty()) return;
  for (WaitingMark& waiting : waitingMarks_) {
    if (waiting.placed || waiting.image != image || waiting.mark.offset > offset) continue;
    waiting.mark.page = static_cast<uint16_t>(completedPageCount);
    waiting.placed = true;
  }
  writePlacedMarks();
}

void ChapterHtmlSlimParser::settleMarksAfterBlock() {
  if (waitingMarks_.empty()) return;
  for (WaitingMark& waiting : waitingMarks_) {
    if (waiting.placed || waiting.image != kNoImage) continue;
    if (waiting.afterBlock == AfterBlock::LastLine) {
      waiting.mark.page = static_cast<uint16_t>(completedPageCount);
      waiting.placed = true;
    } else if (waiting.afterBlock == AfterBlock::NewPage) {
      pageBreakPending_ = true;
      waiting.afterBlock = AfterBlock::WhatComes;
    }
  }
  writePlacedMarks();
}

void ChapterHtmlSlimParser::settleMarksOfCell() {
  const bool hasText = visibleTextOffset_ > std::exchange(cellTextStart_, visibleTextOffset_);
  if (waitingMarks_.empty()) return;
  for (WaitingMark& waiting : waitingMarks_) {
    if (waiting.placed || waiting.image != kNoImage || waiting.afterBlock != AfterBlock::LastLine) continue;
    if (!hasText) {
      waiting.image = kNextLine;  // a picture's name alone
      continue;
    }
    waiting.mark.offset = visibleTextOffset_ - 1;
    waiting.placed = true;
  }
  writePlacedMarks();
}

void ChapterHtmlSlimParser::writePlacedMarks() {
  const auto next = std::find_if(waitingMarks_.begin(), waitingMarks_.end(),
                                 [](const WaitingMark& waiting) { return !waiting.placed; });
  if (next == waitingMarks_.begin()) return;
  for (auto it = waitingMarks_.begin(); it != next; ++it) writeMark(it->mark);
  waitingMarks_.erase(waitingMarks_.begin(), next);
}

void ChapterHtmlSlimParser::writeMark(const PlaceMark& mark) {
  if (!mark.id.empty() && !tocStarts_.empty()) {
    forEachTocAnchorOf(mark.id, [&](const size_t place) {
      // The first element of an id is the one the finished section goes by.
      if (place < tocStarts_.size() && tocStarts_[place] == kNoTocStart) {
        tocStarts_[place] = mark.page == PlaceMark::kPageOfOffset ? mark.offset : kTocStartIsPage | mark.page;
      }
      return true;
    });
  }
  if (marksLost_) {
    idsLost_ = idsLost_ || !mark.id.empty();
    return;
  }
  // The section file stores the counts as uint16.
  if (pageLabelCount_ == UINT16_MAX || idCount_ == UINT16_MAX) {
    noteCapOverflow(pageLabelCount_ == UINT16_MAX ? kCapPageLabels : kCapAnchorsPerChapter, "marks per chapter");
    return;
  }
  if (!markWriter_) {
    if (!Storage.openFileForWrite("EHP", markSpillPath_, markSpill_)) {
      loseMarks();
      idsLost_ = idsLost_ || !mark.id.empty();
      return;
    }
    markWriter_.emplace(markSpill_, MARK_SPILL_BUFFER_BYTES);
  }
  if (!mark.write(*markWriter_)) {
    loseMarks();
    idsLost_ = idsLost_ || !mark.id.empty();
    return;
  }
  ++marksWritten_;
  if (!mark.label.empty()) ++pageLabelCount_;
  if (!mark.id.empty()) ++idCount_;
}

// A record cut short would make the section file's maps run off their own end.
void ChapterHtmlSlimParser::loseMarks() {
  LOG_ERR("EHP", "%s: write failed after %u ids and %u printed-page labels", markSpillPath_.c_str(), idCount_,
          pageLabelCount_);
  if (markWriter_) markWriter_->discard();
  markWriter_.reset();
  if (markSpill_) markSpill_.close();
  idsLost_ = idsLost_ || idCount_ > 0;
  pageLabelCount_ = 0;
  idCount_ = 0;
  marksLost_ = true;
  noteCapOverflow(kCapPageLabels, "printed-page labels: the card took no more");
}

void ChapterHtmlSlimParser::wireTextBlock() {
  if (!currentTextBlock) return;
  wireParagraphLines(*currentTextBlock);
}

size_t ChapterHtmlSlimParser::lineObjectKeepFree() const {
  // A build that can meet an image header keeps the walk's stage free in a C3-sized region from its first line: the
  // image may be the book's first, with lines before it on its page. The S3s' 256 KB region has room for both.
  const bool c3Sized = buildArena_ != nullptr && buildArena_->capacity() < WordShapeCache::kLargeArenaBytes;
  return imageManifest != nullptr && c3Sized ? EpubImageManifest::kWalkArenaReserve : 0;
}

TextBlock::ArenaRoom* ChapterHtmlSlimParser::lineRoom() {
  lineRoom_.keepFree = lineObjectKeepFree();
  return &lineRoom_;
}

void ChapterHtmlSlimParser::wireParagraphLines(ParsedText& text) {
  text.setGridCell(false);
  text.setLineArena(buildArena_, lineRoom());
  text.setWordCache(&wordCache_);
  if (buildArena_) {
    text.setBeforeLineHook([this](const uint8_t maxSizePct, bool annotated) { beforeLineHook(maxSizePct, annotated); });
  } else {
    text.setBeforeLineHook(nullptr);
  }
}

void ChapterHtmlSlimParser::beforeLineHook(const uint8_t maxSizePct, const bool annotated) {
  // The page-fit test of addLineToPage, run before the line is materialised (see
  // ParsedText::beforeLine_): the same arithmetic, so addLineToPage's own test then finds the
  // line fits and everything after it (anchors, footnotes, the hyphenation retry) is unchanged.
  if (currentPage && currentTextBlock) {
    const BlockStyle& bs = currentTextBlock->getBlockStyle();
    int lineHeight = effectiveLineHeight(bs);
    if (maxSizePct != 100) {
      lineHeight = lineHeight * maxSizePct / 100;
    }
    const int band =
        annotated ? TextBlock::annotationBandFor(renderer, effectiveFontId(bs), bs.fontSizeMultiplier, maxSizePct) : 0;
    lineHeight += band;
    const std::span<const ParsedText::LineObject> images = currentTextBlock->lineObjects();
    if (!images.empty()) {
      takeLaidOutSizes(images);
      lineHeight = lineImageBox(lineText(bs, lineHeight, maxSizePct, band), images).height;
    }
    clearFloats(bs, lineHeight);
    const LineRoom room = lineRoomFor(bs, lineHeight, maxSizePct, band, !images.empty());
    const bool full =
        needsNextPage(room.height, room.bottom) || keepTogetherBreak(lineHeight) || lineImagesFillPage(images.size());
    bool breakHere = full || previewEndsBefore(textBeingPlaced()->lastLineVisibleOffset());
#ifdef PAGE_FAULT_INJECTION
    if (breakHere && skipEarlyFitBreak()) breakHere = false;
#endif
    if (breakHere) emitPage(full ? PageEnd::Full : PageEnd::PreviewEnd);
  }
  ensurePageBlock();
}

// Widows and orphans are kept off a page by ending it early, never by moving lines: a placed
// line's bytes live in the page's arena block, rewound when the page is handed off, so a line
// carried over would dangle. The decision runs before each line, from where the line sits in its
// paragraph (ParsedText::LinePlace), so it is the same in beforeLineHook and addLineToPage, and
// it never ends an empty page: a block taller than a page still splits, and nothing loops.
// The idea is crosspoint-reader PR #3891's (Justin Mitchell, @itsthisjustin; Uri Tauber), which
// moves the page's last lines over instead.
bool ChapterHtmlSlimParser::keepTogetherBreak(const int lineHeight, const bool nextLine) const {
  if (!currentPage || !currentTextBlock || lineHeight <= 0) return false;
  if (currentPage->elements.empty() && !nextLine) return false;
  const BlockStyle& style = currentTextBlock->getBlockStyle();
  // A float (image or drop cap) is placed with its paragraph's first line: those keep the
  // ordinary break.
  if (style.floatZoneCount > 0 || deferredPageImage_ || deferredDropCapLine_) return false;
  ParsedText::LinePlace place = textBeingPlaced()->linePlace();
  int y = currentPageNextY;
  int onPage = place.paragraphStart ? 0 : paragraphLinesOnPage_;
  if (nextLine) {
    // The line after this one, once this one is placed: for the hyphenation retry below.
    if (place.linesLeft == 1) return false;  // this is the paragraph's last
    if (place.linesLeft > 1) place.linesLeft--;
    place.paragraphStart = false;
    y += lineHeight;
    onPage++;
  }
  const int room = textBottom() - y;
  if (style.keepWithNext) {
    // A heading goes over unless it fits with its bottom spacing and the first lines below it.
    if (!place.paragraphStart || place.linesLeft == 0) return false;
    const int bodyLineHeight = lineCompression.apply(renderer.getLineHeight(fontId));
    const int need = place.linesLeft * lineHeight + std::max<int>(style.marginBottom, 0) +
                     std::max<int>(style.paddingBottom, 0) + kKeepWithNextLines * bodyLineHeight;
    return need > room;
  }
  // Off, the page fills. On a page of ten lines the rule could leave two of them empty (#579).
  // A vertical section fills its pages whatever the setting says: the rule was written for Latin
  // text, a vertical page holds about 9 columns where a horizontal one holds 14 lines, and the
  // acceptance book's pages stopped after 5 of 9 columns (#577).
  if (!widowOrphanControl_ || vertical_) return false;
  const int fit = room / lineHeight;  // lines of this height still on the page, this one included
  if (fit <= 0) return false;         // it does not fit at all: the ordinary break
  // Not known yet: the paragraph runs on past this layout pass, so it has lines enough to split.
  const int left = place.linesLeft != 0 ? place.linesLeft : INT16_MAX;
  if (fit >= left) return false;  // the rest of the paragraph fits
  // How many of its lines may stay on this page, from this one, so that kWidows go over.
  const int keep = std::min(fit, left - kWidows);
  // Its first lines move together unless kOrphans of them can stay.
  if (onPage == 0) return keep < kOrphans;
  // Further on, the page ends here once the rest must go over -- unless that leaves an orphan
  // behind. The lines already placed cannot follow, so the widow is then the lesser evil.
  return keep <= 0 && onPage >= kOrphans;
}

bool ChapterHtmlSlimParser::holdsLineBack(const size_t keptTokens) const {
  if (!widowOrphanControl_ || vertical_ || !currentPage || !currentTextBlock) return false;
  // No more than leaves the next split where it would be: the word lists are made for that many (splitThresholdAfter).
  if (keptTokens > kSplitRegrowth) return false;
  const BlockStyle& style = currentTextBlock->getBlockStyle();
  const int lineHeight = effectiveLineHeight(style);
  return lineHeight > 0 && (textBottom() - currentPageNextY) / lineHeight == 1;
}

void ChapterHtmlSlimParser::ensurePageBlock() {
  if (buildArena_ == nullptr || pageBlock_.valid()) return;
  pageBlock_ = buildArena_->reserveBlock();
  lineRoom_.displaced = 0;  // a new page: none of its objects is in the block yet
}

void ChapterHtmlSlimParser::releasePageBlock() {
  if (!pageBlock_.valid()) return;
  if (!buildArena_->release(pageBlock_)) {
    // Out of LIFO order: something reserved above this block and is still live. Keep the
    // token (overwriting a live one is a contract violation); later pages simply allocate
    // above it and the region fills, at which point lines fall back to the heap. The objects
    // laid out there keep their room too, so lineRoom_ goes on saying so.
    LOG_ERR("EHP", "Page arena block could not be released (out of order); region stays claimed");
    return;
  }
  lineRoom_.displaced = 0;
}

template <typename Fn>
void ChapterHtmlSlimParser::forEachTocAnchorOf(const std::string_view id, Fn&& fn) const {
  std::string_view rest = tocAnchorPool;
  for (size_t place = 0; !rest.empty(); place++) {
    const size_t end = rest.find('\0');
    if (end == std::string_view::npos) break;  // a pool always ends in its NUL
    if (rest.substr(0, end) == id && !fn(place)) break;
    rest.remove_prefix(end + 1);
  }
}

bool ChapterHtmlSlimParser::isTocAnchor(const std::string_view id) const {
  bool found = false;
  if (tocAnchorsStartPages_) forEachTocAnchorOf(id, [&found](size_t) { return !(found = true); });
  return found;
}

// Not while a table's rows wait for their fragment: a block in a cell of a later row brings that row's anchor here (its
// <tr>'s or <td>'s id, or the block's own), and the emit would rewind the arena block the rows above it were laid out
// in, the next row then laid out over their bytes. A table is placed by its rows, and no CSS page break is taken inside
// one either; the anchor names the page its row is placed on. Before the first packed row the break stands, and the
// table starts the fresh page. Rows laid out as paragraphs go on in their table as well: a contents list that names
// every row, an index's, gave each a page of its own. Only a heading in one starts a page.
void ChapterHtmlSlimParser::breakPageBeforeTocAnchor() {
  if (!currentPage || showsNothing(*currentPage) || tableRowsWait()) return;
  if (currentTable && tableBegun() && headingDepth_ == INT_MAX) return;
  emitPageAtBreak();
}

void ChapterHtmlSlimParser::breakAtPendingTocAnchor() {
  // A chapter's boundary: it starts on a fresh page, what came before it being laid out by now.
  if (std::exchange(pendingTocAnchor_, false)) breakPageBeforeTocAnchor();
}

void ChapterHtmlSlimParser::breakAtPendingTocAnchorHere() {
  if (!pendingTocAnchor_ || currentTable) return;  // a table's break is its rows'
  pendingTocAnchor_ = false;
  // In the middle of the text no page starts, nor beside a float, whose picture is on the page (placeTocAnchorInBlock).
  const bool atStart =
      !partWordHasText() &&
      (!currentTextBlock || (currentTextBlock->isEmpty() && currentTextBlock->getBlockStyle().floatZoneCount == 0));
  if (atStart) breakPageBeforeTocAnchor();
}

void ChapterHtmlSlimParser::placeTocAnchorInBlock(const std::string& id) {
  if (currentTable) {
    // The row's page, or the next line's where the cells are laid out as paragraphs.
    breakPageBeforeTocAnchor();
    addMark({}, id);
    return;
  }
  const bool midBlock =
      partWordHasText() || (currentTextBlock && (!currentTextBlock->isEmpty() || currentTextBlock->isContinuation()));
  // The block's picture, a chapter's title often, is on the page already. It is not taken off again for a page of its
  // own: the place opens the page that shows it.
  if (pictureOnLine_ && !midBlock) {
    addMark({}, id, AfterBlock::WhatComes, static_cast<uint16_t>(completedPageCount));
    return;
  }
  // A float's picture is on the page, and its text goes beside it.
  const bool besideFloat = currentTextBlock && currentTextBlock->getBlockStyle().floatZoneCount > 0;
  const bool inHeading = headingDepth_ != INT_MAX;
  // A heading is one thing wherever in it the place stands: nothing of it placed, all of it goes to the new page.
  if (!besideFloat && (inHeading ? !headingPlacedInPart() : !midBlock)) {
    breakPageBeforeTocAnchor();
    resumeTop_ = false;  // the break is the block's own (startNewTextBlock)
  }
  if (inHeading || !midBlock) {
    addMark({}, id, textBeforeInBlock() ? AfterBlock::LastLine : AfterBlock::WhatComes);
  } else {
    // Text that follows without a space is in the same word ("chap<a id="c3"></a>ter"), and the place is inside it.
    addMark({}, id, AfterBlock::NewPage);
  }
}

PageImage* ChapterHtmlSlimParser::placeFloatImage(const PendingInlineImage& image, BlockStyle& bs,
                                                  const bool besideText) {
  if (!ensurePage()) return nullptr;
  // Below a float that still stands beside the text above: two would share the side, or leave the text no room.
  if (activeFloatBottom_ > currentPageNextY) {
    currentPageNextY = activeFloatBottom_;
    lastBlockMarginBottom = 0;
  }
  // A floated image is never split across a page boundary. If it would not fit in the
  // space left on this page, break first so it floats at the top of a fresh page —
  // its height is capped at one viewport by the float gate, so a fresh page always
  // has room. This avoids the fragile cross-page tile/continuation path entirely and
  // lets the whole image (with text wrapping beside it) live on a single page. It goes down
  // to the first line beside it, below that block's space above, which once pushed it past the edge.
  if (!makeRoomFor(image.height, besideText ? &bs : nullptr)) return nullptr;

  // At the page's edge; in a box, at the edge of the paragraph's column, which the text beside it starts from.
  int16_t imgX = image.isRight ? static_cast<int16_t>(viewportWidth - image.width) : 0;
  if (!boxScopes_.empty()) {
    imgX = image.isRight ? static_cast<int16_t>(viewportWidth - bs.rightInset() - image.width) : bs.leftInset();
  }

  auto fullImageBlock = makeUniqueNoThrow<ImageBlock>(image.cachedPath, image.width, image.height, image.alt,
                                                      epub->getPath(), image.epubEntryPath);
  turnIfVertical(fullImageBlock.get());
  auto pageImage = fullImageBlock ? makeUniqueNoThrow<PageImage>(std::move(fullImageBlock), imgX,
                                                                 static_cast<int16_t>(currentPageNextY),
                                                                 /*inLine=*/false, image.linkHash)
                                  : nullptr;
  if (!pageImage) {
    LOG_ERR("EHP", "Float image dropped: allocation failed");
    noteImageDroppedForHeap();
    return nullptr;
  }
  PageImage* const placed = pageImage.get();
  noteElementOnPage(placementOffset());
  return addPageElement(std::move(pageImage)) ? placed : nullptr;
}

void ChapterHtmlSlimParser::attachPendingFloatImage(BlockStyle& bs) {
  if (!pendingInlineImage_.active) return;

  for (const PendingInlineImage& earlier : earlierFloats_) {
    if (placeFloatImage(earlier, bs, /*besideText=*/false) == nullptr) continue;
    currentPageNextY += earlier.height;
    lastBlockMarginBottom = 0;
    noteBoxContent(currentPageNextY);
  }
  std::vector<PendingInlineImage>().swap(earlierFloats_);
  const PendingInlineImage image = std::move(pendingInlineImage_);
  pendingInlineImage_ = {};

  // The page owns it from here; this is a borrowed pointer purely so the first line of
  // the block can re-base its yPos below. emitPage() clears it before handing the page
  // on, so it never outlives the element it points at.
  deferredPageImage_ = placeFloatImage(image, bs, /*besideText=*/true);
  if (deferredPageImage_ == nullptr) return;
  const int16_t top = deferredPageImage_->yPos;

  // Attach the float zone to the originating block (the caption/first paragraph).
  // makePages() re-anchors it to the first line and then propagates it to every
  // following block that overlaps the image, via the active-float state below.
  if (bs.floatZoneCount < BlockStyle::kMaxFloatZones) {
    auto& z = bs.floatZones[bs.floatZoneCount++];
    z.top = top;
    z.bottom = static_cast<int16_t>(top + image.height);
    z.width = static_cast<int16_t>(image.width + 4);
    z.isRight = image.isRight;
  }
  // Provisional active-float extent; makePages() finalises top/bottom once the
  // originating block's first line (and thus the image top) is positioned.
  activeFloatTop_ = top;
  activeFloatBottom_ = static_cast<int16_t>(top + image.height);
  activeFloatWidth_ = static_cast<int16_t>(image.width + 4);
  activeFloatIsRight_ = image.isRight;
}

void ChapterHtmlSlimParser::letGoOfWaitingFloat() {
  if (census_ || layoutFailed) {  // nothing is placed any more
    pendingInlineImage_ = {};
    return;
  }
  const bool textWaits = partWordHasText() || (currentTextBlock && !currentTextBlock->isEmpty());
  // Nothing came to stand beside it: it goes onto the page, and the next one below it.
  if (!textWaits) moveBelowFloats();
  if (!pendingInlineImage_.active) return;
  // In the middle of a paragraph it waits for the paragraph's end, which its place would tear apart.
  if (earlierFloats_.size() < kMaxEarlierFloats && heapReserveFor(earlierFloats_, 1)) {
    earlierFloats_.push_back(std::move(pendingInlineImage_));
    pendingInlineImage_ = {};
    return;
  }
  // Unless too many wait there. The line ends here, and those that wait are placed below it.
  if (currentTextBlock && (partWordBufferIndex == 0 || flushPartWordBuffer())) {
    startNewTextBlock(lineFeedBlockStyle());
  }
  if (!pendingInlineImage_.active) return;
  LOG_ERR("EHP", "Float image dropped: it could not be placed");
  noteImageDroppedForHeap();
  pendingInlineImage_ = {};
}

void ChapterHtmlSlimParser::moveBelowFloats() {
  // A drop cap still waiting for its line is placed with that line, wherever it comes.
  if (!currentTextBlock || layoutFailed || census_ || deferredDropCapLine_) return;
  // Below the space above them, as with a paragraph beside them.
  if (pendingInlineImage_.active && !placeSpaceAbove()) return;
  BlockStyle& bs = currentTextBlock->getBlockStyle();
  attachPendingFloatImage(bs);
  if (currentPage && activeFloatBottom_ > currentPageNextY) {
    currentPageNextY = activeFloatBottom_;
    lastBlockMarginBottom = 0;
    noteBoxContent(currentPageNextY);
  }
  activeFloatBottom_ = 0;
  deferredPageImage_ = nullptr;  // no first line to be moved to: it stays where it was placed
  bs.floatZoneCount = 0;
}

bool ChapterHtmlSlimParser::dropCapPositionAllows() const {
  if (pendingDropCap_.active || deferredDropCapLine_) return false;
  if (currentTable || currentTableCell) return false;
  if (census_) return false;  // a cap is a line of its own; the census counts its letter as a word
  // A cap is placed by its horizontal ink metrics, which a column does not have: it stays in its line.
  if (vertical_) return false;
  // A float: left cap would cut the paragraph's first letter, the rightmost one, and float it on the left.
  if (startSideIsRight()) return false;
  if (!currentTextBlock || !currentTextBlock->isEmpty() || partWordHasText()) return false;
  if (pendingInlineImage_.active || activeFloatBottom_ > 0 || deferredPageImage_) return false;
  return currentTextBlock->getBlockStyle().floatZoneCount == 0;
}

bool ChapterHtmlSlimParser::dropCapStyleAsks(const CssStyle& cssStyle) {
  if (cssStyle.initialLetterLines() >= 2) return true;
  return cssStyle.hasCssFloat() && cssStyle.cssFloat == CssFloat::Left && cssStyle.hasFontSizeMultiplier() &&
         cssStyle.fontSizeMultiplier >= kDropCapMinMultiplier;
}

bool ChapterHtmlSlimParser::tryStartDropCapCapture(const CssStyle& cssStyle) {
  // Positional gates first: they are cheap member reads and reject nearly every
  // inline element in the book, so only an element opening a still-empty paragraph
  // reaches the style checks below.
  if (!dropCapPositionAllows() || !dropCapStyleAsks(cssStyle)) return false;
  startDropCap(cssStyle, /*firstLetter=*/false);
  return true;
}

void ChapterHtmlSlimParser::armFirstLetter(const char* name, const std::string& classAttr, const std::string& idAttr) {
  if (!cssParser || !cssParser->hasFirstLetterRules()) return;
  // Matched where it stands, as its own style is: `div.chapter > p::first-letter`.
  const CssParser::Ancestry ancestry = cssAncestry(name, classAttr, idAttr, depth);
  CssStyle letter = cssParser->resolveFirstLetterStyle(name, classAttr, idAttr, &ancestry);
  if (!dropCapStyleAsks(letter)) return;
  if (!firstLetterStyle_) {
    firstLetterStyle_ = makeUniqueNoThrow<CssStyle>();
    if (!firstLetterStyle_) {
      LOG_ERR("EHP", "No heap for a ::first-letter style (%u B); the letter stays in its line",
              static_cast<unsigned>(sizeof(CssStyle)));
      return;
    }
  }
  *firstLetterStyle_ = letter;
  firstLetterDepth_ = depth;
}

void ChapterHtmlSlimParser::startDropCap(const CssStyle& cssStyle, const bool firstLetter) {
  // initial-letter sizes the cap by the lines it spans (finalizePendingDropCap): its font-size plays no part.
  const uint8_t lines = std::min(cssStyle.initialLetterLines(), kMaxInitialLetterLines);
  // Compose the cap size: span CSS (em, relative to parent) x enclosing inline spans
  // x the paragraph block's own multiplier — all relative to the body font; a rem or px
  // cap is relative to the body already. Clamped so the cap stays around three text lines
  // tall (KOReader-comparable) and never absurd.
  TextScale mult = kDropCapMinMultiplier;
  if (lines == 0) {
    mult = cssStyle.fontSizeRootRelative ? cssStyle.fontSizeMultiplier
                                         : cssStyle.fontSizeMultiplier * TextScale::percent(effectiveSizePct) *
                                               currentTextBlock->getBlockStyle().fontSizeMultiplier;
    mult = std::min(std::max(mult, kDropCapMinMultiplier), kDropCapMaxMultiplier);
  }

  // Inherited bold/italic, overridden by the span's own CSS (drop-cap classes commonly
  // reset font-style: normal inside an italic first phrase).
  bool isBold = effectiveBold;
  bool isItalic = italicUntilDepth < depth || effectiveItalic;
  if (cssStyle.hasFontWeight()) isBold = cssStyle.fontWeight == CssFontWeight::Bold;
  if (cssStyle.hasFontStyle()) isItalic = cssStyle.fontStyle == CssFontStyle::Italic;
  EpdFontFamily::Style capStyle = EpdFontFamily::REGULAR;
  if (isBold) capStyle = static_cast<EpdFontFamily::Style>(capStyle | EpdFontFamily::BOLD);
  if (isItalic) capStyle = static_cast<EpdFontFamily::Style>(capStyle | EpdFontFamily::ITALIC);

  pendingDropCap_.active = true;
  pendingDropCap_.depth = firstLetter ? firstLetterDepth_ : depth;
  pendingDropCap_.lines = lines;
  pendingDropCap_.sink =
      lines == 0 ? 0 : std::min(CssInitialLetter::sink(cssStyle.initialLetter), kMaxInitialLetterLines);
  pendingDropCap_.firstLetter = firstLetter;
  pendingDropCap_.multiplier = mult;
  pendingDropCap_.style = capStyle;
  // Its family, with the book's other families in use: the span's own, else the one it sits in.
  pendingDropCap_.family = !fontFamilies_                ? 0
                           : cssStyle.defined.fontFamily ? cssStyle.fontFamily
                                                         : effectiveFontFamily_;
  pendingDropCap_.textTransform = cssStyle.hasTextTransform() ? cssStyle.textTransform : textTransform_;
  pendingDropCap_.textLen = 0;
}

void ChapterHtmlSlimParser::finalizePendingDropCap() {
  pendingDropCap_.active = false;
  const int textLen = pendingDropCap_.textLen;
  pendingDropCap_.textLen = 0;
  if (textLen == 0 || !currentTextBlock) return;
  pendingDropCap_.text[textLen] = '\0';
  if (TextTransform::changesCase(pendingDropCap_.textTransform)) {
    // The cap is its word's first letter. It goes back where it was found: it fits, or stays as the book wrote it.
    std::string cap;
    bool wordStart = true;
    const auto* p = reinterpret_cast<const unsigned char*>(pendingDropCap_.text);
    while (const uint32_t cp = utf8NextCodepoint(&p)) {
      utf8AppendCodepoint(cap, TextTransform::apply(cp, pendingDropCap_.textTransform, typography_.dottedI, wordStart));
      if (TextTransform::isWordCharacter(cp)) wordStart = false;
    }
    if (cap.size() < sizeof(pendingDropCap_.text)) memcpy(pendingDropCap_.text, cap.c_str(), cap.size() + 1);
  }

  // First-line ink leading of the paragraph: same string measured in the body font,
  // scaled by the paragraph's own multiplier. The cap's ink top is aligned to this.
  int bodyInkTop = 0;
  int bodyInkBelow = 0;
  renderer.ensureFontReady(fontId, pendingDropCap_.text);
  renderer.getTextInkMetrics(fontId, pendingDropCap_.text, EpdFontFamily::REGULAR, &bodyInkTop, &bodyInkBelow);
  const TextScale paraMult = currentTextBlock->getBlockStyle().fontSizeMultiplier;
  const int bodyLeading = std::max(0, paraMult.apply(renderer.getFontAscenderSize(fontId) - bodyInkTop));

  // initial-letter: the letter's height above its baseline is the first line's (its own letters' ink there) and the
  // pitch of every line after it the cap spans, so it runs from the first line's top to the last one's baseline (CSS
  // Inline 3, 7.3). It picks the cap's face; the scale that face takes is then set from the face's own ink.
  uint8_t lines = pendingDropCap_.lines;
  const int pitch = lines > 0 ? effectiveLineHeight(currentTextBlock->getBlockStyle()) : 0;
  // The cap's height over its lines, exactly, in TextScale's 2^-20ths of a pixel; and the scale that makes `inkTop`
  // pixels of ink that tall.
  const auto capHeight = [&](const int n) {
    return static_cast<int64_t>(bodyInkTop) * paraMult.raw() +
           (static_cast<int64_t>((n - 1) * pitch) << TextScale::kShift);
  };
  const auto capScaleFor = [&](const int inkTop) {
    return TextScale::ratio(capHeight(lines), static_cast<int64_t>(inkTop) << TextScale::kShift);
  };
  if (lines > 0 && bodyInkTop > 0) pendingDropCap_.multiplier = capScaleFor(bodyInkTop);

  // Cap font selection. Unlike resolveBlockFont (nearest rung, single aux slot), a drop
  // cap wants the LARGEST real font available: the desired size is far beyond every rung,
  // so every rung step taken in real glyphs cuts the residual upscale factor (and thus
  // pixelation). If the aux slot is already claimed (chapter heading), reuse that font
  // rather than falling back to scaling the small body font — same decompressor budget.
  int32_t capFontId = 0;  // 0 = body font
  TextScale capScale = pendingDropCap_.multiplier;
  if (const BlockFontFamilies::Family* family = fontFamily(fontFamilySlot(pendingDropCap_.family))) {
    // A cap in another of the book's families (a display face for the initials): that family's face at the cap's
    // size, as a heading in it takes, outside the body ladder's one-auxiliary-face budget.
    const FontSizeLadder::Resolved r = resolveFamilyFont(family, pendingDropCap_.multiplier);
    capFontId = r.fontId;
    capScale = r.residual;
  } else if (fontSizeLadder_.native()) {
    // Every size has a face of its own: the cap is drawn at its own size, scaled only above the largest face.
    const FontSizeLadder::Resolved r = fontSizeLadder_.resolve(pendingDropCap_.multiplier);
    capFontId = r.fontId;
    capScale = r.residual;
  } else {
    int best = -1;
    for (int i = 0; i < fontSizeLadder_.count; ++i) {
      const auto& rung = fontSizeLadder_.rungs[i];
      if (rung.sizePct <= 100) continue;
      if (auxFontId_ != 0 && rung.fontId != auxFontId_) continue;
      if (best < 0 || rung.sizePct > fontSizeLadder_.rungs[best].sizePct) best = i;
    }
    if (best >= 0) {
      capFontId = fontSizeLadder_.rungs[best].fontId;
      capScale = pendingDropCap_.multiplier / TextScale::percent(fontSizeLadder_.rungs[best].sizePct);
      if (auxFontId_ == 0) auxFontId_ = capFontId;
    }
  }
  const int capEffFontId = capFontId != 0 ? capFontId : fontId;

  // Ink metrics: the ascender metric includes internal leading, which at 2-4x scale
  // becomes half a line of blank space. Place and size the cap by actual glyph ink.
  renderer.ensureFontReady(capEffFontId, pendingDropCap_.text);
  int capInkTop = 0;
  int capInkBelow = 0;
  const bool haveInk =
      renderer.getTextInkMetrics(capEffFontId, pendingDropCap_.text, pendingDropCap_.style, &capInkTop, &capInkBelow);
  int capWidth = renderer.getTextWidthScaled(capEffFontId, pendingDropCap_.text, pendingDropCap_.style, capScale);
  // As tall as its lines in the face it is set in; fewer lines, down to two, where it would be wider than half the
  // column (the inline fallback's limit below).
  if (lines > 0 && haveInk && capInkTop > 0) {
    const auto fit = [&] {
      capScale = capScaleFor(capInkTop);
      capWidth = renderer.getTextWidthScaled(capEffFontId, pendingDropCap_.text, pendingDropCap_.style, capScale);
    };
    fit();
    while (lines > 2 && capWidth + kDropCapGapPx > viewportWidth / 2) {
      --lines;
      fit();
    }
  }

  // Unusable cap (missing glyphs, or too wide to leave a text column): render the
  // captured text inline at paragraph size instead so no characters are lost.
  if (!haveInk || capInkTop <= 0 || capWidth <= 0 || capWidth + kDropCapGapPx > viewportWidth / 2) {
    LOG_DBG("EHP", "dropcap '%s': inline fallback (haveInk=%d inkTop=%d width=%d limit=%d)", pendingDropCap_.text,
            haveInk, capInkTop, capWidth + kDropCapGapPx, viewportWidth / 2);
    currentTextBlock->addWord(pendingDropCap_.text, pendingDropCap_.style, false, false,
                              ParsedText::DEFAULT_WORD_SIZE_PCT, pendingDropCap_.visibleOffset);
    nextWordContinues = true;  // "A" + "ll" form one visual word
    return;
  }

  const int capAsc = renderer.getFontAscenderSize(capEffFontId);
  const int capLeadScaled = capScale.apply(capAsc - capInkTop);
  const int capInkHeightScaled = capScale.apply(capInkTop + capInkBelow);
  // initial-letter's sink: the cap's baseline is the sink-th line's, below the lines it spans for a sunken cap, above
  // them for a raised one. A raised cap stands above the first line, which goes down to make room for it (padding on
  // the paragraph): the first line's box grows, as CSS has it. The sink is as deep as the cap is tall unless the book
  // said otherwise, also where the width took lines off the cap.
  const uint8_t sink = pendingDropCap_.sink == pendingDropCap_.lines ? lines : pendingDropCap_.sink;
  const int sinkShift = lines > 0 ? (sink - lines) * pitch : 0;
  const int raise = std::max(0, -sinkShift);
  // Zone spans from the first line's top to just below the cap's ink bottom.
  const int zoneHeight = bodyLeading + capInkHeightScaled + 2 + sinkShift;

  // A drop cap never crosses a page boundary — break first if it would not fit, below the space above its paragraph:
  // the first line, which that space sent to the next page, left the cap behind on this one.
  if (!makeRoomFor(raise + zoneHeight, &currentTextBlock->getBlockStyle())) return;

  BlockStyle capBlockStyle;
  capBlockStyle.headingFontId = capFontId;
  capBlockStyle.fontSizeMultiplier = capScale;
  capBlockStyle.fontResolved = true;
  auto capBlock = makeUniqueNoThrow<TextBlock>(std::vector<std::string>{pendingDropCap_.text}, std::vector<int16_t>{0},
                                               std::vector<EpdFontFamily::Style>{pendingDropCap_.style}, capBlockStyle,
                                               std::vector<uint8_t>{});
  if (!capBlock || !capBlock->valid()) {
    LOG_DBG("EHP", "dropcap '%s': inline fallback (block alloc failed)", pendingDropCap_.text);
    currentTextBlock->addWord(pendingDropCap_.text, pendingDropCap_.style, false, false,
                              ParsedText::DEFAULT_WORD_SIZE_PCT, pendingDropCap_.visibleOffset);
    nextWordContinues = true;
    return;
  }

  const int16_t capX = currentTextBlock->getBlockStyle().leftInset();
  const int16_t top = static_cast<int16_t>(currentPageNextY);
  // The cap draws its baseline at yPos + capAsc*capScale; shifting yPos up by the scaled
  // internal leading (offset by the first line's own small leading) puts the cap's ink
  // top level with the first line's ink top. Provisional; re-based in addLineToPage.
  dropCapYAdjust_ = static_cast<int16_t>(bodyLeading - capLeadScaled + sinkShift);
  // On the heap, as its TextBlock: the page's block opens with the page's first line (beforeLineHook), so on a new page
  // it is not open yet here, and an object made in the arena now would land below it, its room kept after the page.
  auto capLine = makeUniqueNoThrow<PageLine>(std::move(capBlock), capX, static_cast<int16_t>(top + dropCapYAdjust_));
  if (!capLine) {
    LOG_DBG("EHP", "dropcap '%s': inline fallback (PageLine alloc failed)", pendingDropCap_.text);
    currentTextBlock->addWord(pendingDropCap_.text, pendingDropCap_.style, false, false,
                              ParsedText::DEFAULT_WORD_SIZE_PCT, pendingDropCap_.visibleOffset);
    nextWordContinues = true;
    return;
  }
  // Borrowed, like deferredPageImage_ above: the page owns the line.
  deferredDropCapLine_ = capLine.get();
  // Placed at the span's close, after the captured letters were counted: the cap starts at its
  // first letter.
  if (!currentPageVisibleOffsetSet_) pageStartsWithText_ = true;
  noteElementOnPage(pendingDropCap_.visibleOffset);
  if (!addPageElement(std::move(capLine))) {
    deferredDropCapLine_ = nullptr;  // the refused element is gone
    return;
  }

  BlockStyle& bs = currentTextBlock->getBlockStyle();
  bs.paddingTop = static_cast<int16_t>(bs.paddingTop + raise);
  if (bs.floatZoneCount < BlockStyle::kMaxFloatZones) {
    auto& z = bs.floatZones[bs.floatZoneCount++];
    z.top = top;
    z.bottom = static_cast<int16_t>(top + zoneHeight);
    z.width = static_cast<int16_t>(capWidth + kDropCapGapPx);
    z.isRight = false;
  }
  // Provisional active-float extent so short paragraphs hand the zone on to the next
  // block; makePages() finalises top/bottom when the originating block is positioned.
  activeFloatTop_ = top;
  activeFloatBottom_ = static_cast<int16_t>(top + zoneHeight);
  activeFloatWidth_ = static_cast<int16_t>(capWidth + kDropCapGapPx);
  activeFloatIsRight_ = false;
  linesEnd_ = std::max(linesEnd_, activeFloatBottom_);  // the cap's own, should its first line go over without it
  LOG_DBG("EHP", "dropcap '%s': placed fontId=%d scale=%.2f zone=%dx%d lines=%u sink=%u", pendingDropCap_.text,
          capFontId, capScale, capWidth + kDropCapGapPx, zoneHeight, lines, lines > 0 ? sink : 0);
}

void ChapterHtmlSlimParser::emitPendingListMarker() {
  if (pendingListMarker_[0] == '\0') return;
  // Where the item's words go: in a table cell, the cell's text. In the page's block, the next item laid the marker out
  // as a line of its own in the page's flow, under the rows packed for the page (an arena build stopped there).
  if (ParsedText* const target = wordTarget()) {
    target->addWord(pendingListMarker_, EpdFontFamily::REGULAR, false, false, ParsedText::DEFAULT_WORD_SIZE_PCT,
                    placementOffset());
    // A word of a row headed for the grid, charged as flushPartWordBuffer charges one: the item's first word checks.
    if (target != currentTextBlock.get() && currentTable && !currentTable->degraded && !currentTable->rowDegraded) {
      currentTable->pendingRowBytes += TABLE_BUFFER_BYTES_PER_WORD;
    }
  }
  pendingListMarker_[0] = '\0';
}

void ChapterHtmlSlimParser::holdBottomSpacing(BlockStyle& style, const bool floated) {
  // A block inside a table cell is not the cell's text (see flushPartWordBuffer); leave it as is.
  if (currentTableCell) return;
  if (floated) {
    // A float is out of flow: its bottom margin never moves the blocks after it. Left on the
    // style it would, through the empty-block merge, land under the paragraph beside the float.
    style.marginBottom = 0;
    style.paddingBottom = 0;
    return;
  }
  const int16_t marginBottom = std::max<int16_t>(style.marginBottom, 0);
  const int16_t paddingBottom = std::max<int16_t>(style.paddingBottom, 0);
  if (marginBottom == 0 && paddingBottom == 0) return;
  if (heldBottomSpacing_.size() >= kMaxHeldBottomSpacingDepth) return;
  if (!pushOrStop(heldBottomSpacing_, HeldBottomSpacing{depth, marginBottom, paddingBottom},
                  "the held bottom spacing")) {
    return;
  }
  style.marginBottom = 0;
  style.paddingBottom = 0;
}

void ChapterHtmlSlimParser::applyHeldBottomSpacing(const HeldBottomSpacing& held) {
  if (partWordBufferIndex > 0) flushPartWordBuffer();
  if (!currentTextBlock) return;
  BlockStyle style = currentTextBlock->getBlockStyle();
  if (currentTextBlock->isEmpty()) {
    // Nothing of the element is left to lay out (it was empty, or ended in an image or a table):
    // the spacing goes before whatever follows, which this empty block merges into.
    style.marginTop = std::max(style.marginTop, held.marginBottom);
    style.paddingTop = static_cast<int16_t>(style.paddingTop + held.paddingBottom);
  } else {
    // The last block's own margin-bottom and the element's collapse into the larger of the two.
    style.marginBottom = std::max(style.marginBottom, held.marginBottom);
    style.paddingBottom = static_cast<int16_t>(style.paddingBottom + held.paddingBottom);
  }
  currentTextBlock->setBlockStyle(style);
}

void ChapterHtmlSlimParser::addAncestorInsets(BlockStyle& style, const int emSize, const int belowDepth) const {
  if (blockInsetStack_.empty()) return;
  int left = style.leftInset();
  int right = style.rightInset();
  for (const auto& entry : blockInsetStack_) {
    if (entry.depth >= belowDepth) break;
    left += entry.left;
    right += entry.right;
  }
  const int cap = emSize * BlockStyle::MAX_HORIZONTAL_INSET_EM;
  // Only the sum is ever laid out (leftInset()/rightInset()), so the capped total goes on the
  // margin and the padding keeps its own value. Both stay >= 0: fromCssStyle clamps each
  // element's contribution to [0, cap], so the capped total can never fall below the padding.
  style.marginLeft = static_cast<int16_t>(std::min(left, cap) - style.paddingLeft);
  style.marginRight = static_cast<int16_t>(std::min(right, cap) - style.paddingRight);
}

void ChapterHtmlSlimParser::takeInsetsAround(BlockStyle& style, const int elementDepth) const {
  style.marginLeft = 0;
  style.marginRight = 0;
  style.paddingLeft = 0;
  style.paddingRight = 0;
  addAncestorInsets(style, renderer.getFontAscenderSize(fontId), elementDepth);
}

void ChapterHtmlSlimParser::startNewTextBlockWithinElements(const BlockStyle& blockStyle) {
  startNewTextBlock(blockStyle);  // spends them, as at any block's start
  reopenBidiEdges();
}

BlockStyle ChapterHtmlSlimParser::lineFeedBlockStyle() const {
  BlockStyle style = currentTextBlock->getBlockStyle();
  style.clearVerticalSpacing();
  style.textIndent = 0;
  style.textIndentDefined = false;
  style.textIndentYields = false;
  style.firstLineExtraIndent = 0;
  style.fromBrElement = false;
  style.fromLineFeed = true;
  style.floatZoneCount = 0;
  return style;
}

BlockStyle ChapterHtmlSlimParser::looseTextStyle() const {
  BlockStyle style =
      BlockStyle::fromCssStyle(CssStyle{}, renderer.getFontAscenderSize(fontId),
                               static_cast<CssTextAlign>(paragraphAlignment), viewportWidth, cssViewport());
  takeTextAlignAround(style, depth);
  style.direction = directionAround(depth);
  takeInsetsAround(style, depth);
  if (headingDepth_ < depth) applyHeadingScope(style, CssStyle{});
  style.preformatted = CssWhiteSpaces::keepsSpaces(whiteSpace_);
  style.listItem = !listStack.empty();
  if (style.preformatted || style.listItem) style.keepsBookIndent = true;
  return style;
}

bool ChapterHtmlSlimParser::startLooseText() {
  // The element around may have closed since, if it is no block (<a><div>a</div></a> b).
  const int owner = std::min(std::exchange(looseTextOwnerDepth_, -1), depth - 1);
  // A table's cells end their paragraphs themselves (endsCellParagraph).
  if (owner < 0 || currentTable || lineTokensSoFar() != lineStartTokens_) return true;
  if (partWordHasText()) {
    const TocBreakHeld held(*this);  // the closed block's word
    if (!flushPartWordBuffer()) return false;
  }
  if (!currentTextBlock || currentTextBlock->isEmpty()) {
    dropHeldBidiControls();
    reopenBidiEdges();
    return true;
  }
  startNewTextBlockWithinElements(looseTextStyle());
  currentBlockOwnerDepth_ = owner;
  return !layoutFailed && !streamFailed;
}

// start a new text block if needed
void ChapterHtmlSlimParser::startNewTextBlock(const BlockStyle& blockStyle) {
  endJoinerContext();            // a joiner still held ends the paragraph before: its word is flushed already
  dropHeldBidiControls();        // they end with the paragraph they were held in
  flushedWordTarget_ = nullptr;  // and no closer ends a word of that paragraph
  nextWordContinues = false;     // New block = new paragraph, no continuation
  lineColumn_ = 0;               // and a new line
  lineStartTokens_ = 0;
  looseTextOwnerDepth_ = -1;
  pictureOnLine_ = false;
  if (rubyDepth_ >= 0) rubyGroupStart_ = kNoRubyGroup;  // the open ruby's bases are in the block left behind
  endCjkSegment();
  // Base style for the new block — normally the incoming blockStyle, but when falling
  // through from the empty-block merge path (see below) we use the merged style so that
  // accumulated parent-element margins are preserved for the inline-image paragraph.
  const BlockStyle* effectiveBase = &blockStyle;
  if (currentTextBlock) {
    // already have a text block running and it is empty - just reuse it
    if (currentTextBlock->isEmpty()) {
      // Merge with existing block style to accumulate CSS styling from parent block elements.
      // This handles cases like <div style="margin-bottom:2em"><h1>text</h1></div> where the
      // div's margin should be preserved, even though it has no direct text content.
      // A blank line a <br> left here is in the empty block's padding-top (the <br> branch of startElement), which
      // the merge adds up.
      // A resumed page's first block is not its parent's first (resumeAt): it merges with nothing, as it did there.
      const bool resumedTop = resumeTop_ && currentTextBlock->isContinuation();
      BlockStyle merged = resumedTop ? blockStyle : currentTextBlock->getBlockStyle().getCombinedBlockStyle(blockStyle);
      // The block is a <br>'s only while a <br> merges into it: a paragraph that does takes its own first-line indent
      // (ParsedText::applyParagraphIndent), and the mark does not leak to it.
      merged.fromBrElement = blockStyle.fromBrElement;
      if (waitingBox_) {
        waitingBox_->marginInside = std::max(waitingBox_->marginInside, blockStyle.marginTop);
        waitingBox_->paddingInside = static_cast<int16_t>(waitingBox_->paddingInside + blockStyle.paddingTop);
      }
      // getCombinedBlockStyle drops float zones by design; a float attached to this
      // still-empty block (drop cap or image) must survive the style merge so the
      // text that eventually lands in it wraps beside the float.
      const BlockStyle& prevStyle = currentTextBlock->getBlockStyle();
      merged.floatZoneCount = prevStyle.floatZoneCount;
      for (int zi = 0; zi < prevStyle.floatZoneCount; ++zi) {
        merged.floatZones[zi] = prevStyle.floatZones[zi];
      }
      currentTextBlock->setBlockStyle(merged);
      // The empty block may have been opened on the other side of a heading's start or end tag.
      currentTextBlock->setHyphenationEnabled(blockHyphenates());
      if (resumeTop_) {
        // A block of the page's own starts, with its indent. Its space above was lost to the page break before it,
        // unless the break is its own.
        currentTextBlock->startParagraph();
        if (pageBreakPending_ || pendingTocAnchor_ || resumedAtBreak_) resumeTop_ = false;
      }

      // Whatever came before is laid out already: the block is empty.
      applyPendingPageBreak();
      breakAtPendingTocAnchor();
      wordsExtractedInBlock = 0;
      // If an inline image is waiting, fall through to place it now rather than
      // returning early — otherwise the image skips empty wrapper blocks and
      // attaches to the *second* paragraph instead of the first.
      if (!pendingInlineImage_.active) return;
      // Fall through: use the merged style as the base so parent-element margins
      // (accumulated into this empty block) are carried into the new paragraph.
      effectiveBase = &currentTextBlock->getBlockStyle();
    }

    // An inline id past the last word of a block that a block element opens inside of (<div>text <a id><p>..) names the
    // new block, not the last line of this one. Not at a <br> or a kept line feed, which only end the line the id
    // stands at the end of (text <a id><br/>), and not after the block's element has closed (text <a id></p><h2>).
    if (currentBlockOwnerDepth_ >= 0 && !blockStyle.fromBrElement && !blockStyle.fromLineFeed) {
      for (WaitingMark& waiting : waitingMarks_) {
        if (waiting.afterBlock == AfterBlock::LastLine) waiting.afterBlock = AfterBlock::WhatComes;
      }
    }
    if (!currentTextBlock->isEmpty()) makePages();
  }
  blockFamilyState_ = 0;  // the next block's words start over
  wordFontsSize_ = TextScale::fromRaw(0);
  applyPendingPageBreak();
  breakAtPendingTocAnchor();  // now that the block before is laid out
  // Apply pending inline image: attach float zone and place image on current page.
  // The image's actual yPos will be fixed in addLineToPage once the baseline is known.
  BlockStyle blockStyleWithIndent = *effectiveBase;
  attachPendingFloatImage(blockStyleWithIndent);
  // Reuse the laid-out (now empty) block rather than replacing it: its word vectors keep the
  // capacity the previous paragraph grew them to. See ParsedText::reset.
  if (currentTextBlock) {
    currentTextBlock->reset(blockStyleWithIndent);
  } else {
#ifdef PAGE_FAULT_INJECTION
    if (!textBlockFault())
#endif
      currentTextBlock.reset(new (std::nothrow) ParsedText(extraParagraphSpacing, blockHyphenates(),
                                                           blockStyleWithIndent, bionicReadingEnabled));
    if (!currentTextBlock) {
      stopForHeap("the text block", sizeof(ParsedText));
      return;
    }
    currentTextBlock->lendLayoutScratch(&layoutScratch_);
  }
  setUpText(*currentTextBlock);
  setUpPageText(*currentTextBlock);  // the reused block's, too
  currentTextBlock->setParagraphIndent(paragraphIndent_, typography_.defaultIndentEms);
  splitKeptTokens_ = 0;  // a new block has had no split
  splitTextBytes_ = 0;
  applySplitCapacity();
  wireTextBlock();
  wordsExtractedInBlock = 0;
}

void ChapterHtmlSlimParser::startElement(void* userData, const char* name, const char** atts) {
  auto* self = static_cast<ChapterHtmlSlimParser*>(userData);
  self->deliverSplitTail();  // the text before the tag is whole: a sequence it left cut is malformed
  if (VisibleText::isNonVisibleTag(name)) self->nonVisibleTextDepth_++;

  if (self->streamFailed) {
    return;
  }
  if (self->resume_) self->resumeElement(name);

  // An element that is not inline formatting is a word boundary (INLINE_FORMATTING_TAGS).
  if (!matches(name, INLINE_FORMATTING_TAGS, NUM_INLINE_FORMATTING_TAGS)) self->endCjkSegment();

  // Middle of skip
  if (self->skipUntilDepth < self->depth) {
    self->depth += 1;
    return;
  }

  self->noteTablePart(name);

  // Track SVG nesting depth. Must be checked before the svgDepth>0 guard below so that
  // nested <svg> elements increment the counter rather than being swallowed as unknowns.
  if (strcmp(name, "svg") == 0) {
    self->svgDepth += 1;
    if (static_cast<size_t>(self->depth) < kMaxCssAncestors) self->cssAncestorMasks_[self->depth] = 0;
    self->depth += 1;
    return;
  }

  // Inside SVG: only process <image> elements (raster images); skip everything else.
  // SVG child elements like <path>, <rect>, <circle>, <text> must not reach the layout
  // engine — they would accumulate path data and exhaust heap on large inline SVG.
  if (self->svgDepth > 0 && !matches(name, IMAGE_TAGS, NUM_IMAGE_TAGS)) {
    if (static_cast<size_t>(self->depth) < kMaxCssAncestors) self->cssAncestorMasks_[self->depth] = 0;
    self->depth += 1;
    return;
  }

  // A held-back list marker waits only through the empty-block merge of a <p>/<div> opening the
  // item. Content that is not text -- a nested item, an image, a table, a rule, a line break --
  // takes it at once, so the marker stays in the item's own block, ahead of that content.
  if (self->pendingListMarker_[0] != '\0' &&
      (strcmp(name, "li") == 0 || matches(name, IMAGE_TAGS, NUM_IMAGE_TAGS) || strcmp(name, "table") == 0 ||
       strcmp(name, "hr") == 0 || strcmp(name, "br") == 0)) {
    self->emitPendingListMarker();
  }

  // Extract class, style, id, hidden, and pagebreak metadata attributes
  std::string classAttr;
  std::string styleAttr;
  std::string idAttr;
  std::string nameAttr;
  std::string ariaLabel;
  std::string titleAttr;
  std::string dirAttr;
  const char* alignAttr = nullptr;
  bool hasHiddenAttr = false;
  bool isPageBreakMarker = false;
  if (atts != nullptr) {
    for (int i = 0; atts[i]; i += 2) {
      if (strcmp(atts[i], "class") == 0) {
        classAttr = atts[i + 1];
      } else if (strcmp(atts[i], "style") == 0) {
        styleAttr = atts[i + 1];
      } else if (strcmp(atts[i], "id") == 0) {
        idAttr = atts[i + 1];
      } else if (strcmp(atts[i], "name") == 0 && strcmp(name, "a") == 0) {
        nameAttr = atts[i + 1];
      } else if (strcmp(atts[i], "aria-label") == 0) {
        ariaLabel = atts[i + 1];
      } else if (strcmp(atts[i], "title") == 0) {
        titleAttr = atts[i + 1];
      } else if (strcmp(atts[i], "dir") == 0) {
        dirAttr = atts[i + 1];
      } else if (strcmp(atts[i], "align") == 0) {
        alignAttr = atts[i + 1];
      } else if (strcmp(atts[i], "hidden") == 0) {
        // A boolean attribute: its presence is what counts. HTML says any value,
        // including the empty string and "false", still means hidden.
        hasHiddenAttr = true;
      } else if (strcmp(atts[i], "role") == 0) {
        isPageBreakMarker = isPageBreakMarker || hasAttributeToken(atts[i + 1], "doc-pagebreak");
      } else if (strcmp(atts[i], "epub:type") == 0) {
        isPageBreakMarker = isPageBreakMarker || hasAttributeToken(atts[i + 1], "pagebreak");
      }
    }
  }

  // What links and contents entries find the element by. Books from before XHTML name their places <a name="ch3">: left
  // out of the anchor map, every jump to one landed on the chapter's first page. Not an id to the book's CSS.
  const std::string& writtenId = idAttr.empty() ? nameAttr : idAttr;
  std::string decodedId;
  if (writtenId.find('%') != std::string::npos) decodedId = FsHelpers::placeName(writtenId);
  const std::string& anchorId = decodedId.empty() ? writtenId : decodedId;

  // Emit any "top-of-file" printed-page label as soon as we see real markup: NCX entries
  // without a fragment refer to the start of this XHTML.
  if (!self->topOfFilePageLabelEmitted && !self->pageList_.startLabel().empty()) {
    self->addMark(self->pageList_.startLabel(), {});
    self->topOfFilePageLabelEmitted = true;
  }

  // A marker names the page it begins, or leaves the number to the book's page list (<span epub:type="pagebreak"
  // id="p12"/>). Any other element in that list is a page break too, and its title is not the number.
  std::string printedPage;
  if (isPageBreakMarker) printedPage = !isBlank(ariaLabel) ? ariaLabel : !isBlank(titleAttr) ? titleAttr : "";
  if (printedPage.empty() && !anchorId.empty() && self->pageList_.find(anchorId, printedPage)) isPageBreakMarker = true;
  // A contents entry may name one: a chapter's start then, like any other.
  const bool atTocAnchor = !anchorId.empty() && self->isTocAnchor(anchorId);
  if (isPageBreakMarker) {
    self->addMark(std::move(printedPage), atTocAnchor || self->carried_ ? std::string() : anchorId);
  }
  if ((!isPageBreakMarker || atTocAnchor) && !anchorId.empty() && !self->carried_) {
    self->takeId(name, anchorId, atTocAnchor);
    // In a cell only a block's start takes the break. That of any other element, a <section>'s, waited past the cell's
    // end.
    if (self->currentTableCell && !isTableStructuralTag(name) && !isHeaderOrBlock(name)) {
      self->breakAtPendingTocAnchor();
    }
  }

  auto centeredBlockStyle = BlockStyle();
  centeredBlockStyle.textAlignDefined = true;
  centeredBlockStyle.alignment = CssTextAlign::Center;

  // Compute CSS style for this element early so display:none can short-circuit
  // before tag-specific branches emit any content or metadata.
  CssStyle cssStyle;
  // For a style that makes its table's columns wrong where the tags alone told their widths (measureTable): too narrow
  // for a bold word, too wide for a hidden one. A mark for every table measured so would have the reader lay out each
  // such chapter twice.
  const auto noteUnmeasuredStyle = [self] {
    if (self->currentTable && self->currentTable->measuredByTags) self->tableRowDegradedAny_ = true;
  };
  if (self->cssParser) {
    cssStyle = self->elementStyle(name, classAttr, idAttr, styleAttr, self->depth);
    if (cssStyle.hasFontWeight() && TableColumnReader::isBoldByCssOnly(name, cssStyle.fontWeight)) {
      noteUnmeasuredStyle();
    }
  }
  // A <fieldset> is outlined, as a browser draws it, under whatever the book's CSS says of it: a 1 px line (a groove
  // reads as one on a 1-bit page) and the browser's padding. Browser styling, like a heading's size, so it stays with
  // the book's style off, when no CSS of the book is read. The idea is CrossInk's (commit 6b476a97, Julia Nguyen).
  if (strcmp(name, "fieldset") == 0) {
    CssStyle outline;
    for (uint8_t i = 0; i < 4; ++i) {
      outline.box.setWidth(static_cast<CssBox::Side>(i), 1);
      outline.box.setStyle(static_cast<CssBox::Side>(i), CssBorderStyle::Solid);
    }
    outline.marginLeft = outline.marginRight = CssLength::of(2, 1, CssUnit::Pixels);
    outline.paddingTop = CssLength::of(35, 100, CssUnit::Em);
    outline.paddingBottom = CssLength::of(625, 1000, CssUnit::Em);
    outline.paddingLeft = outline.paddingRight = CssLength::of(75, 100, CssUnit::Em);
    outline.defined.marginLeft = outline.defined.marginRight = 1;
    outline.defined.paddingTop = outline.defined.paddingBottom = outline.defined.paddingLeft =
        outline.defined.paddingRight = 1;
    outline.applyOver(cssStyle);
    cssStyle = outline;
  }

  // How the element's text runs: HTML's dir under the author's CSS (outside the block above, so it holds with the
  // book's CSS off), then its computed writing mode and direction, along which its box and start/end are read from here
  // on.
  applyHtmlDirectionality(cssStyle, name, dirAttr);
  applyHtmlCellAlign(cssStyle, name, alignAttr);
  // HTML's own style for <pre>, under the author's: the book's CSS may set any other white-space on it.
  if (strcmp(name, "pre") == 0 && !cssStyle.hasWhiteSpace()) cssStyle.whiteSpace = CssWhiteSpace::Pre;
  // <center>'s and a <caption>'s too. <center> says what the author wants of that text, as a heading does, so what it
  // holds is centred whatever the reader's alignment, and with the book's CSS off.
  if ((strcmp(name, "center") == 0 || strcmp(name, "caption") == 0) && !cssStyle.defined.textAlign) {
    cssStyle.textAlign = CssTextAlign::Center;
    cssStyle.defined.textAlign = 1;
  }
  self->elementFlow_ = self->enterFlow(cssStyle);
  self->whiteSpace_ = self->elementFlow_.whiteSpace;
  self->textTransform_ = self->elementFlow_.textTransform;
  cssStyle.resolveLogical(self->elementFlow_.writingMode, self->elementFlow_.direction);
  if (self->codeStyle_ && strcmp(name, "pre") == 0) {
    self->preDepth_ = std::min(self->preDepth_, self->depth);
    if (!self->currentTable) self->addCodeBar(cssStyle);
  }
  // The section's mode, at its first element outside <html>'s tag and any <head>, before anything is laid out. A
  // lower-case head's children never get here (the skip above takes them); an upper-case one's do, deeper than it.
  if (!self->frameDecided_) {
    if (strcasecmp(name, "head") == 0) {
      self->headDepth_ = static_cast<int16_t>(self->depth);
    } else if (strcasecmp(name, "html") != 0 && (self->headDepth_ < 0 || self->depth <= self->headDepth_)) {
      self->decideFrame(self->elementFlow_.writingMode);
    }
  }
  // line-height and white-space are inherited: the element's copy carries the computed values, for every block built
  // from it.
  cssStyle.lineHeightEm = self->elementFlow_.lineHeightEm;
  cssStyle.defined.lineHeight = self->elementFlow_.lineHeightEm.raw() > 0;
  cssStyle.whiteSpace = self->elementFlow_.whiteSpace;

  // Skip elements with display:none before all fast paths (tables, links, etc.). `opacity: 0`
  // and `visibility: hidden` take the same exit: the element and everything in it -- images
  // included -- is invisible, and an invisible block that still took its space would be a
  // blank page on an e-reader, not fidelity.
  if (isLeftOut(cssStyle, hasHiddenAttr)) {
    noteUnmeasuredStyle();
    self->skipUntilDepth = self->depth;
    self->depth += 1;
    return;
  }
  // The census leaves tables out, as it does images (it parses with them suppressed): a grid's rows are laid out as
  // they close, and a table is no running text.
  if (self->census_ && strcmp(name, "table") == 0) {
    self->skipUntilDepth = self->depth;
    self->depth += 1;
    return;
  }

  // Transparent text is different: the element stays (structure, images, spacing), only its
  // words are dropped, via the same text-only skip the zero-height spacer uses. `<` rather than
  // `=`: a transparent element nested inside a transparent ancestor must not shorten the
  // ancestor's scope, and the reset in endElement only fires at the depth that set it.
  // Known limit of the single slot: a descendant's explicit `color: black` cannot re-enable
  // text inside a transparent ancestor. No OCR layer does that; a stack would if one ever does.
  //
  // Text declared too small to read takes the same exit (isFontSizeInvisible): a Polish watermark
  // is a <span style="color:white; font-size:1px">===LxkoGigb...</span> in the prose, which the
  // MIN_WORD_SIZE_PCT floor raised into visible gibberish. html/body are exempt: a root size is a
  // baseline (the `html { font-size: 6.25% }` 1rem = 1px idiom), not a hidden run. The single
  // slot's limit holds here too -- a descendant re-declaring a readable size stays hidden -- which
  // is why `font-size: 0`, the zero-size container idiom whose children do exactly that, is left
  // alone: it is not parsed as a size at all.
  // Based on crosspoint-reader PR #2326 (Maciej, @mchuck), reworked to hide the text only.
  if (hidesWords(cssStyle, name) && self->depth < self->skipTextUntilDepth) {
    noteUnmeasuredStyle();
    self->skipTextUntilDepth = self->depth;
  }

  // Background pictures (see BackgroundImageScope): a container with one opens a scope, and inside
  // one a run of <br/> is cut to two -- the rest only made room for the picture behind the text.
  // Skipped like a display:none element, so its close is consumed by the skip path.
  if (strcmp(name, "br") == 0) {
    if (!self->backgroundImageScopes_.empty() && ++self->brRunInBackground_ > 2) {
      self->skipUntilDepth = self->depth;
      self->depth += 1;
      return;
    }
  } else {
    self->brRunInBackground_ = 0;
    self->noteBackgroundImage(name, classAttr, idAttr, styleAttr);
  }

  self->observeFontSizeBaseline(name, cssStyle);
  cssStyle = self->normalizeFontSizeForElement(name, cssStyle);

  // Track an explicit CSS width on a wrapping block (e.g. <div style="width:100px">).
  // A percentage image width inside resolves against the innermost such width, so a
  // width:100% image in a narrow box stays small instead of filling the viewport.
  if (cssStyle.hasImageWidth() && !matches(name, IMAGE_TAGS, NUM_IMAGE_TAGS)) {
    const int parentWidth =
        self->containerWidthStack_.empty() ? self->viewportWidth : self->containerWidthStack_.back().width;
    const int emSize = self->renderer.getFontAscenderSize(self->fontId);
    const int w = cssStyle.imageWidth.toPixelsRounded(emSize, parentWidth, self->cssViewport());
    if (w >= 1 && w < parentWidth) {
      const bool relative = cssStyle.imageWidth.unit == CssUnit::Percent;
      const int16_t parentFixed = self->containerWidthStack_.empty() ? 0 : self->containerWidthStack_.back().fixedWidth;
      if (!self->pushOrStop(self->containerWidthStack_,
                            ContainerWidthEntry{self->depth, static_cast<int16_t>(w),
                                                relative ? parentFixed : static_cast<int16_t>(w)},
                            "the container width stack")) {
        return;
      }
    }
  }

  // Streaming table rendering: buffer one row, emit it as part of a PageTableFragment at </tr>.
  if (strcmp(name, "table") == 0) {
    self->enterBlockInBidiEdges();
    if (self->currentTable) {
      // Nested table — grid layout is now impossible for the outer table, and it cannot recover
      // on the next row either, so the inner table's cells fold into the outer one's stream: each
      // is streamed as a degraded outer cell is (the depth > 1 cell branch below). The open cell's
      // last word goes out with that cell, ahead of the inner table.
      const TocBreakHeld held(*self);
      if (self->partWordBufferIndex > 0 && !self->flushPartWordBuffer()) return;
      self->dropHeldBidiControls();  // as below: they are the outer cell's, not the first inner one's
      const bool inCell = self->currentTableCell != nullptr;
      self->currentTable->depth += 1;
      self->currentTable->noteNestedInCell(inCell);
      self->degradeTable("nested table");
      // A row degraded already (an inner table earlier in it, the row budget, a column overflow)
      // is left as it is by degradeRow, its open cell too: what that cell holds so far goes out
      // here, or the inner table's words would be routed into it and its picture taken by it.
      if (self->currentTableCell) {
        self->streamClosedCell(self->currentTable->pendingRow);
        self->currentTableCell = nullptr;
      }
      self->depth += 1;
      return;
    }
    // Flush any pending text before starting the table
    if (self->partWordBufferIndex > 0) {
      if (!self->flushPartWordBuffer()) return;
    }
    self->dropHeldBidiControls();  // the paragraph before the table ends here
    if (self->currentTextBlock && !self->currentTextBlock->isEmpty()) {
      self->makePages();
    }
    // makePages() empties a block but keeps it, and startNewTextBlock() treats a surviving EMPTY
    // block as a wrapper whose style the next paragraph should inherit (<div style=...><h1>).
    // That is right for a wrapper and wrong for spent remains: <h1>Title</h1><table>… left the
    // heading's 1.6x multiplier standing, so the first block after the table -- a <caption>, or
    // the paragraph following the grid -- merged it and rendered at heading size. Clear the
    // heading sizing rather than destroying the block: text can still arrive before the next
    // block tag opens, and flushPartWordBuffer drops words when there is no block to take them.
    self->clearSpentBlockHeadingStyle();
    self->clearSpentBlockStyle(self->depth);  // and what else it had, for the same reason
    self->applyPendingPageBreak();
    self->moveBelowFloats();
    // The main block sits idle through the whole table while the rows buffer their cells beside it. Empty, it gives
    // its word arrays back now (swapped out, as at a slice yield) rather than hold a paragraph's capacity through the
    // table; the paragraph after the table grows them again.
    if (self->currentTextBlock && self->currentTextBlock->isEmpty()) self->currentTextBlock->releaseLayoutScratch();
    self->currentTable = makeUniqueNoThrow<BufferedTable>();
    if (!self->currentTable) {
      self->stopForHeap("a table", sizeof(BufferedTable));
      return;
    }
    self->currentTable->depth = 1;
    self->currentTable->tagDepth = self->depth;
    self->currentTable->startPage = self->completedPageCount;
    self->currentTable->startElements = self->currentPage ? self->currentPage->elements.size() : 0;
    self->currentTable->rtl = self->startSideIsRight();
    if (atts != nullptr) {
      for (int i = 0; atts[i]; i += 2) {
        if (strcmp(atts[i], "border") == 0 && strcmp(atts[i + 1], "0") == 0) {
          self->currentTable->hasBorder = false;
        }
      }
    }
    // Give the table the box its own CSS asks for. Ported from CrossInk commit 61c8d78f
    // ("feat: improve table rendering (#89)", Julia <julia@uxj.io>), which sizes the grid from
    // the table's block inset; we reuse BlockStyle::fromCssStyle so the 4em inset cap and the
    // em/percentage resolution stay shared with every other block.
    const int tableEmSize = self->renderer.getFontAscenderSize(self->fontId);
    BlockStyle tableBlockStyle =
        BlockStyle::fromCssStyle(cssStyle, tableEmSize, static_cast<CssTextAlign>(self->paragraphAlignment),
                                 self->viewportWidth, self->cssViewport());
    self->addAncestorInsets(tableBlockStyle, tableEmSize);
    const int16_t horizontalInset = tableBlockStyle.totalHorizontalInset();
    self->currentTable->contentWidth = (horizontalInset > 0 && horizontalInset < self->viewportWidth)
                                           ? static_cast<uint16_t>(self->viewportWidth - horizontalInset)
                                           : self->viewportWidth;
    self->currentTable->packer.totalWidth = self->currentTable->contentWidth;
    self->currentTable->packer.xInset =
        (self->currentTable->contentWidth < self->viewportWidth) ? tableBlockStyle.leftInset() : 0;
    self->currentTable->packer.hasBorder = self->currentTable->hasBorder;
    self->currentTable->packer.rtl = self->currentTable->rtl;
    self->currentTable->marginBottom = std::max<int16_t>(tableBlockStyle.marginBottom, 0);
    if (!self->placeSpaceAbove(tableBlockStyle.marginTop)) return;
    self->measureTable();
    self->depth += 1;
    return;
  }

  if (self->currentTable && self->currentTable->depth == 1 && strcmp(name, "tr") == 0) {
    // The row above may still be open, with a cell in it (broken markup). As in a browser, it ends here: the cells
    // cleared below are laid out first, and none of them is left to take the next words.
    {
      const TocBreakHeld held(*self);
      if (self->currentTableCell && !self->closeTableCell()) return;
      self->commitPendingRow();
    }
    if (self->streamFailed) return;
    self->breakAtPendingTocAnchor();  // the row's own, and the table's before its first
    // One row of scratch, reused for every <tr>. Clearing rowDegraded here is what bounds a bad
    // row to itself: a row that overflowed the budget, or could not be a grid row, does not stop
    // the next one from going back into the grid.
    auto& t = *self->currentTable;
    t.pendingRow.cells.clear();
    t.pendingRow.effectiveCols = 0;
    t.pendingRow.isHeaderRow = false;
    t.pendingRowBytes = 0;
    t.rowDegraded = false;
    t.rowOverflowed = false;
    self->pushCellStyleEntry(cssStyle, /*boldByItself=*/false);
    self->depth += 1;
    return;
  }

  if (self->currentTable && self->currentTable->depth == 1 && (strcmp(name, "td") == 0 || strcmp(name, "th") == 0)) {
    std::optional<TocBreakHeld> held(std::in_place, *self);  // the cells before may go out as paragraphs here
    if (self->partWordBufferIndex > 0) {
      if (!self->flushPartWordBuffer()) return;
    }
    // Gates on the BUFFERING side, so a row that cannot afford grid layout degrades before the
    // memory is committed rather than after. Both are deterministic quantities that accumulate;
    // the heap is NOT sampled here (see heapAllowsTableRowLayout). No cell is open at this
    // point, so degradeRow() is safe here; the mid-cell case goes through degradeRowAtOpenCell()
    // from the word handler.
    if (!self->currentTable->degraded && !self->currentTable->rowDegraded) {
      if (self->currentTable->pendingRowBytes >= MAX_TABLE_ROW_BUFFER_BYTES) {
        self->degradeRow("row size budget");
      } else if (self->currentTable->rowOverflowed) {
        // Deferred from the previous <td>, which was open when the row outgrew MAX_TABLE_COLS.
        self->degradeRow("column overflow");
      }
    }
    held.reset();
    self->breakAtPendingTocAnchor();  // the cell's
    // Parse colspan attribute (inspired by uxjulia/CrossInk; rewritten for our codebase).
    // Any rowspan != 1 is unsupported; we ignore it and let the fallback handle those tables.
    // Parsed BEFORE the cell is pushed: a rowspan degrades the table, which clears pendingRow.
    uint8_t colSpan = 1;
    if (atts != nullptr) {
      for (int i = 0; atts[i]; i += 2) {
        if (strcmp(atts[i], "colspan") == 0) {
          char* end;
          const long v = std::strtol(atts[i + 1], &end, 10);
          if (end != atts[i + 1] && v >= 1 && v <= MAX_TABLE_COLS) {
            colSpan = static_cast<uint8_t>(v);
          }
        } else if (strcmp(atts[i], "rowspan") == 0) {
          char* end;
          const long v = std::strtol(atts[i + 1], &end, 10);
          if (end != atts[i + 1] && v != 1) {
            // A rowspan mis-renders every row it covers, not just this one, so it takes the table.
            self->degradeTable("rowspan");
          }
        }
      }
    }

    BufferedTableRow& row = self->currentTable->pendingRow;

    // The row's cell list grows only through a block the heap holds, asked before the cell's text exists so that text
    // is not held through the paragraph layout below. A refusal sends the row out as paragraphs, which keeps every
    // buffered cell's text and empties the list, and the cell being opened then streams as a degraded row's does. The
    // second ask is for that one cell: in the capacity the emptied list kept when it had any, else a fresh block, and a
    // refusal of that stops the build with its pages kept.
    if (!self->reserveRowCell(row)) {
      self->tableRowDegradedAny_ = true;  // for want of heap, as in commitPendingRow
      self->degradeRow("no heap for the row");
      if (!self->reserveRowCell(row)) {
        self->currentTableCell = nullptr;
        self->stopForHeap("a table row's cells", sizeof(BufferedTableCell));
        return;
      }
    }
    std::unique_ptr<ParsedText> cellText = self->makeCellText();
    if (!cellText) {
      self->currentTableCell = nullptr;
      self->depth += 1;
      return;
    }
    const bool isHeader = (strcmp(name, "th") == 0);
    row.cells.emplace_back();
    row.cells.back().isHeader = isHeader;
    row.cells.back().colSpan = colSpan;
    row.cells.back().text = std::move(cellText);
    row.cells.back().text->getBlockStyle().direction = self->blockDirection(cssStyle);
    self->alignCellText(*row.cells.back().text);
    self->currentTable->pendingRowBytes += TABLE_BUFFER_BYTES_PER_CELL;
    row.effectiveCols = static_cast<uint8_t>(row.effectiveCols + colSpan);
    // Column overflow: this row cannot be a grid row. Not degraded here — the cell just created is
    // still open and about to receive text, and degradeRow() clears the row. Latched for the next
    // <td>, or picked up by commitPendingRow() at </tr> if this was the last cell.
    if (row.cells.size() > MAX_TABLE_COLS || row.effectiveCols > MAX_TABLE_COLS) {
      self->currentTable->rowOverflowed = true;
    }
    self->currentTableCell = &row.cells.back();
    self->cellTextStart_ = self->visibleTextOffset_;
    self->pushCellStyleEntry(cssStyle, isHeader);
    self->depth += 1;
    return;
  }

  // A cell or caption of a table inside a table: a cell of the degraded outer table's stream,
  // laid out and freed at its end tag as a degraded outer cell is, so it is set as one under every
  // reader setting. An inner <tr> needs nothing: its cells do the breaking.
  if (self->currentTable && self->currentTable->depth > 1 &&
      (strcmp(name, "td") == 0 || strcmp(name, "th") == 0 || strcmp(name, "caption") == 0)) {
    if (self->partWordBufferIndex > 0 && !self->flushPartWordBuffer()) return;
    const bool isHeader = strcmp(name, "th") == 0;
    self->openStreamedCell(self->blockDirection(cssStyle), isHeader);
    self->pushCellStyleEntry(cssStyle, isHeader);
    self->depth += 1;
    return;
  }

  if (matches(name, IMAGE_TAGS, NUM_IMAGE_TAGS)) {
    std::string src;
    std::string alt;
    // Explicit width/height from the markup (e.g. an SVG cover: <image width="455" height="751" .../>,
    // or <img width= height=>). When both are present and numeric they are the intrinsic dimensions the
    // publisher declared, so we can size the image WITHOUT reading the JPEG/PNG header from the ZIP — a
    // ring-hungry inflate that OOMs on the reader's tight heap (the "Failed to read image dimensions:
    // cover.jpeg" that left the titlepage blank). 0 = attribute absent/non-numeric → fall back.
    int attrWidth = 0, attrHeight = 0;
    if (atts != nullptr) {
      for (int i = 0; atts[i]; i += 2) {
        if (strcmp(atts[i], "src") == 0 || strcmp(atts[i], "href") == 0 || strcmp(atts[i], "xlink:href") == 0) {
          if (src.empty()) {
            src = atts[i + 1];
            // Strip fragment anchors (e.g. "cover.jpg#xywh=0,0,100,100")
            auto hash = src.find('#');
            if (hash != std::string::npos) src.erase(hash);
          }
        } else if (strcmp(atts[i], "alt") == 0) {
          alt = atts[i + 1];
        } else if (strcmp(atts[i], "width") == 0) {
          attrWidth = atoi(atts[i + 1]);  // ignores a trailing "%"/"px"; 0 for non-leading-digit values
        } else if (strcmp(atts[i], "height") == 0) {
          attrHeight = atoi(atts[i + 1]);
        }
      }

      // imageRendering: 0=display, 1=placeholder (alt text only), 2=suppress entirely
      if (self->imageRendering == 2) {
        // Suppressing an image should not leak accumulated wrapper block spacing
        // (e.g. figure/h1 margins) into the next text paragraph.
        if (self->currentTextBlock && self->currentTextBlock->isEmpty()) {
          BlockStyle resetStyle;
          resetStyle.textAlignDefined = true;
          const auto align = (self->paragraphAlignment == static_cast<uint8_t>(CssTextAlign::None))
                                 ? CssTextAlign::Justify
                                 : static_cast<CssTextAlign>(self->paragraphAlignment);
          resetStyle.alignment = align;
          self->currentTextBlock->setBlockStyle(resetStyle);
          LOG_DBG("EHP", "Image suppressed: pending empty block style reset");
        }
        self->skipUntilDepth = self->depth;
        self->depth += 1;
        return;
      }

      // Skip image if CSS display:none
      if (self->cssParser) {
        CssStyle imgDisplayStyle = self->resolvedImgStyle(classAttr);
        if (!styleAttr.empty()) imgDisplayStyle.applyOver(self->inlineStyleFor(styleAttr));
        if (imgDisplayStyle.hasDisplay() && imgDisplayStyle.display == CssDisplay::None) {
          // CSS-hidden images should behave like suppressed images for spacing.
          if (self->currentTextBlock && self->currentTextBlock->isEmpty()) {
            BlockStyle resetStyle;
            resetStyle.textAlignDefined = true;
            const auto align = (self->paragraphAlignment == static_cast<uint8_t>(CssTextAlign::None))
                                   ? CssTextAlign::Justify
                                   : static_cast<CssTextAlign>(self->paragraphAlignment);
            resetStyle.alignment = align;
            self->currentTextBlock->setBlockStyle(resetStyle);
            LOG_DBG("EHP", "Image hidden via CSS display:none: pending empty block style reset");
          }
          self->skipUntilDepth = self->depth;
          self->depth += 1;
          return;
        }
      }

      if (self->currentTable && (self->currentTableCell || self->currentTable->depth > 1)) {
        self->depth += 1;
        self->takeTableImage(src, alt, declaredSize(attrWidth, attrHeight));
        return;
      }
      if (!self->placeWaitingRows()) {
        self->depth += 1;
        return;
      }
      self->dropFloatedBoxes();

      const auto handleImageFallback = [&]() {
        // Fallback to alt text if image processing fails.
        if (!alt.empty()) {
          // The word before it ends its own line, as before a picture.
          if (self->partWordBufferIndex > 0 && !self->flushPartWordBuffer()) {
            self->depth += 1;
            return;
          }
          alt = "[Image: " + alt + "]";
          const bool inText = self->pictureOnLine_ || (self->currentTextBlock && !self->currentTextBlock->isEmpty());
          self->startNewTextBlock(centeredBlockStyle);
          if (inText) self->nameInText_ = self->visibleTextOffset_;
          self->italicUntilDepth = std::min(self->italicUntilDepth, self->depth);
          self->depth += 1;
          self->consumeText(userData, alt.c_str(), alt.length(), self->visibleTextOffset_, /*source=*/false);
          // Skip any child content (skip until parent as we pre-advanced depth above)
          self->skipUntilDepth = self->depth - 1;
          return;
        }

        // No alt text, skip.
        self->skipUntilDepth = self->depth;
        self->depth += 1;
      };

      if (!src.empty() && self->imageRendering != 1) {
        LOG_TRC("EHP", "Found image: src=%s", src.c_str());

        {
          // Resolve the image path relative to the HTML file
          std::string resolvedPath = FsHelpers::bookPathOf(self->contentBase, src);

          if (isImageCandidate(resolvedPath)) {
            // Determine SD cache path (image will be extracted here lazily at first render).
            const std::string cachedImagePath = imageCachePathFor(self->imageBasePath, resolvedPath);

            // Get dimensions, cheapest ring-free source first:
            //  1. explicit width/height on the tag (an SVG cover / sized <img>) — no ZIP read at all;
            //  2. the picture's own header (probeImage).
            ImageDimensions dims = {0, 0};
            ImageProbe probe = ImageProbe::Unreadable;
            // A name without an extension promises nothing: its dimensions must come from its bytes,
            // which is what proves it is an image at all, so the tag's own size cannot stand in.
            if (attrWidth > 0 && attrHeight > 0 && !hasNoFileExtension(resolvedPath)) {
              dims.width = attrWidth;
              dims.height = attrHeight;
              probe = ImageProbe::Sized;
            } else {
              probe = self->probeImage(resolvedPath, dims);
            }
            if (probe == ImageProbe::Sized) {
              self->turnIfVertical(dims);
              LOG_TRC("EHP", "Image dimensions: %dx%d", dims.width, dims.height);
              {
                int displayWidth = 0;
                int displayHeight = 0;
                const int emSize = self->renderer.getFontAscenderSize(self->fontId);
                CssStyle imgStyle = self->cssParser ? self->resolvedImgStyle(classAttr) : CssStyle{};
                // Merge inline style (e.g. style="height: 2em") so it overrides stylesheet rules
                if (!styleAttr.empty()) imgStyle.applyOver(self->inlineStyleFor(styleAttr));
                imgStyle.resolveLogical(self->elementFlow_.writingMode, self->elementFlow_.direction);
                const bool hasCssHeight = imgStyle.hasImageHeight();
                const bool hasCssWidth = imgStyle.hasImageWidth();
                // The column the image would get if no percentage wrapper narrowed it.
                int unwrappedWidth = self->viewportWidth;
                if (self->currentTextBlock) {
                  const int inset = self->currentTextBlock->getBlockStyle().totalHorizontalInset();
                  if (inset > 0 && inset < self->viewportWidth) unwrappedWidth = self->viewportWidth - inset;
                }
                int containerWidth = unwrappedWidth;
                bool percentWrapper = false;
                if (!self->containerWidthStack_.empty()) {
                  // An ancestor block set an explicit width (e.g. width:100px wrapper);
                  // percentages and fit-to-container both resolve against it.
                  const ContainerWidthEntry& wrapper = self->containerWidthStack_.back();
                  containerWidth = wrapper.width;
                  percentWrapper = wrapper.fixedWidth != wrapper.width;
                  if (wrapper.fixedWidth > 0) unwrappedWidth = wrapper.fixedWidth;
                }

                if (hasCssHeight && hasCssWidth && dims.width > 0 && dims.height > 0) {
                  // Both CSS height and width set: resolve both, fit the image inside that box,
                  // then clamp to the current container.
                  displayHeight =
                      imgStyle.imageHeight.toPixelsRounded(emSize, self->viewportHeight, self->cssViewport());
                  displayWidth = imgStyle.imageWidth.toPixelsRounded(emSize, containerWidth, self->cssViewport());
                  if (displayHeight < 1) displayHeight = 1;
                  if (displayWidth < 1) displayWidth = 1;
                  // A browser stretches the image to fill a box of a different ratio. We
                  // deliberately do not: the decoders scale each axis independently and would
                  // honour it, so a stylesheet we only partly understand (no min-/max-width, no
                  // box model) could hand us a box that squashes the picture. Fit inside the
                  // requested box and keep the source ratio.
                  const ImageScale box = ImageScale::fit(dims.width, dims.height, displayWidth, displayHeight);
                  displayWidth = std::max(1, roundedQuotient(int64_t{dims.width} * box.num(), box.den()));
                  displayHeight = std::max(1, roundedQuotient(int64_t{dims.height} * box.num(), box.den()));
                  if (displayWidth > containerWidth || displayHeight > self->viewportHeight) {
                    const ImageScale scale = ImageScale::smaller(
                        displayWidth > containerWidth ? ImageScale(containerWidth, displayWidth) : ImageScale(),
                        displayHeight > self->viewportHeight ? ImageScale(self->viewportHeight, displayHeight)
                                                             : ImageScale());
                    displayWidth = roundedQuotient(int64_t{displayWidth} * scale.num(), scale.den());
                    displayHeight = roundedQuotient(int64_t{displayHeight} * scale.num(), scale.den());
                    if (displayWidth < 1) displayWidth = 1;
                    if (displayHeight < 1) displayHeight = 1;
                  }
                  LOG_TRC("EHP", "Display size from CSS height+width: %dx%d", displayWidth, displayHeight);
                } else if (hasCssHeight && !hasCssWidth && dims.width > 0 && dims.height > 0) {
                  // Use CSS height (resolve % against viewport height) and derive width from aspect ratio
                  displayHeight =
                      imgStyle.imageHeight.toPixelsRounded(emSize, self->viewportHeight, self->cssViewport());
                  if (displayHeight < 1) displayHeight = 1;
                  displayWidth = roundedQuotient(int64_t{displayHeight} * dims.width, dims.height);
                  if (displayHeight > self->viewportHeight) {
                    displayHeight = self->viewportHeight;
                    // Rescale width to preserve aspect ratio when height is clamped
                    displayWidth = roundedQuotient(int64_t{displayHeight} * dims.width, dims.height);
                    if (displayWidth < 1) displayWidth = 1;
                  }
                  if (displayWidth > containerWidth) {
                    displayWidth = containerWidth;
                    // Rescale height to preserve aspect ratio when width is clamped
                    displayHeight = roundedQuotient(int64_t{displayWidth} * dims.height, dims.width);
                    if (displayHeight < 1) displayHeight = 1;
                  }
                  if (displayWidth < 1) displayWidth = 1;
                  LOG_TRC("EHP", "Display size from CSS height: %dx%d", displayWidth, displayHeight);
                } else if (hasCssWidth && !hasCssHeight && dims.width > 0 && dims.height > 0) {
                  // Use CSS width (resolve % against container width) and derive
                  // height from aspect ratio.
                  displayWidth = imgStyle.imageWidth.toPixelsRounded(emSize, containerWidth, self->cssViewport());
                  if (displayWidth > containerWidth) displayWidth = containerWidth;
                  if (displayWidth < 1) displayWidth = 1;
                  displayHeight = roundedQuotient(int64_t{displayWidth} * dims.height, dims.width);
                  if (displayHeight > self->viewportHeight) {
                    displayHeight = self->viewportHeight;
                    // Rescale width to preserve aspect ratio when height is clamped
                    displayWidth = roundedQuotient(int64_t{displayHeight} * dims.width, dims.height);
                    if (displayWidth < 1) displayWidth = 1;
                  }
                  if (displayHeight < 1) displayHeight = 1;
                  LOG_TRC("EHP", "Display size from CSS width: %dx%d", displayWidth, displayHeight);
                } else {
                  // Scale to fit current container while maintaining aspect ratio.
                  int maxWidth = containerWidth;
                  int maxHeight = self->viewportHeight;
                  // Never up: a side that fits keeps its 1:1.
                  const ImageScale scale =
                      ImageScale::smaller(dims.width > maxWidth ? ImageScale(maxWidth, dims.width) : ImageScale(),
                                          dims.height > maxHeight ? ImageScale(maxHeight, dims.height) : ImageScale());
                  displayWidth = scale.apply(dims.width);
                  displayHeight = scale.apply(dims.height);
                  LOG_TRC("EHP", "Display size: %dx%d (scale %d/%d)", displayWidth, displayHeight, scale.num(),
                          scale.den());
                }

                // A percentage wrapper (<div class="full60">) is layout for a large screen, where
                // 60% of the column still leaves a picture near its native resolution. On a
                // 480px column it turns a riddle diagram into a thumbnail, so it may enlarge an
                // image but never shrink one below min(native, unwrapped column). Only images
                // sized by the container count: an explicit px/em size or a CSS height is the
                // publisher sizing the image itself and stays as resolved above. A float is left
                // alone too: its percentage width is what leaves room for the text beside it.
                const bool sizedByContainer =
                    !hasCssHeight && (!hasCssWidth || imgStyle.imageWidth.unit == CssUnit::Percent);
                if (percentWrapper && sizedByContainer && self->floatDepth_ == 0 && dims.width > 0 && dims.height > 0) {
                  int floorWidth =
                      hasCssWidth ? imgStyle.imageWidth.toPixelsRounded(emSize, unwrappedWidth, self->cssViewport())
                                  : unwrappedWidth;
                  floorWidth = std::min({floorWidth, unwrappedWidth, static_cast<int>(dims.width)});
                  int floorHeight = static_cast<int>(static_cast<int64_t>(floorWidth) * dims.height / dims.width);
                  if (floorHeight > self->viewportHeight) {
                    floorHeight = self->viewportHeight;
                    floorWidth = static_cast<int>(static_cast<int64_t>(floorHeight) * dims.width / dims.height);
                  }
                  if (floorWidth > displayWidth) {
                    LOG_TRC("EHP", "Percent wrapper floor: %dx%d -> %dx%d", displayWidth, displayHeight, floorWidth,
                            floorHeight);
                    displayWidth = std::max(1, floorWidth);
                    displayHeight = std::max(1, floorHeight);
                  }
                }

                // Inline image path: if inside a CSS float context and the image leaves a
                // usable text column, defer placement beside the following paragraph rather
                // than emitting it as a centered block.
                // Concept inspired by CidVonHighwind/microreader and KOReader/CREngine research.
                //
                // Width: the float must leave at least half the column for text, otherwise the
                //   wrapped lines are too narrow to read — fall back to a centered block.
                // Height: a real figright/figleft illustration (e.g. a half-page Gutenberg plate)
                //   is much taller than a drop-cap or decorator, so allow up to a full viewport.
                //   attachPendingFloatImage() splits anything taller than the remaining page into
                //   a continuation tile on the next page; capping at viewportHeight keeps that
                //   single-continuation split correct (tileB never exceeds one page).
                const bool isInlineCandidate = self->floatDepth_ > 0 && displayWidth <= self->viewportWidth / 2 &&
                                               displayHeight <= self->viewportHeight;
                if (isInlineCandidate) {
                  if (self->pendingInlineImage_.active) self->letGoOfWaitingFloat();
                  self->pendingInlineImage_.cachedPath = std::move(cachedImagePath);
                  self->pendingInlineImage_.epubEntryPath = resolvedPath;
                  self->pendingInlineImage_.width = static_cast<int16_t>(displayWidth);
                  self->pendingInlineImage_.height = static_cast<int16_t>(displayHeight);
                  self->pendingInlineImage_.alt = alt;
                  self->pendingInlineImage_.isRight =
                      (self->floatDepth_ > 0) && self->floatOpenSides_[self->floatDepth_ - 1];
                  self->pendingInlineImage_.linkHash = self->imageLinkHash(displayWidth, displayHeight);
                  self->pendingInlineImage_.active = true;
                  LOG_TRC("EHP", "Inline image deferred: w=%d h=%d", displayWidth, displayHeight);
                  // Don't flush the current text block — let it continue into the next paragraph.
                  self->depth += 1;
                  return;
                }

                // A small image in a run of text is set in its line, as a word is. A paragraph that holds nothing
                // else places its images below once it ends (placeImageOnlyParagraph). Inside a <sup> or <sub>
                // without a vertical-align of its own it is raised or lowered with the text around it.
                LineImageAlign lineAlign;
                if (imgStyle.hasVerticalAlign()) {
                  lineAlign = {imgStyle.verticalAlign, imgStyle.verticalAlignShift, imgStyle.verticalAlignPercent};
                } else if (self->effectiveSup || self->effectiveSub) {
                  lineAlign.align = self->effectiveSup ? CssVerticalAlign::Super : CssVerticalAlign::Sub;
                }
                const ImageMargins margins{
                    std::max<int16_t>(
                        imgStyle.marginTop.toPixelsInt16(emSize, self->viewportWidth, self->cssViewport()), 0),
                    std::max<int16_t>(
                        imgStyle.marginBottom.toPixelsInt16(emSize, self->viewportWidth, self->cssViewport()), 0)};
                if (self->takesLineImage(imgStyle, displayWidth, displayHeight) &&
                    self->addLineImage(resolvedPath, alt, displayWidth, displayHeight, lineAlign, margins)) {
                  self->depth += 1;
                  return;
                }

                // Block image path (existing behaviour) — flush text before placing image
                // Flush any pending text block so it appears before the image
                //
                // Every return from here counts the <img> as open: its endElement takes the depth
                // back down whether or not the image was placed. A return that skipped it (out of
                // memory placing the image) left every bold, italic and alignment scope off by one
                // for the rest of the chapter. Ported from crosspoint-reader PR #4472 by Justin
                // Mitchell.
                if (self->partWordBufferIndex > 0 && !self->flushPartWordBuffer()) {
                  self->depth += 1;
                  return;
                }
                self->dropHeldBidiControls();  // the paragraph before the image ends here
                if (self->currentTextBlock && !self->currentTextBlock->isEmpty()) {
                  BlockStyle parentBlockStyle = self->currentTextBlock->getBlockStyle();
                  parentBlockStyle.clearVerticalSpacing();  // it goes around the paragraph, not around the image in it
                  self->startNewTextBlock(parentBlockStyle);
                  // Text after the image is not the paragraph's first line (placeImageWithBlockSpacing).
                  if (self->currentTextBlock) self->currentTextBlock->getBlockStyle().fromLineFeed = true;
                }
                self->breakAtPendingTocAnchorHere();
                self->placeImageWithBlockSpacing(cachedImagePath, resolvedPath, alt, displayWidth, displayHeight,
                                                 margins, self->visibleTextOffset_,
                                                 self->imageLinkHash(displayWidth, displayHeight));
                self->pictureOnLine_ = true;
                self->depth += 1;
                return;
              }  // layout geometry block
            } else if (probe == ImageProbe::NoMemory) {
              LOG_DBG("EHP", "Image header left for a later build: %s", resolvedPath.c_str());
            } else {
              LOG_ERR("EHP", "Failed to read image dimensions from ZIP: %s", resolvedPath.c_str());
            }
          }  // isImageCandidate
        }
      }

      handleImageFallback();
      return;
    }
  }

  // Track body element depth for paragraph index counting and for the visible-text count, which
  // starts inside it. Case-insensitive: the KOReader mappers lowercase tag names, so text under a
  // <BODY> is source text to them and must be here too.
  if (strcasecmp(name, "body") == 0 && self->xpathBodyDepth < 0) {
    self->xpathBodyDepth = self->depth;
  }

  // Count <p> sibling indices at body-child level. Must happen BEFORE the display:none
  // check so that hidden <p> elements are still counted, matching ChapterXPathIndexer's
  // counting (pure XML, no CSS). This ensures paragraph indices in the section cache LUT
  // align with KOReader's crengine XPath indices.
  if (self->xpathBodyDepth >= 0 && self->depth == self->xpathBodyDepth + 1 && !self->carried_) {
    if (strcmp(name, "p") == 0) {
      self->xpathParagraphIndex++;
    }
  }

  // <li> can appear nested inside <ul>/<ol> at any depth, so count it globally —
  // not at body-child level. The running count must match what the runtime reverse
  // mapper sees so getPageForListItemIndex can snap a KOReader li XPath to a page.
  if (self->xpathBodyDepth >= 0 && strcmp(name, "li") == 0 && !self->carried_) {
    self->xpathListItemIndex++;
  }

  if (VisibleText::isSkippedTag(name)) {  // a style sheet or a script too, which some books have in the text
    // start skip
    self->skipUntilDepth = self->depth;
    self->depth += 1;
    return;
  }

  // Ported from crosspoint-reader PR #2665 ("feat(epub): native <ruby> support for Chinese, Japanese", Phạm Bình An /
  // @brianhuster) and #3102 ("fix(ruby): don't flush while in a ruby group"). Theirs: the state machine, the
  // collapsed <rt> text, an <rt> without a base appending to the last group, no split inside a group. Ours: the
  // groups go to a table cell's own text, the split waits a bounded number of tokens, stray <rt>/<rtc> text stays
  // inline, and <rp> stays visible text for KOSync.
  if (self->rubyDepth_ < 0 && strcmp(name, "ruby") == 0) {
    if (self->partWordHasText()) {
      if (!self->flushPartWordGlued()) return;
    }
    self->rubyDepth_ = self->depth;
    self->rubyHasGroup_ = false;
    const ParsedText* target = self->wordTarget();
    self->rubyGroupStart_ = target ? target->size() : kNoRubyGroup;
    // The generic inline path below does the rest.
  } else if (self->rubyDepth_ >= 0 && strcmp(name, "rtc") == 0) {
    self->rtcDepth_ = self->depth;
  } else if (self->rubyDepth_ >= 0 && self->rtcDepth_ < 0 && self->rtDepth_ < 0 && strcmp(name, "rt") == 0) {
    if (self->partWordHasText()) {
      if (!self->flushPartWordGlued()) return;
    }
    self->rtDepth_ = self->depth;
    self->rubyText_.clear();
    self->rtVisibleOffset_ = self->visibleTextOffset_;
    self->depth += 1;
    return;
  }

  // removed skipping of doc-pagebreak and epub:type="pagebreak"
  // as publishers sometimes wrap actual content in these tags
  /*
  if (atts != nullptr) {
    for (int i = 0; atts[i]; i += 2) {
      if (strcmp(atts[i], "role") == 0 && strcmp(atts[i + 1], "doc-pagebreak") == 0 ||
          strcmp(atts[i], "epub:type") == 0 && strcmp(atts[i + 1], "pagebreak") == 0) {
        self->skipUntilDepth = self->depth;
        self->depth += 1;
        return;
      }
    }
  }
  */

  // Detect internal <a href="..."> links (footnotes, cross-references)
  // Note: <aside epub:type="footnote"> elements are rendered as normal content
  // without special handling. Links pointing to them are collected as footnotes.
  if (strcmp(name, "a") == 0) {
    const char* href = getAttribute(atts, "href");

    bool isInternalLink = isInternalEpubLink(href);

    // Special case: javascript:void(0) links with data attributes
    // Example: <a href="javascript:void(0)"
    // data-xyz="{&quot;name&quot;:&quot;OPS/ch2.xhtml&quot;,&quot;frag&quot;:&quot;id46&quot;}">
    if (href && strncmp(href, "javascript:", 11) == 0) {
      isInternalLink = false;
      // Its target is in those, which nothing here reads: the words stay, without a link.
    }

    if (isInternalLink) {
      // Flush buffer before style change
      if (self->partWordHasText()) {
        if (!self->flushPartWordGlued()) return;
      }
      self->insideFootnoteLink = true;
      self->footnoteLinkDepth = self->depth;
      if (!FsHelpers::fitHref(href, self->currentFootnote.href, sizeof(self->currentFootnote.href))) {
        // A truncated href would be navigated as-is and land nowhere. Keep the link's styling,
        // record no footnote for it (R4: refuse the entry rather than store a broken one). Nor does one the SAX
        // parser cut fit: it keeps 383 bytes of a value, 127 once decoded, and fewer only in a tag whose other
        // attributes take up its whole room.
        self->noteCapOverflow(kCapFootnoteHref, "footnote href length");
      }
      self->currentFootnote.number[0] = '\0';
      self->currentFootnoteLinkTextLen = 0;
      self->currentFootnoteHoldsImage_ = false;
      self->currentFootnoteLeadsToDocument_ = -1;

      // Apply underline style to visually indicate the link
      self->underlineUntilDepth = std::min(self->underlineUntilDepth, self->depth);
      StyleStackEntry entry;
      entry.depth = self->depth;
      entry.hasUnderline = true;
      entry.underline = true;
      // The generic inline path below never runs for an internal link, so vertical-align has to be
      // folded in here or it is lost. Publishers mark footnote references as
      // `a { vertical-align: super }` at least as often as they wrap them in <sup>, and those
      // references were rendering full-size on the baseline.
      // Ported from crosspoint-reader PR #3355 (Julia <julia@uxj.io>). Their fix extracts the same
      // helper; ours additionally honours `baseline` as an explicit cancel, which our inline path
      // already did and theirs does not.
      // Not upstream's: they raise the reference but leave it full-size, which does not match <sup>. The helper sets
      // the default size first, so publisher CSS on the link (`a.fn { font-size: 0.7em }`) still wins over the 50%.
      // Its weight, style, small caps and font family were lost here in the same way.
      self->applyInlineCssToEntry(entry, cssStyle, /*readVerticalAlign=*/true);
      if (!self->pushOrStop(self->inlineStyleStack, entry, "the inline style stack")) return;
      self->updateEffectiveInlineStyle();
      self->openBidiEdge(cssStyle, /*inlineElement=*/true);

      // Skip the rest of CSS resolution — the styling this <a> needs is applied above
      self->depth += 1;
      return;
    }
  }

  // Track CSS float depth — used to detect inline images beside paragraph text.
  // Fixed-size array, cap at kMaxFloatDepth — deeper nesting is pathological.
  const bool isFloated = cssStyle.hasCssFloat() && cssStyle.cssFloat != CssFloat::None;
  if (isFloated && self->floatDepth_ < ChapterHtmlSlimParser::kMaxFloatDepth) {
    self->floatOpenDepths_[self->floatDepth_] = self->depth;
    self->floatOpenSides_[self->floatDepth_] = (cssStyle.cssFloat == CssFloat::Right);
    self->floatDepth_++;
  }
  if (cssStyle.hasDisplay() && cssStyle.display == CssDisplay::Inline && isHeaderOrBlock(name) &&
      self->inlineBlockDepth_ == INT_MAX) {
    self->inlineBlockDepth_ = self->depth;
  }

  const bool isList = strcmp(name, "ul") == 0 || strcmp(name, "ol") == 0;
  if (isList) {
    ListEntry list;
    list.depth = self->depth;
    if (name[0] == 'o') {
      list.style = listStyleOfTypeAttribute(getAttribute(atts, "type"));
      int start = 0;
      if (readIntAttribute(getAttribute(atts, "start"), start)) list.counter = start - 1;  // each <li> counts first
    }
    if (cssStyle.hasListStyle()) list.style = cssStyle.listStyle;
    // Open at a resumed page's start: its items before the page count on.
    if (self->resume_ && self->resumedTags_ > 0) list.counter += self->resume_->tags[self->resumedTags_ - 1].items;
    if (!self->pushOrStop(self->listStack, list, "the list stack")) return;
  }

  const int emSize = self->renderer.getFontAscenderSize(self->fontId);
  auto userAlignmentBlockStyle = BlockStyle::fromCssStyle(
      cssStyle, emSize, static_cast<CssTextAlign>(self->paragraphAlignment), self->viewportWidth, self->cssViewport());
  userAlignmentBlockStyle.direction = self->blockDirection(cssStyle);
  self->takeTextAlign(userAlignmentBlockStyle, self->elementFlow_);
  // As in CSS, a list's own padding on its start side replaces the default and its margin there adds to it. A <dd>'s
  // default is a margin, the same 40 px in a browser.
  const auto listPadding = static_cast<int16_t>(emSize * LIST_DEFAULT_PADDING_HALF_EMS / 2);
  if (isList) {
    if (self->startSideIsRight()) {
      if (!cssStyle.hasPaddingRight()) userAlignmentBlockStyle.paddingRight = listPadding;
    } else if (!cssStyle.hasPaddingLeft()) {
      userAlignmentBlockStyle.paddingLeft = listPadding;
    }
  } else if (strcmp(name, "dd") == 0) {
    if (self->startSideIsRight()) {
      if (!cssStyle.hasMarginRight()) userAlignmentBlockStyle.marginRight = listPadding;
    } else if (!cssStyle.hasMarginLeft()) {
      userAlignmentBlockStyle.marginLeft = listPadding;
    }
  } else if (strcmp(name, "blockquote") == 0) {
    // A margin on both sides in a browser, its default too; the book's own replaces it, side by side. 1 em, less where
    // the text would be left under half the page (nested quotes, a small page).
    // Ported from CrossInk 43b3a78a (Julia Nguyen / @uxjulia).
    int insets = userAlignmentBlockStyle.totalHorizontalInset();
    for (const auto& entry : self->blockInsetStack_) insets += entry.left + entry.right;
    const auto margin = static_cast<int16_t>(std::clamp((self->viewportWidth / 2 - insets) / 2, 0, emSize));
    if (!cssStyle.hasMarginLeft()) userAlignmentBlockStyle.marginLeft = margin;
    if (!cssStyle.hasMarginRight()) userAlignmentBlockStyle.marginRight = margin;
  }

  // An element drawn as a box (borders, a background shade): its border joins its padding, which its content is laid
  // out inside, and its vertical padding is the frame's to place (openBox, at the end of this tag). A floated one's
  // block is made without all that until its first word (WaitingBox).
  BoxPlan box = self->planBox(name, cssStyle, isFloated, userAlignmentBlockStyle);
  const bool boxed = box.boxed && !isFloated;
  const bool boxWaits = box.boxed && isFloated;
  if (boxed) {
    userAlignmentBlockStyle.paddingLeft = box.scope.padLeft;
    userAlignmentBlockStyle.paddingRight = box.scope.padRight;
    userAlignmentBlockStyle.paddingTop = userAlignmentBlockStyle.paddingBottom = 0;
  }

  // This element's own inset is what its children inherit; capture it before the ancestors are
  // folded in, or each level would count itself once per descendant.
  const int16_t ownInsetLeft = userAlignmentBlockStyle.leftInset();
  const int16_t ownInsetRight = userAlignmentBlockStyle.rightInset();
  self->addAncestorInsets(userAlignmentBlockStyle, emSize);
  if (box.boxed) {
    // The frame is the element's margin edge: its insets less its padding, border included.
    box.scope.left = std::max<int16_t>(0, userAlignmentBlockStyle.marginLeft);
    box.scope.right =
        static_cast<int16_t>(self->viewportWidth - std::max<int16_t>(0, userAlignmentBlockStyle.marginRight));
  }

  // Containers that are not BLOCK_TAGS (<ul>, <ol>, <section>, <article>, <aside>, <main>) are still
  // blocks with vertical spacing of their own. Each starts an empty block holding its top spacing,
  // which its first child merges into (collapsing with the child's margin-top, as under a wrapper
  // <div>); its bottom spacing is held for the end tag like any block element's. The block's
  // horizontal inset is the enclosing one, not the container's (pushed below, for the children):
  // a list marker still waiting from an enclosing <li> lands in it. Table cells lay their text out
  // apart from the page's blocks, so a container inside one is left alone.
  const bool isBlockContainer = matches(name, INSET_CONTAINER_TAGS, NUM_INSET_CONTAINER_TAGS) && !isHeaderOrBlock(name);
  if (isBlockContainer && !self->currentTableCell) {
    if (self->partWordBufferIndex > 0 && !self->flushPartWordBuffer()) return;
    BlockStyle containerTop = BlockStyle::fromCssStyle(
        CssStyle{}, emSize, static_cast<CssTextAlign>(self->paragraphAlignment), self->viewportWidth);
    containerTop.marginTop = userAlignmentBlockStyle.marginTop;
    containerTop.paddingTop = userAlignmentBlockStyle.paddingTop;
    containerTop.direction = userAlignmentBlockStyle.direction;  // for text of its own, ahead of any child
    self->addAncestorInsets(containerTop, emSize);
    self->startNewTextBlock(containerTop);
    self->holdBottomSpacing(userAlignmentBlockStyle, isFloated);
  }

  if ((ownInsetLeft > 0 || ownInsetRight > 0 || boxWaits) &&
      self->blockInsetStack_.size() < ChapterHtmlSlimParser::kMaxBlockInsetDepth &&
      matches(name, INSET_CONTAINER_TAGS, NUM_INSET_CONTAINER_TAGS)) {
    if (!self->pushOrStop(self->blockInsetStack_, BlockInsetEntry{self->depth, ownInsetLeft, ownInsetRight},
                          "the block inset stack")) {
      return;
    }
  }

  // A <span> the book styles display:block is laid out as a block (#388): St. Martin's chapter
  // heads are two of them in one <h1>, the number above the title. Not when floated (out of flow,
  // and a floated span is a drop cap), not inside a table (cells lay their text out apart from
  // the page's blocks), and not inside another such span.
  const bool opensBlockSpan = strcmp(name, "span") == 0 && cssStyle.hasDisplay() &&
                              cssStyle.display == CssDisplay::Block && !isFloated && !self->currentTable &&
                              self->blockSpan_.depth == INT_MAX;

  if (self->bidiEdgeCount_ > 0 && ((isBlockContainer && !self->currentTableCell) || opensBlockSpan ||
                                   (isHeaderOrBlock(name) && strcmp(name, "br") != 0))) {
    self->enterBlockInBidiEdges();
  }

  {
    const TocBreakHeld held(*self);
    // Block/header boundaries must flush any buffered trailing word first.
    // Otherwise tags like ..."item?"<p ...> can carry the final word into the next paragraph.
    if (self->partWordBufferIndex > 0 &&
        ((matches(name, HEADER_TAGS, NUM_HEADER_TAGS)) ||
         (matches(name, BLOCK_TAGS, NUM_BLOCK_TAGS) && strcmp(name, "br") != 0) || opensBlockSpan)) {
      if (!self->flushPartWordBuffer()) return;
    }
    // A cell laid out as the page's paragraphs ends its paragraph at a block, as the page does: its words so far go
    // out, and the block's start a paragraph of their own (they ran on into one). A grid cell's lines are its row's:
    // there the block starts a paragraph in the cell's text, and its first one aligns them all. Books set
    // <td><p class="right">.
    if (endsCellParagraph(name) && !self->endCellParagraph()) return;
  }
  if (endsCellParagraph(name) && self->currentTableCell && self->currentTableCell->text &&
      self->currentTableCell->text->isEmpty()) {
    self->alignCellText(*self->currentTableCell->text);
  }

  // CSS page-break-before / page-break-after: always. The break before waits for the block's
  // startNewTextBlock, which lays out the paragraph still pending before it: taken here, the page
  // was emitted first and that paragraph went over with this block. The break after is taken at
  // the first content after the end tag. Not inside a table, whose rows are placed as a whole.
  const bool breakableBlock =
      matches(name, HEADER_TAGS, NUM_HEADER_TAGS) || matches(name, BLOCK_TAGS, NUM_BLOCK_TAGS) || opensBlockSpan;
  if (breakableBlock && !self->currentTable && !self->carried_) {
    if (self->carriedTop_ && (cssStyle.pageBreakBefore || cssStyle.pageBreakAfter)) {
      self->carriedTop_ = false;  // the converter's cut, dropped (beginCarried)
    } else {
      if (cssStyle.pageBreakBefore) self->pageBreakPending_ = true;
      if (cssStyle.pageBreakAfter && self->breakAfterCount_ < ChapterHtmlSlimParser::kMaxBreakAfterDepth) {
        self->breakAfterDepths_[self->breakAfterCount_++] = self->depth;
      }
    }
  }

  if (opensBlockSpan) {
    self->startBlockSpan(cssStyle, userAlignmentBlockStyle);
    // Its size and margins went to its block. What the span branch below still pushes as an
    // inline entry is its weight, style and decoration: the parts that end with the span.
    cssStyle.defined.fontSizeMultiplier = 0;
    cssStyle.defined.marginLeft = 0;
    cssStyle.defined.verticalAlign = 0;
  }

  if (matches(name, HEADER_TAGS, NUM_HEADER_TAGS)) {
    self->pushBlockStyleEntry(cssStyle, /*boldByItself=*/true);
    self->currentBlockSizeFromRoot_ = cssStyle.hasFontSizeMultiplier() && cssStyle.fontSizeRootRelative;
    auto headerBlockStyle =
        BlockStyle::fromCssStyle(cssStyle, emSize, CssTextAlign::Center, self->viewportWidth, self->cssViewport());
    if (boxed) {
      headerBlockStyle.paddingLeft = static_cast<int16_t>(headerBlockStyle.paddingLeft + box.extraLeft);
      headerBlockStyle.paddingRight = static_cast<int16_t>(headerBlockStyle.paddingRight + box.extraRight);
      headerBlockStyle.paddingTop = headerBlockStyle.paddingBottom = 0;
    }
    self->addAncestorInsets(headerBlockStyle, emSize);
    headerBlockStyle.direction = self->blockDirection(cssStyle);
    headerBlockStyle.textAlignDefined = true;
    headerBlockStyle.keepWithNext = true;
    headerBlockStyle.keepsBookIndent = true;
    if (self->booksHeadingAlignmentStands(cssStyle)) {
      headerBlockStyle.alignment = cssStyle.textAlign;
    }
    // Apply default heading sizing when no explicit CSS font-size is set.
    // Concept inspired by CidVonHighwind/microreader. h1-h3 get default multipliers;
    // h4-h6 stay at 1.0. The multiplier (default or CSS) is snapped to the size ladder
    // by resolveBlockFont() once the block is complete, so headings render with a real
    // taller font when one exists and only the residual is glyph-scaled.
    if (!cssStyle.hasFontSizeMultiplier()) {
      const int level = name[1] - '0';  // 'h1'->1, 'h2'->2, …
      if (level >= 1 && level <= 3) {
        headerBlockStyle.fontSizeMultiplier = kHeadingMultiplier[level - 1];
      }
    }
    if (self->headingDepth_ == INT_MAX) {
      self->headingDepth_ = self->depth;
      self->headingAlignment_ = headerBlockStyle.alignment;
      self->headingFontSizeMultiplier_ = headerBlockStyle.fontSizeMultiplier;
    }
    self->holdBottomSpacing(headerBlockStyle, isFloated);
    self->startNewTextBlock(headerBlockStyle);
    if (self->headingDepth_ == self->depth) {
      self->headingPage_ = self->completedPageCount;
      self->headingPageElements_ = self->currentPage ? self->currentPage->elements.size() : 0;
    }
    self->currentBlockOwnerDepth_ = self->depth;
    self->updateEffectiveInlineStyle();
  } else if (matches(name, BLOCK_TAGS, NUM_BLOCK_TAGS)) {
    if (isZeroHeightSpacerParagraph(name, styleAttr)) {
      // Preserve paragraph break semantics for this <p>, but skip its inner text payload.
      self->pushBlockStyleEntry(cssStyle);
      self->currentBlockSizeFromRoot_ = cssStyle.hasFontSizeMultiplier() && cssStyle.fontSizeRootRelative;
      auto blockStyle = userAlignmentBlockStyle;
      self->holdBottomSpacing(blockStyle, isFloated);
      self->startNewTextBlock(blockStyle);
      self->currentBlockOwnerDepth_ = self->depth;
      self->updateEffectiveInlineStyle();

      // `<`, not `=`: inside a transparent-text ancestor the slot already holds a shallower
      // depth, and overwriting it would end the ancestor's scope when this spacer closes.
      if (self->depth < self->skipTextUntilDepth) self->skipTextUntilDepth = self->depth;
      self->depth += 1;
      return;
    }

    if (strcmp(name, "br") == 0) {
      // A <br> ends the line it stands on, and adds a blank line only when that line is empty, as a browser lays it
      // out. A line with a word or a picture on it has content, and its <br> adds nothing: a contents entry Calibre
      // ends with <br class="calibre1"/> takes one line, not two. A line is empty when nothing came since the block
      // began or since a close that ends a line (lineStartTokens_, closeEndsLine). Counted before the flush below,
      // whose layout may hyphenate. The blank line goes in the padding, which a merge adds up and no margin collapses
      // into: a run of <br> gives a line each, and the paragraph after it keeps its own margin-top. (It was decided
      // at the next block once, from whether the <br>'s block had stayed empty, which also counted the <br> that ends
      // a block's last line, and a merge that took the larger margin made a run of them one line.) A table cell lays
      // its text out apart from the page's blocks, a nested table's included: its <br> leaves the block around the
      // table alone (a run of them in a cell put a blank line under the table) and starts a line of the cell's text,
      // of which none is blank.
      const bool endsLineBefore = std::exchange(self->resumedAtLineEnd_, false);
      const bool lineHasContent = endsLineBefore || self->currentTableCell != nullptr ||
                                  (self->currentTable && self->currentTable->depth > 1) || self->pictureOnLine_ ||
                                  self->lineTokensSoFar() > self->lineStartTokens_;
      if (self->partWordBufferIndex > 0) {
        // flush word preceding <br/> to currentTextBlock before calling startNewTextBlock
        if (!self->flushPartWordBuffer()) return;
      }
      self->breakCellLine(TokenBoundary::LineStart::Line);
      // Build a neutral <br> style that keeps inline alignment/indent context but avoids
      // carrying cumulative margins from previous empty blocks (which can force spurious page breaks).
      const BlockStyle& currentStyle = self->currentTextBlock->getBlockStyle();
      BlockStyle brStyle;
      brStyle.alignment = currentStyle.alignment;
      brStyle.textAlignDefined = currentStyle.textAlignDefined;
      brStyle.direction = currentStyle.direction;  // the block it splits
      // The horizontal inset is the enclosing block's, not the <br>'s: a <br> splits one
      // paragraph into several blocks, and all of them sit inside the same containing block.
      // (Vertical margins are deliberately not carried — they would repeat per line.)
      self->addAncestorInsets(brStyle, emSize);
      // text-indent is not inherited across <br>: it applies to the first line of a block only.
      // Span-based indents (poem stanza pattern) are applied directly to each block at span-open time.
      // The font size is: the next line belongs to the same heading or paragraph. All three fields
      // travel together -- the block may already be resolved (a long block is laid out in parts),
      // and resolveBlockFont leaves a resolved style alone.
      if (self->currentBlockOwnerDepth_ >= 0) {
        brStyle.fontSizeMultiplier = currentStyle.fontSizeMultiplier;
        brStyle.headingFontId = currentStyle.headingFontId;
        brStyle.fontResolved = currentStyle.fontResolved;
        brStyle.keepWithNext = currentStyle.keepWithNext;
      }
      if (!lineHasContent) {
        brStyle.paddingTop =
            static_cast<int16_t>(self->lineCompression.apply(self->renderer.getLineHeight(self->fontId)));
      }
      brStyle.fromBrElement = true;
      const bool afterParagraph = !lineHasContent && !self->currentTextBlock->isEmpty();
      self->startNewTextBlockWithinElements(brStyle);
      // The line above ended with its own element: the extra paragraph spacing under it is between two paragraphs, and
      // stays (applyBlockTopSpacing).
      if (afterParagraph) self->extraGapEnd_ = -1;
    } else {
      self->pushBlockStyleEntry(cssStyle);
      self->currentBlockSizeFromRoot_ = cssStyle.hasFontSizeMultiplier() && cssStyle.fontSizeRootRelative;
      auto blockStyle = userAlignmentBlockStyle;
      if (self->depth > self->headingDepth_) self->applyHeadingScope(blockStyle, cssStyle);
      // A list's items and the blocks inside them, and <pre>: the reader's Paragraph Indent is for running text. A
      // <pre> takes no indent its CSS does not set at all (BlockStyle::preformatted), nor does a block inside one,
      // which inherits its white-space (whiteSpace_ is this element's, set above).
      const bool preformatted = strcmp(name, "pre") == 0 || CssWhiteSpaces::keepsSpaces(self->whiteSpace_);
      if (preformatted) blockStyle.preformatted = true;
      const bool listItem = strcmp(name, "li") == 0 || !self->listStack.empty();
      if (listItem) blockStyle.listItem = true;
      if (preformatted || listItem) blockStyle.keepsBookIndent = true;
      self->holdBottomSpacing(blockStyle, isFloated);
      self->startNewTextBlock(blockStyle);
      self->currentBlockOwnerDepth_ = self->depth;
      self->updateEffectiveInlineStyle();
      // A list item's first letter follows its marker: no ::first-letter cap there.
      if (strcmp(name, "li") != 0) self->armFirstLetter(name, classAttr, idAttr);

      if (strcmp(name, "li") == 0) {
        if (!self->listStack.empty()) {
          ListEntry& list = self->listStack.back();
          if (!readIntAttribute(getAttribute(atts, "value"), list.counter)) list.counter += 1;
          formatListMarker(self->pendingListMarker_, sizeof(self->pendingListMarker_),
                           cssStyle.hasListStyle() ? cssStyle.listStyle : list.style, list.counter);
        }
      }
    }
  } else if (strcmp(name, "hr") == 0 && self->currentTable) {
    // A rule inside a table is not drawn: a grid cell holds lines and a picture, and while the table is open the page's
    // flow is its rows'. Drawn there, the rule moved the page down under the rows packed for it, which then no longer
    // fitted where they were packed (an arena build stopped there, the chapter cut at the table), or it emitted the
    // page from under them. It ends the paragraph before it, as any block in a cell does.
    if (self->partWordBufferIndex > 0 && !self->flushPartWordBuffer()) return;
    self->nextWordContinues = false;
    if (!self->endCellParagraph()) return;
  } else if (strcmp(name, "hr") == 0) {
    if (self->partWordBufferIndex > 0) {
      if (!self->flushPartWordBuffer()) return;
    }
    self->makePages();  // keeps the drained block for the next paragraph to merge into (see the <table> handler)
    self->clearSpentBlockStyle(self->depth);
    self->applyPendingPageBreak();
    // Beside a picture that already stands the rule stays: it is no taller than a line's blank.
    if (self->pendingInlineImage_.active) self->moveBelowFloats();
    // A rule the book leaves nothing to draw of has no line: a section break that is a centred dash, with the <hr> kept
    // for the structure, or a blank the <hr>'s height makes (#1081), which keeps its room.
    if (self->embeddedStyle && cssStyle.hidesRule()) {
      if (!self->placeUndrawnRuleSpace(cssStyle, userAlignmentBlockStyle, emSize)) return;
    } else {
      // Half a line above and below where the book sets no margin.
      const int halfLine = self->lineCompression.apply(self->renderer.getLineHeight(self->fontId)) / 2;
      const int marginBottom =
          cssStyle.hasMarginBottom() ? std::max<int>(userAlignmentBlockStyle.marginBottom, 0) : halfLine;
      if (!self->placeSpaceAbove(cssStyle.hasMarginTop() ? userAlignmentBlockStyle.marginTop : halfLine)) return;
      // On a fresh page, its y is below any open box's top padding.
      if (!self->makeRoomFor(1 + std::min(marginBottom, halfLine))) return;
      // Render the rule centered at 50% width (25%→75%) rather than edge-to-edge, matching
      // the conventional reader default. Books rarely set hr width in their own CSS. In a box, of the box's width.
      int areaLeft = 0;
      int areaWidth = self->viewportWidth;
      if (!self->boxScopes_.empty()) {
        const BoxScope& box = self->boxScopes_.back();
        areaLeft = box.left + box.padLeft;
        areaWidth = std::max(2, box.right - box.padRight - areaLeft);
      }
      const int16_t hrWidth = static_cast<int16_t>(areaWidth / 2);
      const int16_t hrX = static_cast<int16_t>(areaLeft + areaWidth / 4);
      if (auto hr = makeUniqueNoThrow<PageHR>(hrX, self->currentPageNextY, hrWidth)) {
        self->noteElementOnPage(self->visibleTextOffset_);
        if (!self->addPageElement(std::move(hr))) return;
      }
      self->goDown(1);
      self->noteBoxContent(self->currentPageNextY);
      self->goDown(marginBottom);
      self->lastBlockMarginBottom = static_cast<int16_t>(std::min<int>(marginBottom, INT16_MAX));
    }
    // A merge takes the new block's indents: those of the paragraph or the elements the rule stands in.
    BlockStyle afterRule;
    if (self->currentTextBlock) {
      const BlockStyle& around = self->currentTextBlock->getBlockStyle();
      afterRule.marginLeft = around.leftInset();
      afterRule.marginRight = around.rightInset();
    }
    self->startNewTextBlock(afterRule);
  } else if (matches(name, BOLD_TAGS, NUM_BOLD_TAGS) || matches(name, ITALIC_TAGS, NUM_ITALIC_TAGS) ||
             matches(name, UNDERLINE_TAGS, NUM_UNDERLINE_TAGS) ||
             matches(name, STRIKETHROUGH_TAGS, NUM_STRIKETHROUGH_TAGS) || strcmp(name, "sup") == 0 ||
             strcmp(name, "sub") == 0) {
    // Flush buffer before style change so preceding text gets current style
    if (self->partWordHasText()) {
      if (!self->flushPartWordGlued()) return;
    }
    // What the tag does by itself, then its own CSS over it.
    StyleStackEntry entry;
    entry.depth = self->depth;  // Track depth for matching pop
    entry.hasBold = entry.bold = matches(name, BOLD_TAGS, NUM_BOLD_TAGS) && !cssStyle.inheritsFontWeight();
    entry.hasItalic = entry.italic = matches(name, ITALIC_TAGS, NUM_ITALIC_TAGS) && !cssStyle.inheritsFontStyle();
    entry.hasUnderline = entry.underline = matches(name, UNDERLINE_TAGS, NUM_UNDERLINE_TAGS);
    entry.hasStrikethrough = entry.strikethrough = matches(name, STRIKETHROUGH_TAGS, NUM_STRIKETHROUGH_TAGS);
    entry.hasSup = entry.sup = strcmp(name, "sup") == 0;
    entry.hasSub = entry.sub = strcmp(name, "sub") == 0;
    // A <u> whose CSS draws another line, or none, has no underline of its own; an <s> no strikethrough.
    if (cssStyle.hasTextDecoration()) entry.underline = entry.strikethrough = false;
    // Stylesheet resets set <sup> and <sub> on the baseline and move them by position, which is not read: they stay
    // raised and lowered.
    const bool readsVerticalAlign = !entry.sup && !entry.sub;
    self->applyInlineCssToEntry(entry, cssStyle, readsVerticalAlign);
    // The line of a <u> or <s> goes through what is inside it, whatever the CSS there says.
    if (entry.underline) self->underlineUntilDepth = std::min(self->underlineUntilDepth, self->depth);
    if (entry.strikethrough) self->strikethroughUntilDepth = std::min(self->strikethroughUntilDepth, self->depth);
    if (!self->pushOrStop(self->inlineStyleStack, entry, "the inline style stack")) return;
    self->updateEffectiveInlineStyle();
  } else if (strcmp(name, "span") == 0 || !isHeaderOrBlock(name)) {
    // Drop cap: a left-floated span with a large font-size opening an empty paragraph.
    // Capture its text for float-zone rendering instead of pushing an inline entry
    // (the per-word size channel would clamp the cap to 250%).
    if (self->tryStartDropCapCapture(cssStyle)) {
      self->depth += 1;
      return;
    }
    // Handle span and other inline elements for CSS styling.
    // <small>/<big> carry UA-default sizes (80%/120%) even without any CSS rule.
    const bool isSmallTag = strcmp(name, "small") == 0;
    const bool isBigTag = strcmp(name, "big") == 0;
    const bool framesCode =
        self->codeStyle_ && !self->vertical_ && self->preDepth_ == INT_MAX && strcmp(name, "code") == 0;
    // Block containers that are not BLOCK_TAGS (<ul>, <blockquote>, <section>, ...) land here too,
    // for their font properties. Their margin-left is an inset (blockInsetStack_), not a per-line
    // indent: taken as one it overwrote the text-indent of the paragraph still open before them.
    const bool spanIndent = cssStyle.hasMarginLeft() && !matches(name, INSET_CONTAINER_TAGS, NUM_INSET_CONTAINER_TAGS);
    StyleStackEntry entry;
    entry.depth = self->depth;  // Track depth for matching pop
    if (self->applyCssFontFamilyToEntry(entry, cssStyle) || cssStyle.hasFontWeight() || cssStyle.hasFontStyle() ||
        cssStyle.hasTextDecoration() || cssStyle.hasVerticalAlign() || cssStyle.hasSmallCaps() || spanIndent ||
        cssStyle.hasFontSizeMultiplier() || cssStyle.hasTextEmphasis() ||
        (self->vertical_ && cssStyle.hasTextCombine()) || isSmallTag || isBigTag || framesCode) {
      // Flush buffer before style change so preceding text gets current style
      if (self->partWordHasText()) {
        if (!self->flushPartWordGlued()) return;
      }
      self->applyInlineCssToEntry(entry, cssStyle, /*readVerticalAlign=*/true);
      if (spanIndent) {
        // margin-left on an inline span acts as a per-line indent (poem stanza pattern).
        // Applied immediately to the current block because the span closes before the
        // trailing <br>, so the indent must be on the block that receives the text.
        const int16_t marginPx = cssStyle.marginLeft.toPixelsInt16(emSize, self->viewportWidth, self->cssViewport());
        entry.hasMarginLeft = true;
        entry.marginLeftPx = marginPx;
        if (marginPx > 0 && self->currentTextBlock) {
          BlockStyle updatedStyle = self->currentTextBlock->getBlockStyle();
          updatedStyle.textIndent = marginPx;
          updatedStyle.textIndentDefined = true;
          updatedStyle.textIndentYields = true;
          self->currentTextBlock->setBlockStyle(updatedStyle);
        }
      }
      if (!entry.hasFontSize && (isSmallTag || isBigTag)) {
        entry.hasFontSize = true;
        entry.fontSizePct = isSmallTag ? 80 : 120;
      }
      if (framesCode) {
        entry.code = true;
        if (!self->effectiveCode_) self->codeStarts_ = true;  // one inside another goes on in its run
      }
      if (!self->pushOrStop(self->inlineStyleStack, entry, "the inline style stack")) return;
      self->updateEffectiveInlineStyle();
    }
  }

  if (strcmp(name, "q") == 0) self->openQuote();

  // The element's bidi markup goes into its text, after any flush above and once its block, if it opens one, has
  // started (deviation 5). A block the parser does not open (html, body, a list, a table) inserts nothing. Most
  // elements have no unicode-bidi: they pay one comparison, not the tag lists.
  if (cssStyle.unicodeBidi != CssUnicodeBidi::Unset && cssStyle.unicodeBidi != CssUnicodeBidi::Normal) {
    if (opensBlockSpan || matches(name, HEADER_TAGS, NUM_HEADER_TAGS) ||
        (matches(name, BLOCK_TAGS, NUM_BLOCK_TAGS) && strcmp(name, "br") != 0)) {
      self->openBidiEdge(cssStyle, /*inlineElement=*/false);
    } else if (matches(name, INLINE_FORMATTING_TAGS, NUM_INLINE_FORMATTING_TAGS)) {
      self->openBidiEdge(cssStyle, /*inlineElement=*/true);
    }
  }

  // The element's block has started (or the container's, whose first child merges into it): its box opens here.
  if (boxed) {
    self->waitingBox_.reset();  // one around it would have to open first, and what this one holds is not known yet
    self->openBox(box.scope);
  } else if (boxWaits) {
    self->holdBox(box, userAlignmentBlockStyle);
  }

  // Unprocessed tag, just increasing depth and continue forward
  self->depth += 1;
}

void ChapterHtmlSlimParser::characterData(void* userData, const char* s, int len) {
  auto* self = static_cast<ChapterHtmlSlimParser*>(userData);
  if (self->resume_ && self->resumedTags_ == self->resume_->tagCount) self->settleResume();
  const bool source = self->xpathBodyDepth >= 0 && self->nonVisibleTextDepth_ == 0 && !self->carried_;
  uint32_t base = self->visibleTextOffset_;
  if (source) {
    const auto visible = static_cast<uint32_t>(VisibleText::visibleBytes(s, len));
    self->visibleTextOffset_ += visible;
    if (visible > 0) self->carriedTop_ = false;
  }

  // A sequence the last chunk ended inside is completed from this one and read whole, so a letter or a joiner
  // (deviation 8) is never read in halves. Bytes that do not complete it (malformed text) go on as they came.
  if (self->splitTailLen_ > 0) {
    const int have = self->splitTailLen_;
    const int need = utf8CodepointLen(static_cast<uint8_t>(self->splitTail_[0])) - have;
    int take = 0;
    while (take < need && take < len && (static_cast<uint8_t>(s[take]) & 0xC0) == 0x80) ++take;
    if (take == len && take < need) {  // the chunk ends inside it again
      memcpy(self->splitTail_ + have, s, static_cast<size_t>(take));
      self->splitTailLen_ = static_cast<uint8_t>(have + take);
      return;
    }
    char whole[4];
    memcpy(whole, self->splitTail_, static_cast<size_t>(have));
    memcpy(whole + have, s, static_cast<size_t>(take));
    self->splitTailLen_ = 0;
    consumeText(userData, whole, have + take, self->splitTailOffset_, source);
    s += take;
    len -= take;
    if (source) base += static_cast<uint32_t>(take);
  }

  // The chunk's own end: the start of a sequence cut off there (an Arabic letter's 2 bytes, an Indic or Myanmar
  // letter's or a joiner's 3, a 4-byte one) waits for the next chunk.
  const int tail = cutSequenceTail(s, len);
  if (tail > 0) {
    len -= tail;
    memcpy(self->splitTail_, s + len, static_cast<size_t>(tail));
    self->splitTailLen_ = static_cast<uint8_t>(tail);
    self->splitTailOffset_ = source ? base + static_cast<uint32_t>(VisibleText::visibleBytes(s, len)) : base;
  }
  consumeText(userData, s, len, base, source);
}

void ChapterHtmlSlimParser::consumeText(void* userData, const char* s, const int len, const uint32_t baseOffset,
                                        const bool source) {
  auto* self = static_cast<ChapterHtmlSlimParser*>(userData);
  // Running offset of s[i]; advances only for source text, so synthetic words sit at baseOffset.
  uint32_t off = baseOffset;

  if (self->streamFailed) {
    return;
  }

  // Route character data into the active table cell's ParsedText
  if (self->currentTableCell) {
    // Use the existing partWordBuffer + word-level accumulation logic below,
    // but the flush target will be currentTableCell->text (handled in flushPartWordBuffer).
    // Fall through to the normal character accumulation path.
  }

  // Middle of skip
  if (self->skipUntilDepth < self->depth) {
    return;
  }

  // Text ends a run of <br/> inside a background scope; the whitespace between them does not.
  if (self->brRunInBackground_ != 0) {
    for (int i = 0; i < len; ++i) {
      if (!isWhitespace(s[i])) {
        self->brRunInBackground_ = 0;
        break;
      }
    }
  }

  // Ignore character data inside synthetic zero-height spacer <p> tags.
  if (self->skipTextUntilDepth < self->depth) {
    return;
  }

  // Skip SVG text content (path data, coordinates, etc.) — it would be treated as words
  // and exhaust heap on EPUBs with large inline SVG elements.
  if (self->svgDepth > 0) {
    return;
  }

  self->placeMarksAtText(s, len, baseOffset, source);

  // An <rt>'s text is collected whole, its whitespace runs collapsed to one space as it comes (so the byte cap counts
  // the bytes kept); closeRt() decides what it becomes.
  if (self->rtDepth_ >= 0) {
    for (int i = 0; i < len && self->rubyText_.size() < TextBlock::kMaxAnnotationText; ++i) {
      if (isWhitespace(s[i])) {
        if (!self->rubyText_.empty() && self->rubyText_.back() != ' ') self->rubyText_.push_back(' ');
      } else {
        self->rubyText_.push_back(s[i]);
      }
    }
    return;
  }

  // Text shown in the line that is not the book's (a footnote's) stays with what it is shown at.
  if (source && self->looseTextOwnerDepth_ >= 0 && firstShown(s, len) < len && !self->startLooseText()) return;

  // A lambda: Arduino has a function of that name too.
  if (self->pendingTocAnchor_ && !std::all_of(s, s + len, [](const char c) { return isWhitespace(c); })) {
    self->breakAtPendingTocAnchorHere();
  }

  // A quotation begins with its first letter: what comes before that goes in first, then the marks.
  if (self->waitingQuotes_ > 0) {
    const int first = firstShown(s, len);
    if (first < len) {
      const uint32_t at = source ? baseOffset + static_cast<uint32_t>(VisibleText::visibleBytes(s, first)) : baseOffset;
      if (first > 0) consumeText(self, s, first, baseOffset, source);
      self->markQuotes(codepointAt(s + first, len - first), at);
      consumeText(self, s + first, len - first, at, source);
      return;
    }
  }

  if (self->insideFootnoteLink) self->appendLinkText(s, len);

  // A block's ::first-letter drop cap starts at the block's first text, wherever it stands.
  if (self->firstLetterDepth_ >= 0 && !self->pendingDropCap_.active) {
    int first = 0;
    while (first < len && isWhitespace(s[first])) ++first;
    if (first < len) {
      if (self->dropCapPositionAllows()) self->startDropCap(*self->firstLetterStyle_, /*firstLetter=*/true);
      self->firstLetterDepth_ = -1;
    }
  }

  // Route drop-cap span text into the capture buffer instead of the word flow.
  if (self->pendingDropCap_.active) {
    int i = 0;
    bool overflow = false;
    uint32_t byteOff = off;
    for (; i < len; i++) {
      byteOff = off;
      if (source && !VisibleText::isSpace(static_cast<unsigned char>(s[i]))) off++;
      if (isWhitespace(s[i])) continue;
      // Same reason as in the word flow below: a formatting control must not become the
      // drop cap. A watermarked chapter can open with a run of them.
      if (const int ignorableLen = defaultIgnorableLen(s, i, len); ignorableLen > 0) {
        if (source) off += ignorableLen - 1;
        i += ignorableLen - 1;
        continue;
      }
      // A drop cap draws codepoints one by one, which would split an Indic cluster: the capture is abandoned
      // at the first such codepoint and its text goes back to the word flow, to be shaped whole.
      // Ported from crosspoint-reader PR #3787 ("feat: add Indic language support without HarfBuzz", SSafayet /
      // @SSafayet), commit f0757278.
      // An Arabic letter would be drawn isolated, and a Myanmar one unshaped, so they take the same road.
      if ((i + 1 < len &&
           (indic::startsIndic(reinterpret_cast<const unsigned char*>(s + i)) ||
            arabic::isRunMember(codepointAt(s + i, len - i)) || myanmar::isRunMember(codepointAt(s + i, len - i)))) ||
          self->pendingDropCap_.textLen >= static_cast<int>(sizeof(self->pendingDropCap_.text)) - 1) {
        overflow = true;
        break;
      }
      if (self->pendingDropCap_.textLen == 0) self->pendingDropCap_.visibleOffset = byteOff;
      self->pendingDropCap_.text[self->pendingDropCap_.textLen++] = s[i];
      // A ::first-letter cap is the first letter, with the punctuation before it and the marks on it: it ends with
      // that letter's (or last mark's) last byte -- a chunk never ends inside a character -- and the rest of the chunk
      // is the paragraph's.
      if (self->pendingDropCap_.firstLetter && (i + 1 == len || (static_cast<uint8_t>(s[i + 1]) & 0xC0) != 0x80) &&
          !(i + 1 < len && utf8IsCombiningMark(codepointAt(s + i + 1, len - i - 1)))) {
        const char* const text = self->pendingDropCap_.text;
        const int textLen = self->pendingDropCap_.textLen;
        int lead = textLen - 1;
        while (lead > 0 && (static_cast<uint8_t>(text[lead]) & 0xC0) == 0x80) --lead;
        if (!leadsFirstLetter(codepointAt(text + lead, textLen - lead))) {
          self->finalizePendingDropCap();
          consumeText(userData, s + i + 1, len - i - 1, off, source);
          return;
        }
      }
    }
    if (!overflow) return;
    // Too much text for a drop cap — abandon capture and reroute everything captured
    // so far (plus the rest of this chunk) through the normal inline word flow.
    self->pendingDropCap_.active = false;
    const int captured = self->pendingDropCap_.textLen;
    self->pendingDropCap_.textLen = 0;
    consumeText(userData, self->pendingDropCap_.text, captured, self->pendingDropCap_.visibleOffset, source);
    consumeText(userData, s + i, len - i, byteOff, source);
    return;
  }

  for (int i = 0; i < len; i++) {
    const uint32_t byteOff = off;
    if (source && !VisibleText::isSpace(static_cast<unsigned char>(s[i]))) off++;
    const unsigned char c = static_cast<unsigned char>(s[i]);

    // Fast path for plain ASCII word characters (> 0x20 and < 0x80).
    // This covers the vast majority of characters in Latin-script text.
    // All multi-byte UTF-8 sequences start with a byte >= 0x80, so this
    // path is safe to take without any further multi-byte checks.
    if (c > 0x20 && c < 0x80) {
      if (self->heldJoiner_ != 0 && !self->releaseHeldJoiner(byteOff, 1)) return;
      self->droppingJoinerRun_ = false;
      self->joinerLookBehind_ = c;
      if (self->partWordBufferIndex >= MAX_WORD_SIZE) {
        // Buffer is full — flush before appending. Pure ASCII means no
        // partial multi-byte sequence can be at the boundary. The next chunk continues the same
        // word: glued, no space (crosspoint-reader PR #2652, Phạm Bình An).
        if (!self->flushPartWordBuffer()) return;
        self->nextWordContinues = true;
      }
      // Inside a CJK run, a run of ASCII characters is one more token (kCjkRunCodepoints).
      if (self->partWordLastWasCjk_) {
        ++self->partWordCjkCodepoints_;
        self->partWordLastWasCjk_ = false;
      }
      if (const uint32_t mapped = self->transformed(c); mapped != c) {
        if (!self->appendPartWordCodepoint(mapped, byteOff)) return;
      } else {
        self->appendPartWordText(s[i], byteOff);
      }
      continue;
    }

    if (isWhitespace(s[i])) {
      self->endJoinerContext();  // a chillu's joiner goes last in the word before the space
      // A line feed the text keeps (CSS white-space pre, pre-wrap, pre-line, break-spaces; <pre>) breaks the line. In a
      // table's cell a blank one gives no line, as a run of <br> there gives none.
      if (s[i] == '\n' && CssWhiteSpaces::keepsLineFeeds(self->whiteSpace_) && !self->betweenTableParts()) {
        if (self->partWordBufferIndex > 0) {
          if (!self->flushPartWordBuffer()) return;
        }
        if (self->currentTableCell) {
          self->breakCellLine(TokenBoundary::LineStart::Line);
          continue;
        }
        // Blank line: the current block is empty, but we still need to emit a visible
        // empty line.  Add a single space so the block is non-empty and makePages()
        // will produce a line of the correct height instead of reusing the empty block.
        if (self->currentTextBlock->isEmpty()) {
          self->currentTextBlock->addWord(" ", EpdFontFamily::REGULAR, false, false, ParsedText::DEFAULT_WORD_SIZE_PCT,
                                          off);
        }
        // A float the new block takes stands before the next byte of this chunk.
        const PinnedPlacement atNextByte(*self, off);
        self->blockEndsAtLineFeed_ = true;
        self->startNewTextBlockWithinElements(self->lineFeedBlockStyle());
        self->blockEndsAtLineFeed_ = false;
        self->nextWordContinues = false;
        if (self->streamFailed) return;  // and with the build its text block may be gone
        continue;
      }
      // Spaces and tabs the text keeps (pre, pre-wrap, break-spaces): the run up to the next other character is one
      // token. A run a chunk boundary cuts is two, glued.
      if (s[i] != '\n' && CssWhiteSpaces::keepsSpaces(self->whiteSpace_) && !self->betweenTableParts()) {
        int end = i + 1;
        while (end < len && (s[end] == ' ' || s[end] == '\t' || s[end] == '\r')) ++end;
        if (!self->addKeptSpaces(s + i, end - i, byteOff)) return;
        i = end - 1;
        continue;
      }
      // Currently looking at whitespace, if there's anything in the partWordBuffer, flush it
      if (self->partWordBufferIndex > 0) {
        if (!self->flushPartWordBuffer()) return;
      }
      // Whitespace is a real word boundary — reset continuation state. A closer after it no longer ends the last word.
      self->nextWordContinues = false;
      self->flushedWordTarget_ = nullptr;
      // A line break right after unspaced CJK text or a quote may vanish: the next character decides.
      if (s[i] == '\n' && (utf8IsUnspacedCjk(self->lastTextCodepoint_) || isQuotationMark(self->lastTextCodepoint_))) {
        self->cjkSegmentBreakPending_ = true;
      }
      // Skip the whitespace char
      continue;
    }

    // A mark, embedding or override stays in the word for the line pass (BidiLine), which draws it as nothing; a
    // paragraph that needs no bidi drops it at layout (ParsedText). It counts nowhere (BidiLine::isUncountedControl):
    // no word's visible offset starts at it, no CJK run counts it (kCjkRunCodepoints), and controls with no text after
    // them are held for the next word (partWordControlsOnly_). A literal isolate takes the text path below.
    if (const int controlLen = uncountedControlLen(s, i, len); controlLen > 0) {
      if (!self->keepBidiControl(s + i, controlLen)) return;
      i += controlLen - 1;
      if (source) off += controlLen - 1;
      continue;
    }

    // A ZWJ or ZWNJ after a shaped-script letter waits for the next code point (releaseHeldJoiner, settleHeldJoiner),
    // which says whether it is alone: a second one drops both and the rest of the run. Its bytes are source text, so
    // the offsets of what follows count them; no token's offset starts at it. After anything else it goes with the
    // default-ignorables below.
    if (const uint32_t joiner = joinerAt(s, i, len); joiner != 0) {
      if (self->droppingJoinerRun_) {
        // the run goes on
      } else if (self->heldJoiner_ != 0) {
        self->heldJoiner_ = 0;
        self->droppingJoinerRun_ = true;
      } else if (keepsJoinerAfter(self->joinerLookBehind_)) {
        self->heldJoiner_ = joiner;
      }
      i += 2;
      if (source) off += 2;
      continue;
    }

    // Drop Default_Ignorable formatting controls before they can become text.
    //
    // Unlike the no-break spaces below these produce NO token at all: they are not word
    // boundaries (so the surrounding text stays one word — "wor<ZWJ>d" is "word"), they carry no
    // width, and they must not reach the renderer. See utf8IsDefaultIgnorable for why this is
    // load-bearing rather than cosmetic on watermarked books.
    //
    // NOTE: this also drops U+200B ZERO WIDTH SPACE, which in correct typography is a break
    // OPPORTUNITY. That is not a regression — isWhitespace() above is ASCII-only, so U+200B has
    // never been a break opportunity in this parser. Making it one is a separate improvement.
    if (const int ignorableLen = defaultIgnorableLen(s, i, len); ignorableLen > 0) {
      i += ignorableLen - 1;  // loop's ++i consumes the last byte
      if (source) off += ignorableLen - 1;
      continue;
    }

    // Detect U+00A0 (non-breaking space, UTF-8: 0xC2 0xA0) or
    //        U+202F (narrow no-break space, UTF-8: 0xE2 0x80 0xAF).
    //
    // Both are rendered as a visible space but must never allow a line break around them.
    // We split the no-break space into its own word token and link the surrounding words
    // with continuation flags so the layout engine treats them as an indivisible group.
    //
    // Example: "200&#xA0;Quadratkilometer" or "200&#x202F;Quadratkilometer"
    //   Input bytes:  "200\xC2\xA0Quadratkilometer"  (or 0xE2 0x80 0xAF for U+202F)
    //   Tokens produced:
    //     [0] "200"               continues=false
    //     [1] " "                 continues=true   (attaches to "200", no gap)
    //     [2] "Quadratkilometer"  continues=true   (attaches to " ", no gap)
    //
    //   The continuation flags prevent the line-breaker from inserting a line break
    //   between "200" and "Quadratkilometer". However, "Quadratkilometer" is now a
    //   standalone word for hyphenation purposes, so Liang patterns can produce
    //   "200 Quadrat-" / "kilometer" instead of the unusable "200" / "Quadratkilometer".
    if (static_cast<uint8_t>(s[i]) == 0xC2 && i + 1 < len && static_cast<uint8_t>(s[i + 1]) == 0xA0) {
      self->endJoinerContext();
      self->joinerLookBehind_ = 0x00A0;
      if (!self->addNoBreakSpace(byteOff)) return;
      i++;  // Skip the second byte (0xA0)
      if (source) off++;
      continue;
    }

    // U+202F (narrow no-break space) — identical logic to U+00A0 above.
    if (static_cast<uint8_t>(s[i]) == 0xE2 && i + 2 < len && static_cast<uint8_t>(s[i + 1]) == 0x80 &&
        static_cast<uint8_t>(s[i + 2]) == 0xAF) {
      self->endJoinerContext();
      self->joinerLookBehind_ = 0x202F;
      if (!self->addNoBreakSpace(byteOff)) return;
      i += 2;  // Skip the remaining two bytes (0x80 0xAF)
      if (source) off += 2;
      continue;
    }

    // Skip Zero Width No-Break Space / BOM (U+FEFF) = 0xEF 0xBB 0xBF
    const char FEFF_BYTE_1 = static_cast<char>(0xEF);
    const char FEFF_BYTE_2 = static_cast<char>(0xBB);
    const char FEFF_BYTE_3 = static_cast<char>(0xBF);

    if (s[i] == FEFF_BYTE_1) {
      // Check if the next two bytes complete the 3-byte sequence
      if ((i + 2 < len) && (s[i + 1] == FEFF_BYTE_2) && (s[i + 2] == FEFF_BYTE_3)) {
        // Sequence 0xEF 0xBB 0xBF found!
        i += 2;  // Skip the next two bytes
        if (source) off += 2;
        continue;  // Move to the next iteration
      }
    }

    // A codepoint starts here: count it toward the CJK run (kCjkRunCodepoints). A lead byte with its sequence missing
    // (cp 0, malformed text) is not counted.
    if (c >= 0xC0) {
      const uint32_t cp = codepointAt(s + i, len - i);
      if (self->heldJoiner_ != 0 && !self->releaseHeldJoiner(byteOff, c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2)) return;
      self->droppingJoinerRun_ = false;
      if (cp != 0) self->joinerLookBehind_ = cp;
      if (utf8IsCjkBreakable(cp)) {
        if (self->partWordCjkCodepoints_ >= kCjkRunCodepoints) {
          if (!self->flushPartWordBuffer()) return;
          self->nextWordContinues = true;  // the run goes on: glued, and ParsedText makes it a CJK gap
        }
        ++self->partWordCjkCodepoints_;
        self->partWordLastWasCjk_ = true;
      } else if (cp != 0 && self->partWordLastWasCjk_) {
        ++self->partWordCjkCodepoints_;  // a run of non-CJK characters is one more token
        self->partWordLastWasCjk_ = false;
      }
      if (const uint32_t mapped = cp != 0 ? self->transformed(cp) : 0; mapped != cp) {
        if (!self->appendPartWordCodepoint(mapped, byteOff)) return;
        const int rest = utf8CodepointLen(c) - 1;
        i += rest;
        if (source) off += rest;
        continue;
      }
    }

    // If we're about to run out of space, then cut the word off and start a new one.
    // We must avoid splitting multi-byte UTF-8 sequences across word boundaries,
    // otherwise the trailing bytes become orphaned continuation bytes that the
    // decoder can't interpret. The next chunk continues the same word: glued, no space
    // (crosspoint-reader PR #2652, Phạm Bình An).
    if (self->partWordBufferIndex >= MAX_WORD_SIZE) {
      int safeLen = utf8SafeTruncateBuffer(self->partWordBuffer, self->partWordBufferIndex);

      if (safeLen < self->partWordBufferIndex && safeLen > 0) {
        // Incomplete UTF-8 sequence at the end — save it before flushing
        int overflow = self->partWordBufferIndex - safeLen;
        char saved[4];
        for (int j = 0; j < overflow; j++) {
          saved[j] = self->partWordBuffer[safeLen + j];
        }
        self->partWordBufferIndex = safeLen;
        if (!self->flushPartWordBuffer()) return;
        self->nextWordContinues = true;
        for (int j = 0; j < overflow; j++) {
          self->partWordBuffer[j] = saved[j];
        }
        self->partWordBufferIndex = overflow;
        self->partWordTextBegin_ = 0;
        self->partWordTextEnd_ = overflow;
        // The saved bytes were counted at their own positions; synthetic text never advanced.
        self->partWordVisibleOffset_ = source ? byteOff - static_cast<uint32_t>(overflow) : byteOff;
      } else {
        if (!self->flushPartWordBuffer()) return;
        self->nextWordContinues = true;
      }
    }

    self->appendPartWordText(s[i], byteOff);
  }
}

void ChapterHtmlSlimParser::defaultHandlerExpand(void* userData, const char* s, const int len) {
  // Check if this looks like an entity reference (&...;)
  if (len >= 3 && s[0] == '&' && s[len - 1] == ';') {
    const char* utf8Value = lookupHtmlEntity(s, static_cast<size_t>(len));
    if (utf8Value != nullptr) {
      // Known entity: expand to its UTF-8 value
      characterData(userData, utf8Value, strlen(utf8Value));
      return;
    }
    // Unknown entity: preserve original &...; sequence
    characterData(userData, s, len);
    return;
  }
  // Not an entity we recognize - skip it
}

void ChapterHtmlSlimParser::endElement(void* userData, const char* name) {
  auto* self = static_cast<ChapterHtmlSlimParser*>(userData);
  self->deliverSplitTail();
  const bool endsLine = self->closeEndsLine(name);
  const int closing = self->depth - 1;
  const bool besideText = self->inlineBlockDepth_ == closing ||
                          (self->floatDepth_ > 0 && self->floatOpenDepths_[self->floatDepth_ - 1] == closing);
  endElementBody(self, name);
  if (self->inlineBlockDepth_ >= self->depth) self->inlineBlockDepth_ = INT_MAX;
  const FlowEntry openFlow = self->openFlow();
  self->whiteSpace_ = openFlow.whiteSpace;
  self->textTransform_ = openFlow.textTransform;
  // A background picture goes in once its element has closed: after the element's own text and,
  // for a table, after the grid </table> has just emitted. Out here because the body returns from
  // a dozen places.
  while (!self->streamFailed && !self->backgroundImageScopes_.empty() &&
         self->backgroundImageScopes_.back().depth >= self->depth) {
    const std::string path = std::move(self->backgroundImageScopes_.back().path);
    const int elementDepth = self->backgroundImageScopes_.back().depth;
    self->backgroundImageScopes_.pop_back();
    self->brRunInBackground_ = 0;
    self->placeBackgroundImage(path, elementDepth);
  }
  // After all the close lays out (a box's last paragraph at closeBox, a caption, the background picture's block
  // above), so that a layout that hyphenates cannot move the count past the line's end.
  if (endsLine) {
    self->markLineStart();
    self->looseTextOwnerDepth_ = besideText ? -1 : self->depth - 1;
  }
}

void ChapterHtmlSlimParser::endElementBody(ChapterHtmlSlimParser* self, const char* name) {
  if (VisibleText::isNonVisibleTag(name) && self->nonVisibleTextDepth_ > 0) self->nonVisibleTextDepth_--;
  if (self->streamFailed) {
    return;
  }

  const bool headerOrBlockTag = isHeaderOrBlock(name);
  const bool tableStructuralTag = isTableStructuralTag(name);
  const bool closesBlockSpan = self->blockSpan_.depth == self->depth - 1;
  // Of a subtree the page leaves out (startElement): its table tags opened nothing, so they close nothing of the table
  // around it.
  const bool leftOut = self->skipUntilDepth < self->depth;

  // A block's or a cell's end ends its word, and a joiner held at it (a chillu's) goes in last: ahead of the closers
  // below, which stay at the word's end.
  if (headerOrBlockTag || closesBlockSpan || tableStructuralTag || self->depth == 1) self->endJoinerContext();

  self->closeQuotes(self->depth - 1);

  // The element's bidi closers end its text, in the word they follow, before any flush below takes that word.
  self->closeBidiEdges(self->depth - 1);

  if (self->rtDepth_ >= 0 && self->rtDepth_ == self->depth - 1 && strcmp(name, "rt") == 0) {
    self->closeRt();  // then the generic close below: it ends the element's scopes like any inline element's
  }
  if (self->rtcDepth_ >= 0 && self->rtcDepth_ == self->depth - 1 && strcmp(name, "rtc") == 0) {
    self->rtcDepth_ = -1;
  }
  if (self->rubyDepth_ >= 0 && self->rubyDepth_ == self->depth - 1 && strcmp(name, "ruby") == 0) {
    if (self->partWordBufferIndex > 0 && !self->flushPartWordBuffer()) return;
    self->rubyDepth_ = -1;
    self->rubyGroupStart_ = kNoRubyGroup;
    self->rubyHasGroup_ = false;
    const ParsedText* target = self->wordTarget();
    if (target && !target->isEmpty()) self->nextWordContinues = true;
  }

  // Check if any style state will change after we decrement depth
  // If so, we MUST flush the partWordBuffer with the CURRENT style first
  // Note: depth hasn't been decremented yet, so we check against (depth - 1)
  const bool willPopStyleStack =
      !self->inlineStyleStack.empty() && self->inlineStyleStack.back().depth == self->depth - 1;
  const bool willClearItalic = self->italicUntilDepth == self->depth - 1;
  const bool willClearUnderline = self->underlineUntilDepth == self->depth - 1;
  const bool willClearStrikethrough = self->strikethroughUntilDepth == self->depth - 1;

  const bool styleWillChange = willPopStyleStack || willClearItalic || willClearUnderline || willClearStrikethrough;

  if (!leftOut && self->currentTable && self->currentTable->depth > 1 && strcmp(name, "table") == 0) {
    // The inner table's last word goes out with it. What the cell it sat in holds after it is
    // that cell's rest: a streamed cell of its own, in the enclosing cell's direction, laid out at
    // the enclosing </td> before anything that follows (an outer cell's tail once waited in the
    // page's block and went out after the next cell's picture).
    if (self->partWordBufferIndex > 0 && !self->flushPartWordBuffer()) return;
    if (self->currentTableCell) {
      self->streamClosedCell(self->currentTable->pendingRow);
      self->currentTableCell = nullptr;
    }
    const bool inCell = self->currentTable->nestedInCell();
    self->currentTable->depth -= 1;
    self->depth -= 1;
    if (inCell) {
      self->openStreamedCell(self->directionAround(self->depth), false);
      self->dropHeldBidiControls();
      self->reopenBidiEdges();
    }
    LOG_DBG("EHP", "nested table end, depth now %d", self->currentTable->depth);
    return;
  }

  // Flush buffer with current style BEFORE any style changes
  if (self->partWordHasText()) {
    // Flush if style will change OR if we're closing a block/structural element
    const bool isInlineTag = !headerOrBlockTag && !closesBlockSpan && !tableStructuralTag &&
                             !matches(name, IMAGE_TAGS, NUM_IMAGE_TAGS) && self->depth != 1;
    const bool shouldFlush = styleWillChange || headerOrBlockTag || closesBlockSpan ||
                             matches(name, BOLD_TAGS, NUM_BOLD_TAGS) || matches(name, ITALIC_TAGS, NUM_ITALIC_TAGS) ||
                             matches(name, UNDERLINE_TAGS, NUM_UNDERLINE_TAGS) ||
                             matches(name, STRIKETHROUGH_TAGS, NUM_STRIKETHROUGH_TAGS) || tableStructuralTag ||
                             matches(name, IMAGE_TAGS, NUM_IMAGE_TAGS) || self->depth == 1;

    if (shouldFlush) {
      if (!self->flushPartWordBuffer()) return;
      // If closing an inline element, the next word fragment continues the same visual word.
      if (isInlineTag) self->nextWordContinues = true;
    }
  }
  // Controls held for a word end with their block, a table cell's included. Not at a </br>: the <br> holds no text, and
  // what is held now opens the block it started (startNewTextBlockWithinElements).
  const bool closesBr = strcmp(name, "br") == 0;
  if ((headerOrBlockTag && !closesBr) || closesBlockSpan || tableStructuralTag) self->dropHeldBidiControls();
  // An element that is not inline formatting is a word boundary (INLINE_FORMATTING_TAGS). After the
  // flush above, which records the last character of the element's own text.
  if (!matches(name, INLINE_FORMATTING_TAGS, NUM_INLINE_FORMATTING_TAGS)) self->endCjkSegment();

  // An item that closes without text (<li></li>, or one holding only hidden content) still shows
  // its marker, and a marker never outlives its item into the text after the list.
  if (strcmp(name, "li") == 0 || strcmp(name, "ul") == 0 || strcmp(name, "ol") == 0) {
    self->emitPendingListMarker();
  }
  // A cell's paragraph ends where a block ends too, as at a block's start (startElement): loose text after the block
  // starts one of its own. Not inside a hidden subtree, which makes no box.
  if (endsCellParagraph(name) && self->skipUntilDepth > self->depth - 1 && !self->endCellParagraph()) return;

  self->depth -= 1;

  // Decrement float depth when the floated element's scope closes.
  while (self->floatDepth_ > 0 && self->floatOpenDepths_[self->floatDepth_ - 1] >= self->depth) {
    self->floatDepth_--;
  }

  // Closing the drop-cap span — place the captured letter and its float zone. A ::first-letter capture ends with its
  // block at the latest (a block of punctuation alone).
  if (self->pendingDropCap_.active && self->pendingDropCap_.depth == self->depth) {
    self->finalizePendingDropCap();
  }
  // A block that closes before any text of its own has no first letter to give a cap.
  if (self->firstLetterDepth_ >= self->depth) self->firstLetterDepth_ = -1;

  if (strcmp(name, "svg") == 0 && self->svgDepth > 0) {
    self->svgDepth -= 1;
  }

  // Pop list entries whose ul/ol is now out of scope
  while (!self->listStack.empty() && self->listStack.back().depth >= self->depth) {
    self->listStack.pop_back();
  }

  // The element that set up the current block has closed. If nothing reached that block (an empty
  // heading, a trailing <br>, a paragraph that held a picture alone), it will merge into the next sibling, which must
  // not inherit the size, nor the first-line indent.
  if (self->depth == self->currentBlockOwnerDepth_) {
    self->currentBlockOwnerDepth_ = -1;
    self->clearSpentBlockHeadingStyle();
    self->clearSpentFirstLineIndent();
  }
  if (self->depth == self->headingDepth_) self->headingDepth_ = INT_MAX;
  if (self->depth == self->preDepth_) self->preDepth_ = INT_MAX;

  if (self->waitingBox_ && self->waitingBox_->plan.scope.depth >= self->depth) {
    if (self->partWordHasText() && !self->flushPartWordBuffer()) return;  // its only word: the box opens
    self->waitingBox_.reset();
  }
  // A box closes before its element's held margin-bottom is applied: that margin is below the frame.
  while (!self->boxScopes_.empty() && self->boxScopes_.back().depth >= self->depth) self->closeBox();

  // Apply held bottom spacing whose block-level element is now out of scope
  while (!self->heldBottomSpacing_.empty() && self->heldBottomSpacing_.back().depth >= self->depth) {
    self->applyHeldBottomSpacing(self->heldBottomSpacing_.back());
    self->heldBottomSpacing_.pop_back();
  }

  // An element that breaks after itself has closed: what follows starts the next page.
  while (self->breakAfterCount_ > 0 && self->breakAfterDepths_[self->breakAfterCount_ - 1] >= self->depth) {
    self->breakAfterCount_--;
    self->pageBreakPending_ = true;
  }

  // Pop explicit-width container entries whose block is now out of scope
  while (!self->containerWidthStack_.empty() && self->containerWidthStack_.back().depth >= self->depth) {
    self->containerWidthStack_.pop_back();
  }

  // Pop horizontal insets whose block-level element is now out of scope
  while (!self->blockInsetStack_.empty() && self->blockInsetStack_.back().depth >= self->depth) {
    self->blockInsetStack_.pop_back();
  }

  // After its bottom spacing has landed on its block, so the next block starts clean.
  if (closesBlockSpan) self->endBlockSpan();

  // Closing a footnote link — create entry from collected text and href
  if (self->insideFootnoteLink && self->depth == self->footnoteLinkDepth) {
    self->trimLinkText();
    // A link around an image alone has no text: it is kept all the same, for its image to be tapped and listed.
    if ((self->currentFootnote.number[0] != '\0' || self->currentFootnoteHoldsImage_) &&
        self->currentFootnote.href[0] != '\0') {
      FootnoteEntry entry = self->currentFootnote;
      const int wordIndex = self->tokenOfLink();
      // The block's links wait here for the line that ends them, and a table of contents is one block of dozens:
      // Pride and Prejudice's holds 63, an 8.4 KB list once it doubles. A link is worth less than the chapter, so
      // without a heap block to grow the list it is dropped rather than the build aborted (X3, 2026-11-13: abort()
      // in this push_back, building that chapter with 21 KB as the largest block).
      if (heapReserveFor(self->pendingFootnotes, 1)) {
        self->pendingFootnotes.push_back({wordIndex, entry});
        if (self->currentTableCell) {
          ++self->currentTableCell->links;
          // Held with its row, and counted with it: a row of too many goes out as paragraphs, which place them as they
          // come.
          self->currentTable->pendingRowBytes += sizeof(self->pendingFootnotes[0]);
        } else if (self->currentFootnoteHoldsImage_ && !self->pendingInlineImage_.active && !self->currentTable &&
                   self->currentTextBlock && self->currentTextBlock->isEmpty()) {
          // A picture that is no line's stands on its page already, and no line comes for its link: the link goes there
          // now. The next block may start behind a page break or not fit below, and the link would go over with it,
          // away from the picture that is tapped for it. A floated picture and one in a table's cell are still to be
          // placed.
          self->placeLeftoverFootnotes();
        }
      } else {
        self->noteCapOverflow(kCapFootnotesPerPage, "footnote links: no heap block to grow the list");
      }
    }
    if (self->inlineFootnotePreviews && self->currentFootnote.href[0] != '\0') {
      // Membership in the preview store is the gate: only targets of footnote-shaped links
      // are ever resolved into it, so any resolving href — same-file or
      // cross-file ("../Text/notes.xhtml#n3", Calibre filepos anchors) — is a real note.
      std::string preview;
      if (self->inlineFootnotePreviews->find(self->currentFootnote.href, preview)) {
        self->pendingInlineFootnotePreview = self->abbreviateInlineFootnote(preview.c_str());
        if (!self->pendingInlineFootnotePreview.empty()) {
          LOG_DBG("EHP", "Expanded inline footnote: href=%s previewBytes=%u", self->currentFootnote.href,
                  static_cast<uint32_t>(self->pendingInlineFootnotePreview.size()));
        }
      }
    }
    self->insideFootnoteLink = false;
  }

  // Leaving skip
  if (self->skipUntilDepth == self->depth) {
    self->skipUntilDepth = INT_MAX;
  }

  // Leaving a text-skip scope (zero-height spacer paragraph, or a transparent-text element)
  if (self->skipTextUntilDepth == self->depth) {
    self->skipTextUntilDepth = INT_MAX;
  }

  if (!leftOut && self->currentTable && self->currentTable->depth == 1 &&
      (strcmp(name, "td") == 0 || strcmp(name, "th") == 0)) {
    if (!self->closeTableCell()) return;
    if (self->currentTable->degraded || self->currentTable->rowDegraded) {
      self->popStyleEntry();
      return;
    }
  }

  // A nested table's cell is complete: laid out and freed now, as a degraded outer cell is.
  if (!leftOut && self->currentTable && self->currentTable->depth > 1 &&
      (strcmp(name, "td") == 0 || strcmp(name, "th") == 0 || strcmp(name, "caption") == 0)) {
    if (self->partWordBufferIndex > 0 && !self->flushPartWordBuffer()) return;
    if (self->currentTableCell) self->streamClosedCell(self->currentTable->pendingRow);
    self->currentTableCell = nullptr;
    self->nextWordContinues = false;
  }

  // A caption has to reach the page BEFORE the grid does. The table fragment is only emitted at
  // </table>, so a caption still pending in currentTextBlock is flushed after it and renders
  // BELOW its own table -- which is what happened until a caption long enough to trip the
  // 96-word block split (and only that) accidentally came out in the right order.
  if (!leftOut && self->currentTable && self->currentTable->depth == 1 && strcmp(name, "caption") == 0) {
    if (self->currentTextBlock && !self->currentTextBlock->isEmpty()) {
      self->makePages();
    }
    self->clearSpentBlockHeadingStyle();  // see the <table> open handler
    self->nextWordContinues = false;
  }

  if (!leftOut && self->currentTable && self->currentTable->depth == 1 && strcmp(name, "tr") == 0) {
    // The row is complete: lay it out, pack it, and free its cells. This is the whole point of the
    // streaming model -- residency is one row, not one table.
    self->commitPendingRow();
    self->nextWordContinues = false;
  }

  if (!leftOut && self->currentTable && self->currentTable->depth == 1 && strcmp(name, "table") == 0) {
    if (self->partWordBufferIndex > 0) {
      if (!self->flushPartWordBuffer()) return;
    }
    self->endTable();
    self->nextWordContinues = false;
    // The block a caption drained holds the table's direction: what follows the table takes the one around it.
    self->clearSpentBlockStyle(self->depth);
  }

  // Leaving italic tag
  if (self->italicUntilDepth == self->depth) {
    self->italicUntilDepth = INT_MAX;
  }

  // Leaving underline tag
  if (self->underlineUntilDepth == self->depth) {
    self->underlineUntilDepth = INT_MAX;
  }

  // Leaving strikethrough tag
  if (self->strikethroughUntilDepth == self->depth) {
    self->strikethroughUntilDepth = INT_MAX;
  }

  // Pop from inline style stack if we pushed an entry at this depth
  // This handles all inline elements: b, i, u, span, etc.
  self->popStyleEntry();

  if (!self->pendingInlineFootnotePreview.empty()) {
    std::string preview = " (";
    preview += self->pendingInlineFootnotePreview;
    preview += ")";
    self->pendingInlineFootnotePreview.clear();

    const bool surroundingItalic = self->effectiveItalic;
    self->effectiveItalic = true;
    consumeText(self, preview.c_str(), static_cast<int>(preview.size()), self->visibleTextOffset_, /*source=*/false);
    if (self->partWordBufferIndex > 0 && !self->flushPartWordBuffer()) {
      self->effectiveItalic = surroundingItalic;
      return;
    }
    self->effectiveItalic = surroundingItalic;
  }

  // A block's emphasis went with its style-stack entry, popped above.
  if (headerOrBlockTag) {
    if (self->currentBlockSizeFromRoot_) {
      self->currentBlockSizeFromRoot_ = false;
      self->updateEffectiveInlineStyle();
    }
    // Reset alignment on empty text blocks to prevent stale alignment from bleeding
    // into the next sibling element. This fixes issue #1026 where an empty <h1> (default
    // Center) followed by an image-only <p> causes Center to persist through the chain
    // of empty block reuse into subsequent text paragraphs.
    // Margins/padding are preserved so parent element spacing still accumulates correctly.
    if (self->currentTextBlock && self->currentTextBlock->isEmpty()) {
      auto style = self->currentTextBlock->getBlockStyle();
      // Keep alignment only when closing the <br> separator itself so subsequent text
      // within the same block container stays aligned. Reset alignment when closing
      // other block tags (e.g. div/p) to avoid leaking centered/right alignment globally.
      const bool preserveForBrClose = style.fromBrElement && strcmp(name, "br") == 0;
      if (!preserveForBrClose) {
        self->takeTextAlignAround(style, self->depth);
        // The direction too: the closed element's is not the next paragraph's (a caption's, or that of a <div dir>
        // whose last child was a rule). It takes the one around the element, as clearSpentBlockStyle gives.
        style.direction = self->directionAround(self->depth);
        // And the indents. Nor does text after it go on in a paragraph that ended with it.
        self->takeInsetsAround(style, self->depth);
        style.fromLineFeed = false;
        self->currentTextBlock->setBlockStyle(style);
      }
    }
  } else if (self->currentTextBlock && self->currentTextBlock->isEmpty() && !self->currentTableCell &&
             matches(name, INSET_CONTAINER_TAGS, NUM_INSET_CONTAINER_TAGS)) {
    self->currentTextBlock->getBlockStyle().direction = self->directionAround(self->depth);  // as above
  }
}

int ChapterHtmlSlimParser::tokenOfLink() const {
  // In the parser's tokens, as each line counts them: a token layout merged counts as its parts.
  if (!currentTableCell) {
    return wordsExtractedInBlock + (currentTextBlock ? static_cast<int>(currentTextBlock->sourceTokenCount()) : 0);
  }
  const ParsedText* const text = currentTableCell->text.get();
  if (!text || currentFootnote.number[0] == '\0') return kLinkOfPicture;
  // A cell's first part starts a block of its own (layOutCellText), and with it the count.
  return (text->isContinuation() ? wordsExtractedInBlock : 0) + static_cast<int>(text->sourceTokenCount());
}

int ChapterHtmlSlimParser::lineTokensSoFar() const {
  return wordsExtractedInBlock + (currentTextBlock ? static_cast<int>(currentTextBlock->sourceTokenCount()) : 0) +
         (partWordHasText() ? 1 : 0);
}

// A block-level element's close ends the line its text was on: a <br> after it stands on an empty line, though loose
// text may still land in the same block. So does a table's, whose streamed cells were laid out as paragraphs of the
// block around it. Read before the close's body runs, which ends the scopes this reads. Not inside a hidden subtree,
// whose elements make no box (the hidden element's own close included), nor inside a nested table, whose <br> never
// adds a line.
bool ChapterHtmlSlimParser::closeEndsLine(const char* name) const {
  const int elementDepth = depth - 1;
  if (skipUntilDepth <= elementDepth) return false;
  if (currentTable && currentTable->depth > 1) return false;
  return (isHeaderOrBlock(name) && strcmp(name, "br") != 0) || blockSpan_.depth == elementDepth ||
         matches(name, INSET_CONTAINER_TAGS, NUM_INSET_CONTAINER_TAGS) || strcmp(name, "table") == 0;
}

void ChapterHtmlSlimParser::markLineStart() {
  lineStartTokens_ = lineTokensSoFar();
  pictureOnLine_ = false;
}

ChapterHtmlSlimParser::~ChapterHtmlSlimParser() {
  // An aborted build can leave a page open, and a table's rows packed. Their lines go first (members would go only
  // after this body), then the block is rewound, while the arena is still the section's: BuildState tears the parser
  // down before it releases the feed-chunk block below.
  dropLaidOutLines();
  releasePageBlock();
}

void ChapterHtmlSlimParser::dropLaidOutLines() {
  // Both borrow elements of currentPage.
  deferredPageImage_ = nullptr;
  deferredDropCapLine_ = nullptr;
  currentTableCell = nullptr;  // a cell of currentTable's row
  currentTable.reset();
  currentPage.reset();
}

bool ChapterHtmlSlimParser::textBeforeInBlock() const {
  if (partWordHasText()) return true;
  if (currentTableCell) {
    return currentTableCell->text && (!currentTableCell->text->isEmpty() || currentTableCell->text->isContinuation());
  }
  // None in a block without a token yet, whatever the count of the block laid out last says: a grid table, an <hr>, a
  // box's close and a background picture lay out without starting a block (#846).
  return !currentTable && currentTextBlock && currentTextBlock->sourceTokenCount() > 0 && lineTokensSoFar() > 0;
}

void ChapterHtmlSlimParser::takeId(const char* name, const std::string& id, const bool atTocAnchor) {
  if (census_) return;
  const bool img = strcmp(name, "img") == 0;
  const bool inlineInBlock = (img || matches(name, INLINE_FORMATTING_TAGS, NUM_INLINE_FORMATTING_TAGS)) &&
                             (currentBlockOwnerDepth_ >= 0 || currentTable);
  if (atTocAnchor) {
    if (inlineInBlock) {
      placeTocAnchorInBlock(id);
    } else {
      pendingTocAnchor_ = true;  // the next block starts the page
      addMark({}, id);
    }
    return;
  }
  // A <span id> used to be left out of the map altogether, to keep converter-injected ids out, and every book whose
  // notes are targeted on spans paid for it: the jump landed on the notes chapter's first page, as a rule
  // (crosspoint-reader #3667, #3798). Based on crosspoint-reader PR #3799 (Ruslan Sukharev, @skhrv), reworked: theirs
  // records only the fragment a jump asks for, so a cached chapter is rebuilt for every note it has not yet been asked
  // for; this records every one once. Kobo's KePub conversion gives every sentence a span with a
  // kobo.<paragraph>.<sentence> id, for its own position tracking; no link targets one.
  const bool span = isNonNavigableInlineElement(name);
  if (span && id.rfind("kobo.", 0) == 0) return;
  uint16_t& taken = span ? spanIdsTaken_ : idsTaken_;
  if (taken >= (span ? MAX_SPAN_ANCHORS_PER_CHAPTER : MAX_ANCHORS_PER_CHAPTER)) {
    noteCapOverflow(kCapAnchorsPerChapter, "ids per chapter");
    return;
  }
  ++taken;
  addMark({}, id, inlineInBlock && !img && textBeforeInBlock() ? AfterBlock::LastLine : AfterBlock::WhatComes);
}

bool ChapterHtmlSlimParser::lookupAnchorInActiveBuild(const std::string& id, uint16_t& page) {
  if (id.empty() || !markWriter_) return false;
  // Asked again with every slice of a build until the id comes: each time only the marks written since.
  if (searchedId_ != id) {
    searchedId_ = id;
    searchedTo_ = 0;
    marksSearched_ = 0;
  }
  if (marksSearched_ >= marksWritten_) return false;
  // Commit the buffered tail so a second handle sees every record written so far. SdFat's
  // flush() is a sync (sector + directory entry), the same trick Section::loadPageFromActiveBuild
  // uses on the section file.
  if (!markWriter_->flush()) return false;
  markSpill_.flush();
  FsFile file;
  if (!Storage.openFileForRead("EHP", markSpillPath_, file)) return false;
  file.seek(searchedTo_);
  uint8_t window[anchor_records::kWindowBytes];
  serialization::BufferedFileReader marks(file, window, sizeof(window));
  while (marksSearched_ < marksWritten_) {
    PlaceMark mark;
    bool same = false;
    if (!mark.readPlace(marks, id, same)) break;  // short file: the tail is not there yet
    if (same) {
      // Its text may not be laid out yet: the next question starts here again.
      const auto found = mark.page == PlaceMark::kPageOfOffset ? pageOfLaidOutText(mark.offset) : mark.page;
      if (found) page = *found;
      return found.has_value();
    }
    searchedTo_ = marks.position();
    ++marksSearched_;
  }
  return false;
}

std::optional<uint16_t> ChapterHtmlSlimParser::lastTocAnchorUpTo(const uint16_t page) const {
  std::optional<uint16_t> last;
  uint16_t lastPage = 0;
  for (size_t i = 0; i < tocStarts_.size(); i++) {
    const uint32_t start = tocStarts_[i];
    if (start == kNoTocStart) continue;
    const auto startPage = (start & kTocStartIsPage) != 0 ? static_cast<uint16_t>(start & UINT16_MAX)
                                                          : pageOfLaidOutText(start).value_or(UINT16_MAX);
    if (startPage > page) continue;
    // Entries that share a page count in the TOC's order, as in the finished section (buildTocBoundariesFromFile).
    if (!last || startPage >= lastPage) {
      last = static_cast<uint16_t>(i);
      lastPage = startPage;
    }
  }
  return last;
}

bool ChapterHtmlSlimParser::setup(const size_t totalInflatedSize) {
  initializeFontSizeBaseline();

  auto paragraphAlignmentBlockStyle = BlockStyle();
  // The block carries the reader's alignment, not the book's CSS, so the flag stays false, as on the close-tag reset of
  // an empty block (endElement). The chapter's first paragraph merges into this block and takes the flag: set, it kept
  // a right-to-left paragraph from turning the reader's Left to Right (ParsedText::layoutAndExtractLines).
  paragraphAlignmentBlockStyle.textAlignDefined = false;
  // Resolve None sentinel to Justify for initial block (no CSS context yet)
  const auto align = (this->paragraphAlignment == static_cast<uint8_t>(CssTextAlign::None))
                         ? CssTextAlign::Justify
                         : static_cast<CssTextAlign>(this->paragraphAlignment);
  paragraphAlignmentBlockStyle.alignment = align;
  startNewTextBlock(paragraphAlignmentBlockStyle);
  if (!currentTextBlock) return false;

  // Handle HTML entities (like &nbsp;) that aren't in XML spec or DTD.
  // Using DefaultHandlerExpand preserves normal entity expansion from DOCTYPE.
  // Chapter XHTML is HTML-flavored: enable bare-void-tag repair (<br>, <img>, ...).
  if (buildArena_) {
    const size_t bytes = SaxParser::stateBytes();
    if (void* state = buildArena_->alloc(bytes)) {
      saxParser_.setExternalState(state, bytes);
      LOG_DBG("EHP", "SAX parser state (%u bytes) in the build arena", static_cast<unsigned>(bytes));
    }
    // The word cache takes the arena's free tail, now that what the parse keeps resident is in: from here the cursor
    // only moves with the parse lane's page, call and walk blocks, which may reach the tail (the cache then empties).
    // An S3 board's PSRAM arena gives it a larger tail (WordShapeCache::bytesFor).
    if (wordCache_.armForBuild(*buildArena_)) {
      LOG_DBG("EHP", "Word cache (%u bytes) in the build arena's tail", static_cast<unsigned>(wordCache_.bytes()));
    }
  }
  if (!saxParser_.init(this, startElement, endElement, characterData, defaultHandlerExpand,
                       /*htmlVoidTagRepair=*/true)) {
    LOG_ERR("EHP", "Couldn't allocate memory for parser");
    return false;
  }

  totalStreamSize = totalInflatedSize;
  bytesStreamed = 0;
  lastReportedProgress = -1;
  streamFailed = false;
  parseError_ = false;
  layoutFailed = false;
  streamStartTimeMs = millis();

  // Pre-size the two tables that grow one entry at a time across the whole parse (this one and
  // Section's page LUT), so a chapter within the estimate takes one block, at setup, instead of
  // a run of chunks interleaved with all the other parse traffic (CLAUDE.md Resource Protocol
  // rule 7, docs/memory-allocation-strategy.md §9.6). It is an allocation-COUNT fix; it is not
  // expected to move contig on its own. Best effort: without the block the first page allocates
  // a small chunk instead.
  paragraphLutPerPage.reserve(estimatePagesForSpine(totalInflatedSize));
  // Choose progress granularity by chapter size. Each callback drives a full-screen
  // e-ink refresh (~640ms), so smaller chapters skip mid-parse ticks entirely.
  // progressStepPercent == 0 means "popup only, no mid-parse updates".
  progressStepPercent = 0;
  if (totalStreamSize >= SIZE_FOR_PROGRESS_FINE) {
    progressStepPercent = 25;
  } else if (totalStreamSize >= SIZE_FOR_PROGRESS_HEARTBEAT) {
    progressStepPercent = 50;
  }

  const uint32_t popupFreeHeap = ESP.getFreeHeap();
  const uint32_t popupContigHeap = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT);
  progressUiEnabled =
      popupFreeHeap >= MIN_FREE_HEAP_FOR_INDEXING_POPUP && popupContigHeap >= MIN_CONTIG_HEAP_FOR_INDEXING_POPUP;
  if (!progressUiEnabled) {
    LOG_DBG("EHP", "Skipping indexing popup due to low heap (free=%u contig=%u)", popupFreeHeap, popupContigHeap);
    // When popup is disabled, also disable mid-parse ticks.
    progressStepPercent = 0;
  }

  // Show initial progress popup for files above threshold.
  if (progressFn && progressUiEnabled && totalStreamSize >= MIN_SIZE_FOR_POPUP) {
    progressFn(0);
  }
  return true;
}

void ChapterHtmlSlimParser::resumeAt(const PagePreview& preview) {
  visibleTextOffset_ = preview.offset;
  previewBreakAt_ = preview.breakAt;
  previewCut_ = preview.shorter ? static_cast<uint16_t>(viewportHeight / 8) : 0;
  if (preview.fromStart()) return;
  resume_ = &preview;
  resumedTags_ = 0;
}

void ChapterHtmlSlimParser::resumeElement(const char* name) {
  pendingListMarker_[0] = '\0';  // an open item's: its first line is on an earlier page
  if (resumedTags_ == resume_->tagCount) {
    settleResume();
  } else if (resumedTags_ > 0 || strcasecmp(name, "body") == 0) {
    resumedTags_++;
  }
}

void ChapterHtmlSlimParser::settleResume() {
  const bool splitsRow = resume_->splitsRow;
  const bool opensParagraph = resume_->opensParagraph;
  resumedAtBreak_ = resume_->startsAtBreak;
  resumedAtLineEnd_ = resume_->atLineEnd;
  resume_ = nullptr;
  pendingListMarker_[0] = '\0';
  firstLetterDepth_ = -1;
  waitingBox_.reset();  // whether a picture stands before the page's first word is not known here
  // Their breaks and ids were taken where they opened.
  pageBreakPending_ = false;
  pendingTocAnchor_ = false;
  waitingMarks_.clear();
  for (BoxScope& box : boxScopes_) box.continued = true;
  seatBoxesOnNewPage();
  lastBlockMarginBottom = 0;
  if (currentTextBlock && opensParagraph) {
    currentTextBlock->setBlockStyle(looseTextStyle());
    currentTextBlock->startParagraph();
  } else if (currentTextBlock) {
    currentTextBlock->continueParagraph();
  }
  resumeTop_ = true;
  if (!splitsRow || !currentTable) return;
  // The rest of a row that was set as paragraphs: its cells before this are not here to make a grid with.
  currentTable->rowDegraded = true;
  if (currentTableCell && currentTableCell->text && !opensParagraph) currentTableCell->text->continueParagraph();
}

int ChapterHtmlSlimParser::textBottom() const {
  return completedPageCount == 0 ? viewportHeight - previewCut_ : viewportHeight;
}

ChapterHtmlSlimParser::ColumnCell ChapterHtmlSlimParser::columnCell(const BlockStyle& style, const uint8_t maxSizePct,
                                                                    const int band) const {
  // The block's em at the line's baseline (lineText), or a larger word's, which stands on the same baseline.
  const int font = effectiveFontId(style);
  const int baseline = band + TextBlock::lineAscenderFor(renderer, font, style.fontSizeMultiplier, maxSizePct);
  const TextScale scale = style.fontSizeMultiplier * TextScale::percent(std::max<uint8_t>(100, maxSizePct));
  const int em = columnEm(renderer, font, EpdFontFamily::REGULAR, scale);
  const int start = columnOverEdge(baseline, em);
  return {start, start + em};
}

ChapterHtmlSlimParser::LineRoom ChapterHtmlSlimParser::lineRoomFor(const BlockStyle& style, const int lineHeight,
                                                                   const uint8_t maxSizePct, const int band,
                                                                   const bool hasImages) const {
  // A picture in the line may reach across all of it, and a frame closes under the whole line.
  if (!vertical_ || hasImages || !boxScopes_.empty()) return {lineHeight, textBottom()};
  return {std::min(lineHeight, columnCell(style, maxSizePct, band).end), textBottom() + columnLead_};
}

int ChapterHtmlSlimParser::columnShift() const {
  if (columnsEnd_ == 0) return 0;  // no column on it: a page of pictures is centred by itself, a table fills its own
  const ColumnCell cell = columnCell(BlockStyle(), 100, 0);
  const int em = cell.end - cell.start;
  const int pitch = columnPitch_ > 0 ? columnPitch_ : lineCompression.apply(renderer.getLineHeight(fontId));
  if (pitch <= 0 || em <= 0 || em > viewportHeight) return 0;
  const int shift = (viewportHeight - em) % pitch / 2 - cell.start;
  // Not past the text area on the left, and on the right by no more than the blank the page begins with.
  return std::max<int>(std::min(shift, viewportHeight - contentEnd(columnsEnd_)), -columnLead_);
}

int ChapterHtmlSlimParser::contentEnd(const int linesEnd) const {
  int end = linesEnd;
  for (const auto& element : currentPage->elements) {
    switch (element->getTag()) {
      case TAG_PageImage:
        end =
            std::max(end, element->yPos + static_cast<const PageImage&>(*element).getImageBlock().getRenderedHeight());
        break;
      case TAG_PageTable:
        end = std::max(end, element->yPos + static_cast<const PageTableFragment&>(*element).getTotalHeight());
        break;
      case TAG_PageBox:
        end = std::max(end, element->yPos + static_cast<const PageBox&>(*element).getHeight());
        break;
      case TAG_PageHR:
        end = std::max(end, element->yPos + 1);
        break;
      case TAG_PageLine:
        break;  // linesEnd
    }
  }
  return end;
}

namespace {
constexpr int kFillShareOfLine = 8;  // see fillPage: about what one step of the reader's Line Spacing adds
}

void ChapterHtmlSlimParser::fillPage() {
  if (vertical_) return;
  auto& elements = currentPage->elements;
  const auto stretches = [](const std::unique_ptr<PageElement>& element) {
    if (element->getTag() != TAG_PageLine) return false;
    const TextBlock* const line = static_cast<const PageLine&>(*element).getBlock();
    return line != nullptr && line->stretchAbove();
  };
  const int gaps = static_cast<int>(std::count_if(elements.begin(), elements.end(), stretches));
  const int left = textBottom() - contentEnd(linesEnd_);
  const int most = (lineCompression.apply(renderer.getLineHeight(fontId)) + kFillShareOfLine - 1) / kFillShareOfLine;
  if (left <= 0 || left > gaps * most) return;

  // What stands below `above` of the gaps goes down by this much: the last of them by all that was left.
  const auto down = [gaps, left](const int above) { return above * left / gaps; };
  int above = 0;
  // By the order on the page, not by y: a drop cap's glyphs can begin above the line before its paragraph ends.
  for (size_t i = 0; i < elements.size(); ++i) {
    PageElement& element = *elements[i];
    if (stretches(elements[i])) ++above;
    if (element.getTag() == TAG_PageBox) {
      // A frame stands before what it frames: its top goes with that, its foot with the last line in it.
      auto& box = static_cast<PageBox&>(element);
      const int foot = box.yPos + box.getHeight();
      const auto inside = std::count_if(elements.begin() + static_cast<std::ptrdiff_t>(i) + 1, elements.end(),
                                        [&](const auto& next) { return stretches(next) && next->yPos < foot; });
      box.setHeight(static_cast<uint16_t>(box.getHeight() + down(above + static_cast<int>(inside)) - down(above)));
    }
    element.yPos = static_cast<int16_t>(element.yPos + down(above));
  }
}

void ChapterHtmlSlimParser::endFloatRowsWithThePage(BlockStyle& style, const int lineHeight) const {
  if (style.floatZoneCount == 0) return;
  const LineRoom room = lineRoomFor(style, lineHeight, 100, 0, /*hasImages=*/false);
  style.floatRowsEnd = static_cast<int16_t>(room.bottom - room.height + 1);
}

int ChapterHtmlSlimParser::floatWidthBeside(const BlockStyle& style, const int lineHeight, int* const below) const {
  int width = 0;
  for (int i = 0; i < style.floatZoneCount; ++i) {
    const FloatZone& zone = style.floatZones[i];
    if (currentPageNextY >= zone.bottom || currentPageNextY + lineHeight <= zone.top) continue;
    width += zone.width;
    if (below != nullptr) *below = std::max<int>(*below, zone.bottom);
  }
  return width;
}

void ChapterHtmlSlimParser::clearFloats(const BlockStyle& style, const int lineHeight) {
  int below = currentPageNextY;
  if (floatWidthBeside(style, lineHeight, &below) > textBeingPlaced()->linePlace().floatWidth) {
    currentPageNextY = static_cast<int16_t>(below);
  }
}

bool ChapterHtmlSlimParser::previewEndsBefore(const uint32_t offset) const {
  return offset >= previewBreakAt_ && completedPageCount == 0 && currentPage && !currentPage->elements.empty();
}

bool ChapterHtmlSlimParser::takeResumedTop() {
  return std::exchange(resumeTop_, false) && (!currentPage || currentPage->elements.empty());
}

bool ChapterHtmlSlimParser::secondPageStart(PagePreview& preview) const {
  // Pages waiting for their first element hold a stand-in start, not a real one.
  if (paragraphLutPerPage.size() - pageStartsAwaitingElement_ > 1) {
    preview.end = paragraphLutPerPage[1].visibleTextOffset;
    preview.endsAtText = secondPageStartsWithText_;
    preview.endsAtBreak = secondPageStartsAtBreak_;
  } else if (paragraphLutPerPage.size() == 1 && currentPageVisibleOffsetSet_) {
    preview.end = currentPageVisibleOffset_;
    preview.endsAtText = pageStartsWithText_;
    preview.endsAtBreak = pageStartsAtBreak_;
  } else {
    preview.hasText = visibleTextOffset_ > preview.offset;  // all of it so far is on the first page
    return false;
  }
  preview.hasText = preview.end > preview.offset;
  return true;
}

void ChapterHtmlSlimParser::endAfterPages() {
  saxParser_.stop();
  // finalize() lays the open block out and emits the page it is on: neither is wanted.
  currentTextBlock.reset();
}

void ChapterHtmlSlimParser::endCarried() {
  // A word still waiting for its block's end is placed now, while it counts as carried.
  if (partWordBufferIndex > 0) flushPartWordBuffer();
  carried_ = false;
  carriedTop_ = true;
}

void ChapterHtmlSlimParser::endTable() {
  currentTableCell = nullptr;
  // A table whose last row had no </tr> (or no <tr> at all) still has cells pending.
  commitPendingRow();
  flushTableFragment(currentTable->packer);
  BlockStyle below;
  below.marginBottom = currentTable->marginBottom;
  currentTable.reset();
  std::vector<std::unique_ptr<TextBlock>>().swap(cellLineScratch_);
  // The page's block sat idle through the table, and the blocks in its cells left it their margins and paddings, summed
  // up over all the cells: none of that is below the table.
  if (currentTextBlock && currentTextBlock->isEmpty()) currentTextBlock->getBlockStyle().clearVerticalSpacing();
  if (census_ || layoutFailed) return;
  // Rows set as paragraphs, and pictures under them, have the extra spacing already.
  const bool hasGap = extraGapEnd_ == currentPageNextY;
  placeSpaceBelow(below);
  if (currentPage && !hasGap) placeExtraGap(GapUnder::Table);
}

void ChapterHtmlSlimParser::endAtParseError() {
  parseError_ = true;
  if (streamFailed) return;  // stopped already, for want of memory or at a cap
  if (partWordBufferIndex > 0 && !flushPartWordBuffer()) return;
  if (!currentTable) return;
  if (currentTableCell && !closeTableCell()) return;
  endTable();
}

size_t ChapterHtmlSlimParser::write(const uint8_t data) { return write(&data, 1); }

size_t ChapterHtmlSlimParser::write(const uint8_t* buffer, const size_t size) {
  if (size == 0) return 0;
  if (!saxParser_.isActive() || streamFailed || parseError_) return 0;

  bytesStreamed += size;
  // The streaming source doesn't know "this was the last chunk" — pass isFinal=false
  // here and let finalize() emit the terminating empty parse with isFinal=true.
  if (!saxParser_.feed(buffer, size)) {
    LOG_ERR("EHP", "Parse error at line %d:\n%s", saxParser_.errorLine(), saxParser_.errorString());
    endAtParseError();
    return 0;
  }

  // Report progress at the granularity chosen up-front (see progressStepPercent).
  // Skip the 100% callback — the page render that follows immediately replaces the popup,
  // so the final tick is wasted work.
  if (progressFn && progressUiEnabled && progressStepPercent > 0 && totalStreamSize > 0) {
    const int progress = static_cast<int>(bytesStreamed * 100 / totalStreamSize);
    if (progress < 100 && progress / progressStepPercent > lastReportedProgress / progressStepPercent) {
      lastReportedProgress = progress;
      progressFn(progress);
    }
  }

  return size;
}

bool ChapterHtmlSlimParser::finalize() {
  bool success = streamSucceeded();
  if (saxParser_.isActive()) {
    // Emit terminating empty parse so the parser finalizes any pending tokens.
    if (success && !saxParser_.finalize()) {
      LOG_ERR("EHP", "Parse error at line %d (finalize):\n%s", saxParser_.errorLine(), saxParser_.errorString());
      endAtParseError();
      success = false;
    }
    // The chapter goes on behind it, but says that text is missing.
    if (saxParser_.truncationFlags() & SaxParser::kTextLost) success = false;
  }

  const uint32_t totalTimeMs = millis() - streamStartTimeMs;
  LOG_DBG("EHP", "Time to parse and build pages: %lu ms", totalTimeMs);

  // The yxml SaxParser backend uses fixed-capacity buffers sized from measured
  // real-world maxima; if this chapter exceeded any of them the parser silently
  // truncated (dropped) the excess. Surface it so out-of-bounds documents are
  // diagnosable rather than failing invisibly (e.g. XPath/anchor drift). Also
  // surfaces voidTag: the source had an HTML-style unclosed void element
  // (<br>, <hr>, ...) that the parser auto-closed rather than failing on,
  // trailingData: the file had padding bytes after </html> that were ignored, and
  // markup: an error in the markup that was read past.
  if (const uint32_t trunc = saxParser_.truncationFlags()) {
    LOG_DBG("EHP",
            "SaxParser hit fixed-capacity limits (flags=0x%lx): elemName=%d attrName=%d attrVal=%d maxAttrs=%d "
            "maxDepth=%d voidTag=%d trailingData=%d markup=%d",
            static_cast<unsigned long>(trunc), (trunc & SaxParser::kTruncElemName) != 0,
            (trunc & SaxParser::kTruncAttrName) != 0, (trunc & SaxParser::kTruncAttrValue) != 0,
            (trunc & SaxParser::kTruncMaxAttrs) != 0, (trunc & SaxParser::kTruncMaxDepth) != 0,
            (trunc & SaxParser::kVoidTagRepaired) != 0, (trunc & SaxParser::kTrailingDataIgnored) != 0,
            (trunc & SaxParser::kMarkupRepaired) != 0);
    // Of these, only the depth cap changes what the reader shows (the tree is flattened past
    // 64 levels); the others truncate names and attribute values the layout does not use.
    if (trunc & SaxParser::kTruncMaxDepth) noteCapOverflow(kCapSaxDepth, "element nesting depth");
  }

  // Process last page if there is still text. Done unconditionally so that a partial
  // success scenario still flushes whatever pages were produced.
  if (currentTextBlock) {
    makePages();
    // A floated picture that no text came after stands on its side below the last line.
    if (!layoutFailed && pendingInlineImage_.active) {
      applyPendingPageBreak();
      moveBelowFloats();
    }
    // A box whose element never closed closes with the chapter; a parse that stopped early leaves its boxes to the last
    // page's slice, open below.
    while (!boxScopes_.empty() && !layoutFailed && streamSucceeded()) closeBox();
    if (!layoutFailed && currentPage && !currentPage->elements.empty()) emitPage(PageEnd::ChapterEnd);
    currentTextBlock.reset();
  }
  // However the parse ended -- the last page emitted above, a layout failure, an empty final page, a parse stopped
  // inside a table with its rows packed, or a text block makePages() dropped after a refusal -- what still holds lines
  // laid out in the page block goes before the block is rewound, so the arena is left as the parse found it.
  dropLaidOutLines();
  releasePageBlock();

  // The chapter ends with what still waits: an element with no text of its own (<p id></p>), a mark at the very end.
  for (WaitingMark& waiting : waitingMarks_) waiting.placed = true;
  writePlacedMarks();
  if (markWriter_) {
    const bool flushed = markWriter_->flush();
    markWriter_.reset();
    if (!markSpill_.close() || !flushed) loseMarks();
  }

  // The last word is laid out. The section drops the feed-chunk block next (and with it everything this parse took
  // in the arena), and the region's later users own the whole of it: the cache lets go of its tail first.
  wordCache_.disarm();

  return success;
}

static_assert(BlockFontFamilies::kMaxFamilies < TextBlock::kMaxWordFonts,
              "a word's font slot is its family's (BlockFontFamilies::slotOf) or the body's");

void ChapterHtmlSlimParser::resolveBlockFont(BlockStyle& bs) {
  if (bs.fontResolved) return;
  bs.fontResolved = true;
  if (bs.headingFontId != 0) return;
  const uint8_t slot =
      blockFamilyState_ == 0 ? 0 : fontFamilySlot(blockFamilyState_ == 1 ? blockFirstFamily_ : blockOwnFamily_);
  const TextScale size = bs.fontSizeMultiplier;
  const FontSizeLadder::Resolved r = resolveFamilyFont(fontFamily(slot), size);
  bs.headingFontId = r.fontId;
  bs.fontSizeMultiplier = r.residual;
  // The block's words in other families than its own: each family's face at the block's size.
  if (!fontFamilies_ || !currentTextBlock || &currentTextBlock->getBlockStyle() != &bs) return;
  wordFontsSize_ = size;
  blockFontSlot_ = slot;
  for (uint8_t s = 0; s <= fontFamilies_->count; ++s) {
    if ((currentTextBlock->fontSlotsUsed() & (1u << s)) != 0) resolveWordFont(s);
  }
}

FontSizeLadder::Resolved ChapterHtmlSlimParser::resolveFamilyFont(const BlockFontFamilies::Family* family,
                                                                  const TextScale size) {
  // Another of the book's families: its face at the size, at its body size included.
  if (family) {
    FontSizeLadder::Resolved r = family->ladder.resolve(size);
    if (r.fontId == 0) r.fontId = family->bodyFontId;
    return r;
  }
  if (size.isOne()) return {};
  const FontSizeLadder::Resolved r = fontSizeLadder_.resolve(size);
  // Nearest rung is the body font (or the ladder is empty, e.g. SD fonts): keep the pure-scale
  // path — identical to the legacy behavior.
  if (r.fontId == 0) return r;
  if (!fontSizeLadder_.native()) {
    if (auxFontId_ == 0) auxFontId_ = r.fontId;
    if (r.fontId != auxFontId_) return {0, size};  // aux budget already claimed by another size — scale fallback
  }
  return r;
}

void ChapterHtmlSlimParser::resolveWordFont(const uint8_t slot) {
  if (slot == blockFontSlot_) return;  // the block's own family: its font, the slot's default
  const FontSizeLadder::Resolved r = resolveFamilyFont(fontFamily(slot), wordFontsSize_);
  const TextBlock::WordFont font{r.fontId != 0 ? r.fontId : fontId, r.residual};
  const BlockStyle& bs = currentTextBlock->getBlockStyle();
  if (font.fontId == effectiveFontId(bs) && font.scale == bs.fontSizeMultiplier) return;  // the block's font after all
  currentTextBlock->setFontSlot(slot, font);
}

void ChapterHtmlSlimParser::resolveBackupFont(ParsedText& text) const {
  if (!backupFont_ || (text.fontSlotsUsed() >> BackupFont::slotOf(0)) == 0) return;
  // The block's size: what is left over the face it was resolved to, one of the body's sizes or of a family's
  // (scaleOf() is 1 for a face that is not the ladder's).
  const BlockStyle& bs = text.getBlockStyle();
  TextScale face = fontSizeLadder_.scaleOf(bs.headingFontId);
  for (int i = 0; fontFamilies_ && face.isOne() && i < fontFamilies_->count; ++i) {
    face = fontFamilies_->families[i].ladder.scaleOf(bs.headingFontId);
  }
  for (uint8_t n = 0; n < backupFont_->count(); ++n) {
    if (text.fontSlotsUsed() & (1u << BackupFont::slotOf(n))) {
      text.setFontSlot(BackupFont::slotOf(n), backupFont_->at(n, face * bs.fontSizeMultiplier));
    }
  }
}

void ChapterHtmlSlimParser::setBookLineHeight(const TextScale floor, const uint16_t emPx) {
  const int bodyLineHeight = renderer.getLineHeight(fontId);
  bookFloor_ = floor;
  bookPerEm_ = floor.raw() > 0 && bodyLineHeight > 0 ? TextScale::ratio(emPx, bodyLineHeight) : TextScale::fromRaw(0);
}

int ChapterHtmlSlimParser::effectiveLineHeight(const BlockStyle& bs) const {
  // Book's style: the block's line-height in ems of the body text, as a compression on the body font's line height, so
  // a heading in a taller face gets its own em's pitch from that face's line height.
  const TextScale compression = bookPerEm_.raw() > 0 && bs.lineHeightEm.raw() > 0
                                    ? std::max(bs.lineHeightEm * bookPerEm_, bookFloor_)
                                    : lineCompression;
  return (compression * bs.fontSizeMultiplier).apply(renderer.getLineHeight(effectiveFontId(bs)));
}

ParsedText::LineProcessResult ChapterHtmlSlimParser::addLineToPage(
    std::unique_ptr<TextBlock> line, const bool lineEndsWithHyphenatedWord, const bool suppressHyphenationRetry,
    const uint32_t lineVisibleOffset, const uint32_t lineNextOffset, const uint32_t lineTextEnd,
    const uint32_t lineTokenCount) {
  // Spacing (insets, float zones) lives on the ParsedText that produced this line,
  // not on the line itself: a TextBlock only keeps the render slice, because by the
  // time a line is resident the spacing has already been baked into its xpos/y here.
  // Every layoutAndExtractLines() call that routes into addLineToPage lays out
  // currentTextBlock, or a table cell's text in the style of the block opened for it
  // (layOutCellText), whose line place is the cell's own (textBeingPlaced).
  static const BlockStyle kNoBlockStyle;
  const BlockStyle& lineStyle = currentTextBlock ? currentTextBlock->getBlockStyle() : kNoBlockStyle;

  // Lines carrying inline-sized words advance by the tallest word on the line
  // (microreader semantics); uniform lines keep the block line height exactly.
  int lineHeight = effectiveLineHeight(lineStyle);
  const uint8_t maxPct = line->maxSizePct();
  if (maxPct != 100) {
    lineHeight = lineHeight * maxPct / 100;
  }
  const int band = line->annotationBand(renderer, fontId);  // a line with ruby is taller by half an ascender
  lineHeight += band;
  // A line with images is as tall as they need too, its text lowered by what they rise above it (beforeLineHook asked
  // the same).
  const std::span<const ParsedText::LineObject> images =
      currentTextBlock ? currentTextBlock->lineObjects() : std::span<const ParsedText::LineObject>();
  takeLaidOutSizes(images);
  const LineText text = lineText(lineStyle, lineHeight, maxPct, band);
  const LineImageBox box = images.empty() ? LineImageBox{lineHeight, 0} : lineImageBox(text, images);
  lineHeight = box.height;

  // No page to put it on: the build has stopped (ensurePage, emitPage), and the line goes as a refused PageLine does.
  if (!ensurePage()) return ParsedText::LineProcessResult::Accepted;
  if (currentTextBlock) clearFloats(lineStyle, lineHeight);

  LineRoom room = lineRoomFor(lineStyle, lineHeight, maxPct, band, !images.empty());
  const bool full =
      needsNextPage(room.height, room.bottom) || keepTogetherBreak(lineHeight) || lineImagesFillPage(images.size());
  if (full || previewEndsBefore(lineVisibleOffset)) {
    if (buildArena_ != nullptr) {
      // The line was made in this page's block, which emitPage() rewinds: beforeLineHook's test said it fits.
      line.reset();
      stopOnLinesPastTheirPage("a line");
      return ParsedText::LineProcessResult::Accepted;
    }
    emitPage(full ? PageEnd::Full : PageEnd::PreviewEnd);
    if (!currentPage) return ParsedText::LineProcessResult::Accepted;
    room = lineRoomFor(lineStyle, lineHeight, maxPct, band, !images.empty());  // the new page's
  }

  // The page's last line must not end in a hyphenated word: also when the page ends early, before
  // the next line, to keep a widow or an orphan off it.
  const bool noRoomForAnotherLine =
      currentPageNextY + room.height <= room.bottom &&
      (currentPageNextY + lineHeight + room.height > room.bottom || keepTogetherBreak(lineHeight, /*nextLine=*/true));
  if (lineEndsWithHyphenatedWord && !suppressHyphenationRetry && noRoomForAnotherLine) {
    const std::string linePreview = buildTextBlockPreview(line.get());
    LOG_TRC("EHP", "Requesting line rerender without hyphenation to avoid page-break split word: %s",
            linePreview.c_str());
    return ParsedText::LineProcessResult::RetryWithoutHyphenation;
  }

  // Capture first-line flag before incrementing wordsExtractedInBlock.
  const bool isFirstLineOfBlock = (wordsExtractedInBlock == 0);

  // Track cumulative words to assign footnotes to the page containing their anchor
  wordsExtractedInBlock += lineTokenCount;
  // Every emitPage() that this line could trigger is above, so completedPageCount is now the page the line is going on.
  placeMarksAtImage(kNextLine, lineVisibleOffset);
  placeFootnotes(wordsExtractedInBlock);

  // Apply horizontal left inset (margin + padding) as x position offset.
  // For lines that overlap an active left float zone, also shift right by the zone
  // width so text starts after the image rather than overlapping it.
  // Right-floated zones narrow the line width (handled in widthForLine) but don't shift text left.
  int16_t xOffset = lineStyle.leftInset();
  // A float placed with this line (a picture or a drop cap beside it) reaches down by its own height.
  const bool floatPlaced = isFirstLineOfBlock && (deferredPageImage_ || deferredDropCapLine_);
  bool besideFloat = floatPlaced || activeFloatBottom_ > currentPageNextY;
  {
    const auto& bs = lineStyle;
    for (int zi = 0; zi < bs.floatZoneCount; ++zi) {
      const auto& z = bs.floatZones[zi];
      if (currentPageNextY >= z.bottom || currentPageNextY + lineHeight <= z.top) continue;
      besideFloat = true;
      if (!z.isRight) xOffset = static_cast<int16_t>(xOffset + z.width);
    }
  }
  if (vertical_) {
    const ColumnCell cell = columnCell(lineStyle, maxPct, band);
    // Nothing but this column, without ruby before its characters, begins the page.
    const bool leads = currentPage->elements.empty() && boxScopes_.empty() && band == 0 && images.empty();
    if (leads) columnLead_ = static_cast<int16_t>(std::max(0, cell.start));
    const int end = images.empty() ? box.textTop + cell.end : std::max(lineHeight, box.textTop + cell.end);
    columnsEnd_ = static_cast<int16_t>(std::max<int>(columnsEnd_, currentPageNextY + end));
    const bool body = effectiveFontId(lineStyle) == fontId && lineStyle.fontSizeMultiplier.isOne() && maxPct == 100;
    if (body && band == 0 && images.empty()) columnPitch_ = static_cast<int16_t>(lineHeight);
  }
  line->setVertical(vertical_);  // a column of a vertical page (TextBlock::render draws it down)
  line->setColumnMarks(vertical_ ? typography_.columnMarks : ColumnMarks::Standard);
  // Before the line goes to the page, which makes it the last (addPageElement).
  if (pageFill_ && lineIsLast_ && !besideFloat && images.empty()) line->setStretchAbove();
  // A line of images alone has no text to place.
  const bool hasText = line->wordCount() > 0 || images.empty();
  if (hasText) {
    // In the page's block of the line arena under the line's room, as its TextBlock is (memory-and-parsing 9c): the
    // page is serialised and destroyed before emitPage() rewinds that block.
    auto pageLine = PageLine::make(std::move(line), xOffset, static_cast<int16_t>(currentPageNextY + box.textTop),
                                   buildArena_, lineRoom());
    if (!pageLine) {
      // Accepted, not a retry, which would just fail again: the chapter is built again with more room.
      stopForHeap("a page's line", sizeof(PageLine));
      return ParsedText::LineProcessResult::Accepted;
    }
    if (!addPageElement(std::move(pageLine))) return ParsedText::LineProcessResult::Accepted;
  }
  // No text counted up to the next word: the line starts with a footnote's text or a picture's name, or is an item's
  // marker alone. The source does not have that, and a page looked for by the text after it would leave it out. A
  // block's last word has none after it, and the count stands at the block's end.
  if (!currentPageVisibleOffsetSet_) {
    pageStartsWithText_ = images.empty() && lineVisibleOffset != nameInText_ &&
                          std::min(lineNextOffset, visibleTextOffset_) > lineVisibleOffset;
  }
  noteElementOnPage(lineVisibleOffset);
  // The count bounds it: a word the source does not have, a footnote's text or a picture's name, takes up none of it.
  textLaidOutTo_ = std::max(textLaidOutTo_, std::min(lineTextEnd, visibleTextOffset_));
  if (!images.empty()) placeLineImages(images, text, xOffset, currentPageNextY + box.textTop);
  const bool paragraphStart = currentTextBlock && textBeingPlaced()->linePlace().paragraphStart;
  paragraphLinesOnPage_ = static_cast<uint16_t>((paragraphStart ? 0 : paragraphLinesOnPage_) + 1);

  // On the first line of a block with a deferred inline image, fix the image's
  // yPos so its top aligns with the glyph top of the first text line.
  // PageLine y and image y both use the same coordinate: the line's top edge.
  // Float zones were already pre-corrected in makePages() to the same value.
  if (isFirstLineOfBlock && deferredPageImage_) {
    deferredPageImage_->yPos = static_cast<int16_t>(currentPageNextY);
    deferredPageImage_ = nullptr;
  }

  // Same deferred fix for a drop cap: re-base to the first line's top, keeping the
  // ink-alignment offset computed in finalizePendingDropCap.
  if (isFirstLineOfBlock && deferredDropCapLine_) {
    deferredDropCapLine_->yPos = static_cast<int16_t>(currentPageNextY + dropCapYAdjust_);
    deferredDropCapLine_ = nullptr;
  }

  // The line's glyphs reach the font's full line height below its text's top, more than the advance under a tight
  // spacing; a line's images lower its text by box.textTop.
  const int glyphHeight =
      lineStyle.fontSizeMultiplier.apply(renderer.getLineHeight(effectiveFontId(lineStyle))) * maxPct / 100 + band;
  lastGlyphBottom_ = static_cast<int16_t>(currentPageNextY + std::max(lineHeight, box.textTop + glyphHeight));
  if (!boxScopes_.empty()) {
    noteBoxContent(lastGlyphBottom_);
    if (floatPlaced) noteBoxContent(currentPageNextY + (activeFloatBottom_ - activeFloatTop_));
  }
  const int end = std::max(lineHeight, floatPlaced ? activeFloatBottom_ - activeFloatTop_ : 0);
  linesEnd_ = static_cast<int16_t>(std::max<int>(linesEnd_, currentPageNextY + end));
  lineIsLast_ = hasText;  // its pictures, placed after it, are in it
  currentPageNextY += lineHeight;
  lastBlockMarginBottom = 0;
  return ParsedText::LineProcessResult::Accepted;
}

// Strip heading sizing from a block that makePages() has already drained, so the next block
// does not inherit it through startNewTextBlock's empty-block merge. See the <table> handler.
void ChapterHtmlSlimParser::applyHeadingScope(BlockStyle& blockStyle, const CssStyle& cssStyle) const {
  // The same rule the heading's own alignment follows; a block without a text-align takes the heading's.
  blockStyle.alignment = booksHeadingAlignmentStands(cssStyle) ? cssStyle.textAlign : headingAlignment_;
  blockStyle.textAlignDefined = true;
  blockStyle.keepWithNext = true;
  blockStyle.keepsBookIndent = true;
  if (!cssStyle.hasFontSizeMultiplier()) blockStyle.fontSizeMultiplier = headingFontSizeMultiplier_;
}

void ChapterHtmlSlimParser::startBlockSpan(const CssStyle& cssStyle, BlockStyle blockStyle) {
  blockSpan_ = BlockSpan{};
  blockSpan_.depth = depth;
  blockSpan_.interruptedOwnerDepth = currentBlockOwnerDepth_;
  if (currentTextBlock) {
    const BlockStyle& interrupted = currentTextBlock->getBlockStyle();
    blockSpan_.alignment = interrupted.alignment;
    blockSpan_.textAlignDefined = interrupted.textAlignDefined;
    blockSpan_.fontSizeMultiplier = interrupted.fontSizeMultiplier;
    blockSpan_.headingFontId = interrupted.headingFontId;
    blockSpan_.fontResolved = interrupted.fontResolved;
  }

  // From here on the span is laid out as a <div> would be.
  if (depth > headingDepth_) applyHeadingScope(blockStyle, cssStyle);
  holdBottomSpacing(blockStyle, /*floated=*/false);
  startNewTextBlock(blockStyle);
  currentBlockOwnerDepth_ = depth;
}

void ChapterHtmlSlimParser::endBlockSpan() {
  // Alignment, size and insets of the element the span interrupted, not its vertical spacing:
  // that was spent where the element started. The size fields travel together, as for <br>.
  BlockStyle resumed;
  resumed.alignment = blockSpan_.alignment;
  resumed.textAlignDefined = blockSpan_.textAlignDefined;
  resumed.fontSizeMultiplier = blockSpan_.fontSizeMultiplier;
  resumed.headingFontId = blockSpan_.headingFontId;
  resumed.fontResolved = blockSpan_.fontResolved;
  resumed.keepWithNext = depth > headingDepth_;  // the rest of a heading the span sat in
  addAncestorInsets(resumed, renderer.getFontAscenderSize(fontId));

  if (currentTextBlock && currentTextBlock->isEmpty()) {
    // Nothing of the span reached its block. Its spacing stays there for whatever follows to
    // merge with; only what it would lend that follower is replaced.
    BlockStyle style = currentTextBlock->getBlockStyle();
    style.alignment = resumed.alignment;
    style.textAlignDefined = resumed.textAlignDefined;
    style.fontSizeMultiplier = resumed.fontSizeMultiplier;
    style.headingFontId = resumed.headingFontId;
    style.fontResolved = resumed.fontResolved;
    style.marginLeft = resumed.marginLeft;
    style.marginRight = resumed.marginRight;
    style.paddingLeft = resumed.paddingLeft;
    style.paddingRight = resumed.paddingRight;
    currentTextBlock->setBlockStyle(style);
  } else {
    startNewTextBlock(resumed);
  }
  currentBlockOwnerDepth_ = blockSpan_.interruptedOwnerDepth;
  blockSpan_.depth = INT_MAX;
}

void ChapterHtmlSlimParser::clearSpentBlockHeadingStyle() {
  if (!currentTextBlock || !currentTextBlock->isEmpty()) return;
  BlockStyle& spent = currentTextBlock->getBlockStyle();
  spent.fontSizeMultiplier = TextScale();
  spent.headingFontId = 0;
  spent.fontResolved = false;
  spent.keepWithNext = false;
}

void ChapterHtmlSlimParser::clearSpentFirstLineIndent() {
  if (!currentTextBlock || !currentTextBlock->isEmpty()) return;
  BlockStyle& spent = currentTextBlock->getBlockStyle();
  spent.textIndent = 0;
  spent.textIndentDefined = false;
  spent.textIndentIsDefault = false;
  spent.textIndentYields = false;
  spent.firstLineExtraIndent = 0;
}

void ChapterHtmlSlimParser::clearSpentBlockStyle(const int elementDepth) {
  if (!currentTextBlock || !currentTextBlock->isEmpty()) return;
  BlockStyle& spent = currentTextBlock->getBlockStyle();
  spent.direction = directionAround(elementDepth);
  if (elementDepth > headingDepth_) return;
  takeTextAlignAround(spent, elementDepth);
  if (currentBlockOwnerDepth_ >= 0) return;
  clearSpentBlockHeadingStyle();
  clearSpentFirstLineIndent();
  takeInsetsAround(spent, elementDepth);
}

size_t ChapterHtmlSlimParser::splitThresholdAfter(const size_t keptTokens) {
  return std::max<size_t>(96, keptTokens + kSplitRegrowth);
}

size_t ChapterHtmlSlimParser::splitThreshold() const { return splitThresholdAfter(splitKeptTokens_); }

void ChapterHtmlSlimParser::applySplitCapacity() {
  // The split fires on the token past the threshold, so the block never holds more than threshold + 1 of them, but
  // for the few a ruby group may hold it up (kRubyGroupSlack), which the arrays then take by 16s.
  if (currentTextBlock) currentTextBlock->setSplitCapacity(splitThreshold() + 1);
}

void ChapterHtmlSlimParser::makePages() {
  splitKeptTokens_ = 0;  // the block is drained here (a table, hr or caption opens without startNewTextBlock)
  splitTextBytes_ = 0;
  applySplitCapacity();
  if (rubyDepth_ >= 0) rubyGroupStart_ = kNoRubyGroup;  // the block is laid out and drained: a ruby's bases go with it
  lineImagesKeptAtSplit_ = 0;
  if (layoutFailed) {
    currentTextBlock.reset();
    pendingLineImages_.clear();
    return;
  }

  if (!currentTextBlock) {
    LOG_ERR("EHP", "!! No text block to make pages for !!");
    return;
  }

  if (census_) {
    // Nothing is laid out: the words were counted as they came. The block is left empty, as a layout leaves it, with
    // its style for a following block to merge into.
    const BlockStyle style = currentTextBlock->getBlockStyle();
    currentTextBlock->reset(style);
    pendingFootnotes.clear();
    return;
  }

  if (!currentTextBlock->isEmpty() && !placeWaitingRows()) {
    currentTextBlock.reset();
    pendingLineImages_.clear();
    return;
  }

  // Before its top spacing goes on the page: the images take it.
  if (placeImageOnlyParagraph()) return;

  if (currentTextBlock->isEmpty()) {
    // No line to lay out. The space the block holds is for what comes next: what is no text takes it (placeSpaceAbove),
    // a paragraph merges into it.
    placeLeftoverFootnotes();
    settleMarksAfterBlock();
    return;
  }

  // Snap the block to the size ladder before any metric below is computed. Uniform
  // per-word sizes (a span wrapping the whole paragraph) fold into the block multiplier
  // first so they benefit too; continuations skip the fold — their first chunk already
  // laid out with the resolved style, and resolveBlockFont is a no-op on them anyway.
  // One a resumed page starts in (resumeAt) has had no chunk before it.
  if (!currentTextBlock->isContinuation() || !currentTextBlock->getBlockStyle().fontResolved) {
    currentTextBlock->foldUniformWordSizes();
  }
  resolveBlockFont(currentTextBlock->getBlockStyle());

  if (!applyBlockTopSpacing()) {
    currentTextBlock.reset();
    return;
  }

  const BlockStyle& blockStyle = currentTextBlock->getBlockStyle();
  const int lineHeight = effectiveLineHeight(blockStyle);

  // Calculate effective width accounting for horizontal margins/padding
  const int horizontalInset = blockStyle.totalHorizontalInset();
  const uint16_t effectiveWidth =
      (horizontalInset < viewportWidth) ? static_cast<uint16_t>(viewportWidth - horizontalInset) : viewportWidth;

  if (!ensureHeapForTextLayout("paragraph layout", currentTextBlock.get())) {
    layoutFailed = true;
    currentTextBlock.reset();
    return;
  }

  // Active-float propagation. A tall floated image spans several text blocks (its
  // caption plus the following paragraphs). The image is attached to the first of
  // those blocks; here we re-inject the same zone into every later block that still
  // overlaps the image vertically, so they all wrap beside it — then drop it once
  // layout has passed the image bottom.
  const bool isOriginatingBlock = static_cast<bool>(deferredPageImage_) || static_cast<bool>(deferredDropCapLine_);
  if (activeFloatBottom_ > 0 && currentPageNextY >= activeFloatBottom_) {
    activeFloatBottom_ = 0;  // layout has moved past the image; float no longer applies
  }
  if (!isOriginatingBlock && activeFloatBottom_ > 0 && currentPageNextY < activeFloatBottom_ &&
      currentTextBlock->getBlockStyle().floatZoneCount == 0) {
    BlockStyle& mbs = currentTextBlock->getBlockStyle();
    auto& z = mbs.floatZones[mbs.floatZoneCount++];
    z.top = activeFloatTop_;  // absolute (already-anchored) image coordinates
    z.bottom = activeFloatBottom_;
    z.width = activeFloatWidth_;
    z.isRight = activeFloatIsRight_;
  }

  // Pre-correct float zone coordinates before line-breaking so widthForLine
  // and the xOffset check in addLineToPage use the same y values. Only the
  // originating block re-anchors (its zone, and the image, snap to the first
  // line top); injected zones already carry absolute image coordinates.
  const int lineHeightForFloat = (blockStyle.floatZoneCount > 0) ? effectiveLineHeight(blockStyle) : 0;
  if (isOriginatingBlock && blockStyle.floatZoneCount > 0) {
    auto& mbs = currentTextBlock->getBlockStyle();
    for (int zi = 0; zi < mbs.floatZoneCount; ++zi) {
      const int imgH = mbs.floatZones[zi].bottom - mbs.floatZones[zi].top;
      mbs.floatZones[zi].top = static_cast<int16_t>(currentPageNextY);
      mbs.floatZones[zi].bottom = static_cast<int16_t>(currentPageNextY + imgH);
    }
    // Finalise the active-float extent so following blocks reference the image's
    // real on-page position (after this block's top margin).
    activeFloatTop_ = static_cast<int16_t>(currentPageNextY);
    activeFloatBottom_ = static_cast<int16_t>(currentPageNextY + (mbs.floatZones[0].bottom - mbs.floatZones[0].top));
  }
  endFloatRowsWithThePage(currentTextBlock->getBlockStyle(), lineHeightForFloat);
  resolveBackupFont(*currentTextBlock);
  const bool laidOut = currentTextBlock->layoutAndExtractLines(
      renderer, fontId, effectiveWidth,
      [this](std::unique_ptr<TextBlock> textBlock, const bool lineEndsWithHyphenatedWord,
             const bool suppressHyphenationRetry) {
        return addLineToPage(std::move(textBlock), lineEndsWithHyphenatedWord, suppressHyphenationRetry,
                             currentTextBlock->lastLineVisibleOffset(), currentTextBlock->lastLineNextOffset(),
                             currentTextBlock->lastLineTextEnd(), currentTextBlock->lastLineTokenCount());
      },
      /*includeLastLine=*/true, static_cast<int16_t>(currentPageNextY), lineHeightForFloat);
  if (!laidOut) {
    stopForHeap("a line", sizeof(TextBlock));
    currentTextBlock.reset();
    pendingLineImages_.clear();
    return;
  }
  // The paragraph is laid out: what a long line or a big store grew would otherwise stay in front of what follows.
  if (currentTextBlock) currentTextBlock->releaseOversizedLayoutBuffers();
  // Every line of the block is placed: a record left is an image whose line was dropped (no memory for it).
  for (const PendingLineImage& image : pendingLineImages_) placeMarksAtImage(image.id);
  pendingLineImages_.clear();

  placeLeftoverFootnotes();
  settleMarksAfterBlock();

  placeSpaceBelow(blockStyle);

  // Extra paragraph spacing if enabled (default behavior). Not between the lines a kept line feed parts (a <pre>'s):
  // preformatted text is not double-spaced. Its last line, which no line feed ends, still takes it.
  if (!blockEndsAtLineFeed_) placeExtraGap(GapUnder::Paragraph, lineHeight);
  // The empty block stays for the next paragraph to merge into, or a table, a rule or a box to come after: its space is
  // on the page.
  if (currentTextBlock) currentTextBlock->getBlockStyle().clearVerticalSpacing();
}

void ChapterHtmlSlimParser::placeFootnotes(const int reached) {
  if (pendingFootnotes.size() <= laterCellsLinks_) return;
  const auto end = pendingFootnotes.end() - static_cast<ptrdiff_t>(laterCellsLinks_);
  auto left = pendingFootnotes.begin();
  for (auto it = left; it != end; ++it) {
    if (it->first > reached) {
      if (left != it) *left = *it;
      ++left;
    } else {
      placeFootnote(*it);
    }
  }
  pendingFootnotes.erase(left, end);
}

void ChapterHtmlSlimParser::placeLeftoverFootnotes() {
  // addLineToPage hands a link to the page of its last word. This catches those it does not see: a word index that
  // equals the block's size, a link around an image alone.
  if (currentPage) placeFootnotes(INT_MAX);
}

void ChapterHtmlSlimParser::placeFootnote(const std::pair<int, FootnoteEntry>& link) {
  const auto& [wordIndex, entry] = link;
  if (wordIndex == kOnPicturePage && !pageShowsPictureOf(linkHrefHash(entry.href))) return;
  if (!currentPage->addFootnote(entry.number, entry.href)) {
    noteCapOverflow(kCapFootnotesPerPage, "footnote links per page");
  }
}

bool ChapterHtmlSlimParser::pageShowsPictureOf(const uint32_t linkHash) const {
  return std::any_of(currentPage->elements.begin(), currentPage->elements.end(), [linkHash](const auto& element) {
    return element->getTag() == TAG_PageImage && static_cast<const PageImage&>(*element).linkHash() == linkHash;
  });
}

void ChapterHtmlSlimParser::linkPicturesOnPage() {
  for (const auto& element : currentPage->elements) {
    if (element->getTag() != TAG_PageImage) continue;
    const uint32_t linkHash = static_cast<const PageImage&>(*element).linkHash();
    const auto isItsLink = [linkHash](const FootnoteEntry& entry) { return linkHrefHash(entry.href) == linkHash; };
    if (linkHash == 0 || std::any_of(currentPage->footnotes.begin(), currentPage->footnotes.end(), isItsLink)) continue;
    const FootnoteEntry* itsLink = nullptr;
    const auto closed = std::find_if(pendingFootnotes.begin(), pendingFootnotes.end(),
                                     [&isItsLink](const auto& link) { return isItsLink(link.second); });
    if (closed != pendingFootnotes.end()) {
      itsLink = &closed->second;
      if (itsLink->number[0] == '\0') closed->first = kOnPicturePage;
    } else if (insideFootnoteLink && isItsLink(currentFootnote)) {
      itsLink = &currentFootnote;
    }
    if (!itsLink) continue;
    // Without the link's text, which is on the next page: the reader looks for it among this page's words.
    if (!currentPage->addFootnote("", itsLink->href)) {
      noteCapOverflow(kCapFootnotesPerPage, "footnote links per page");
    }
  }
}

bool ChapterHtmlSlimParser::applyBlockTopSpacing() {
  // The spacing is an offset into the current page, so the page has to exist first: left to
  // addLineToPage(), the first line would create it and restart y at 0, dropping the spacing.
  if (!currentPage) {
    if (!ensurePage()) return false;
    heapReserveFor(currentPage->elements, Page::TYPICAL_ELEMENTS);
  }

  // A paragraph over 96 words is laid out in chunks (flushPartWordBuffer), and every chunk after
  // the first is a continuation: its top is already on the page. The first chunk is laid out by
  // the split, so the split has to place the spacing too -- it once did not, and the continuation
  // flag then kept makePages() from catching up, so a long paragraph lost its margin-top,
  // padding-top and any <br> scene-break line stored there.
  //
  // Diagnosed in crosspoint-reader PR #3875 ("fix: preserve paragraph continuity across soft
  // flushes", Phạm Bình An / @brianhuster). Their fix routes the split through makePages(); ours
  // keeps the split's own path (isContinuation() already covers the indent half) and shares this.
  //
  // Not clamped to the page: spacing that leaves the first line no room gives way to it, on the
  // next page or on this one (needsNextPage).
  const bool atResumedTop = takeResumedTop();
  const BlockStyle& blockStyle = currentTextBlock->getBlockStyle();
  if (!currentTextBlock->isContinuation() && !atResumedTop) {
    // The line before a <br> was laid out as a paragraph, the extra paragraph spacing under it: the next line of the
    // same paragraph takes it back. Here, and not left out at the <br>, for a paragraph may end in one: what follows
    // that (a <p>, whose merge clears fromBrElement, a table, a rule) keeps the spacing. The bug and the rule are
    // CrossInk's (30773b89, Julia Nguyen / @uxjulia), which leaves the spacing out at the <br>. Under a picture or a
    // table it stays: a line that follows with a <br> is as far from it as one without.
    if (blockStyle.fromBrElement && extraGapEnd_ == currentPageNextY && extraGapUnder_ == GapUnder::Paragraph) {
      currentPageNextY = static_cast<int16_t>(currentPageNextY - extraGap_);
      extraGapEnd_ = -1;
    }
    goDown(spaceAbove(blockStyle));
  }
  lastBlockMarginBottom = 0;
  return true;
}

void ChapterHtmlSlimParser::commitPendingRow() {
  if (!currentTable) return;
  auto& t = *currentTable;

  // Degraded rows already emitted every cell from </td>; there is nothing pending.
  if (t.degraded || t.rowDegraded) {
    t.pendingRow.cells.clear();
    t.pendingRowBytes = 0;
    return;
  }
  if (t.pendingRow.cells.empty()) return;
  if (!layOutTextAboveRow()) return;

  if (t.rowOverflowed) {
    degradeRow("column overflow");
    return;
  }

  // Widening rows open a new fragment at the wider count; narrower rows are padded by
  // layoutTableRow and stay aligned with the fragment they are joining. Only the maximum column
  // count ever needed the whole table, and this is how streaming pays for not having it: the
  // count is discovered as rows arrive rather than known up front, so a table that widens
  // halfway widens on screen instead of being laid out wide from its first row.
  const uint8_t columnCount = std::max(t.columnCount, t.pendingRow.effectiveCols);
  if (columnCount == 0 || columnCount > MAX_TABLE_COLS) {
    degradeRow("column count out of range");
    return;
  }

  const uint16_t colWidth = t.contentWidth / columnCount;
  const uint16_t innerColWidth =
      (colWidth > 2 * TABLE_CELL_PADDING) ? static_cast<uint16_t>(colWidth - 2 * TABLE_CELL_PADDING) : 0;
  if (innerColWidth < MIN_COL_INNER_WIDTH) {
    degradeRow("columns too narrow");
    return;
  }
  t.divideWidth(columnCount);

  // Gate before the layout allocations rather than after: a heap dip now costs this row, not the
  // rows already packed into the fragment.
  if (!heapAllowsTableRowLayout()) {
    tableRowDegradedAny_ = true;  // the one demotion the heap causes: latched, escalated, rebuilt
    degradeRow("low heap at row layout");
    return;
  }

  // Arena builds lay the row's cell lines out in the lent region (see layoutTableRow), above the
  // page block, inside a transient block of their own. The block is committed once the row is
  // known to stay on this page; if the row has to open the NEXT page, the block is released,
  // the page emitted (which rewinds its block), and the row laid out again from its preserved
  // source text. That keeps every fragment's bytes inside the block of the page it lands on,
  // which is what lets the page's rewind reclaim them (memory audit 2026-09, run 12: the whole
  // Roosevelt appendix demoted for want of 18 KB of heap while 38 KB of the arena sat idle).
  ensurePageBlock();
  LayoutRow lr;
  BuildArena::Block rowBlock;
  if (buildArena_) rowBlock = buildArena_->reserveBlock();
  // What the page's objects held before the row (TextBlock::ArenaRoom). A released row takes its objects' room and
  // its bytes' give-back with it, so the count goes back to this; a refused release keeps the row's bytes, and the
  // count with them.
  size_t displacedBeforeRow = lineRoom_.displaced;
  const auto dropRowLayout = [&] {
    lr.cells.clear();
    if (!rowBlock.valid()) return;
    if (buildArena_->release(rowBlock)) {
      lineRoom_.displaced = displacedBeforeRow;
    } else {
      LOG_ERR("EHP", "Table row arena block could not be released (out of order); region stays claimed");
    }
  };
  if (!layoutTableRow(t.pendingRow, columnCount, lr)) {
    dropRowLayout();
    degradeRow("row cannot be a grid row");
    return;
  }
  t.columnCount = columnCount;

  // The row's first word: where a fragment this row opens starts, and what a wordless fragment
  // closed below stands before. Taken now, before the header capture further down moves the
  // cells out.
  uint32_t rowStart = UINT32_MAX;
  for (const auto& cell : t.pendingRow.cells) {
    if (cell.text) {
      if (const auto first = cell.text->firstWordVisibleOffset()) rowStart = std::min(rowStart, *first);
    }
  }
  const auto flushFragmentBeforeRow = [&] {
    const PinnedPlacement beforeRow(*this, rowStart != UINT32_MAX ? rowStart : pinnedPlacementOffset_);
    flushTableFragment(t.packer);
  };

  if (!ensurePage()) {
    dropRowLayout();
    return;
  }

  // A change in column count requires a new fragment; each PageTableFragment carries exactly one.
  if (!t.packer.rows.empty() && lr.renderCols != t.packer.cols) {
    flushFragmentBeforeRow();
  }
  if (t.packer.cols == 0) t.openFragment();

  const uint16_t rowContrib = t.packer.hasBorder ? static_cast<uint16_t>(lr.height + 1) : lr.height;
  // The fragment's closing border line, counted in the fit test so a packed fragment always fits
  // the page it was packed on: flushTableFragment then never has to move it to the next page --
  // which an arena build could not do, its bytes being in this page's block.
  const uint16_t closingBorder = t.packer.hasBorder ? 1 : 0;

  // MAX_TABLE_ROWS used to bound the whole table, which is what kept PageTableFragment::deserialize
  // from ever seeing an over-long fragment (Page.cpp rejects rowCount > MAX_TABLE_ROWS). Tables are
  // no longer bounded, so the cap has to live here, on the fragment that actually has to satisfy
  // it. The viewport check below reaches it first at any realistic row height; this is the
  // invariant, not the working limit.
  bool fragmentFull =
      !t.packer.rows.empty() && (t.packer.rows.size() >= MAX_TABLE_ROWS ||
                                 currentPageNextY + t.packer.height + rowContrib + closingBorder > viewportHeight);
#ifdef PAGE_FAULT_INJECTION
  if (fragmentFull && skipEarlyFitBreak()) fragmentFull = false;
#endif
  if (fragmentFull) {
    flushFragmentBeforeRow();
    t.openFragment();
  }

  // Height the repeated header adds when this row is the one that opens a continuation fragment.
  // Zero for the header row itself, which would otherwise be emitted twice at the top of the table, and for a row a
  // page has no room for under it: the row's last lines would lie below the page's edge.
  const auto headerHeight = static_cast<uint16_t>(t.repeatHeaderHeight + (t.packer.hasBorder ? 1 : 0));
  const bool repeatHeaderHere = t.repeatHeader && !lr.isHeaderRow && t.repeatHeaderHeight > 0 &&
                                nextPageTop() + headerHeight + rowContrib + closingBorder <= viewportHeight;
  const uint16_t headerContrib = repeatHeaderHere ? headerHeight : 0;

  // The fragment's row list takes this row and, when this row opens a continuation fragment, the repeated header ahead
  // of it. Asked here, after every flush above: flushTableFragment moves the list into the fragment, which leaves it
  // with no capacity, so an ask made earlier would be lost. A refusal flushes the fragment (which empties the list) and
  // asks again for the count the empty packer needs; the fit tests below then place the row against it. Refused with
  // nothing left to flush, the build stops with its pages kept.
  {
    const auto rowsNeeded = [&] { return size_t{1} + ((repeatHeaderHere && t.packer.rows.empty()) ? 1 : 0); };
    if (!reservePackerRows(t.packer, rowsNeeded())) {
      if (!t.packer.rows.empty()) tableRowDegradedAny_ = true;  // the table is cut in two here for want of heap
      flushFragmentBeforeRow();
      t.openFragment();
      if (!currentPage || streamFailed || !reservePackerRows(t.packer, rowsNeeded())) {
        stopForHeap("a table fragment's rows", 2 * sizeof(TableRow));
        dropRowLayout();
        return;
      }
    }
  }

  // If what is left of the page cannot hold even this one row, break now. Without this the row
  // opens a fragment in the few pixels left at the bottom, the next row immediately has to flush
  // it, and the table arrives on the next page split into a one-row box followed by the rest --
  // two bordered boxes where the reader should see one continuous table. Only reachable now that
  // tables span pages as grids rather than flattening at 48 rows.
  if (t.packer.rows.empty() && needsNextPage(headerContrib + rowContrib + closingBorder, viewportHeight)) {
    dropRowLayout();  // its bytes were in the page about to be emitted
    emitPage(PageEnd::Full);
    if (!currentPage) return;  // no heap for the next page: emitPage stopped the build
    ensurePageBlock();
    if (buildArena_) rowBlock = buildArena_->reserveBlock();
    displacedBeforeRow = lineRoom_.displaced;
    if (!layoutTableRow(t.pendingRow, columnCount, lr)) {
      dropRowLayout();
      degradeRow("row cannot be a grid row");
      return;
    }
  }
  // The row stays on this page: its bytes now belong to the page block's scope.
  if (rowBlock.valid()) buildArena_->commit(rowBlock);
  for (const BufferedTableCell& cell : t.pendingRow.cells) {
    for (const CellPicture& picture : cell.pictures) placeMarksAtImage(picture.id);
  }

  // Capture the table's leading header row for the continuation fragments below. Only a row that
  // OPENS the table qualifies (in practice a <thead> row), and only while it is short enough that
  // repeating it does not eat the page it exists to make readable. After the placement above,
  // because a re-layout needs the buffered row this takes.
  if (!t.repeatHeaderResolved) {
    t.repeatHeaderResolved = true;
    if (lr.isHeaderRow && lr.height <= viewportHeight / 3) {
      // The BUFFERED row is kept, not the laid-out one: layoutTableRow preserves its source
      // (preserveSource=true), so the cells can be laid out again for each continuation fragment
      // and every fragment ends up owning its own lines. Height is recorded here so the packing
      // arithmetic below does not have to lay the header out just to measure it.
      //
      // MOVED, not copied -- BufferedTableCell owns a unique_ptr<ParsedText> and is not copyable,
      // and this row's cells are discarded at the end of this function regardless, so taking them
      // costs nothing. The clear() at the bottom then runs on an already-emptied vector.
      auto header = std::unique_ptr<BufferedTableRow>(new (std::nothrow) BufferedTableRow(std::move(t.pendingRow)));
      if (header) {
        t.repeatHeader = std::move(header);
        t.repeatHeaderHeight = lr.height;
      } else {
        tableRowDegradedAny_ = true;  // for want of heap the table goes on without its header on later pages
      }
    }
  }

  // Reopen a continuation fragment with the table's header row, so the reader still has column
  // labels on every page the table covers rather than only the first.
  if (repeatHeaderHere && t.packer.rows.empty()) {
    // Laid out afresh for this fragment (into this page's block on an arena build). A failure here
    // is not fatal -- the continuation simply opens without a header, which is what every table
    // did before this existed.
    LayoutRow hdrLayout;
    if (layoutTableRow(*t.repeatHeader, columnCount, hdrLayout) && hdrLayout.renderCols == lr.renderCols) {
      TableRow hdr;
      hdr.isHeaderRow = hdrLayout.isHeaderRow;
      hdr.height = hdrLayout.height;
      hdr.cells = std::move(hdrLayout.cells);
#ifdef TABLE_CELL_FAULT_INJECTION
      if (t.packer.rows.size() == t.packer.rows.capacity()) ++packerGrowthPushes();
#endif
      t.packer.rows.push_back(std::move(hdr));
      t.packer.height += headerContrib;
    }
  }

  TableRow tr;
  tr.isHeaderRow = lr.isHeaderRow;
  tr.height = lr.height;
  tr.cells = std::move(lr.cells);
  if (t.packer.firstVisibleOffset == UINT32_MAX) t.packer.firstVisibleOffset = rowStart;
#ifdef TABLE_CELL_FAULT_INJECTION
  if (t.packer.rows.size() == t.packer.rows.capacity()) ++packerGrowthPushes();
#endif
  t.packer.rows.push_back(std::move(tr));
  t.packer.height += rowContrib;
  t.packer.textTo = visibleTextOffset_;  // the count stands at the row's end

  placeMarksAtImage(kNextLine);  // a grid row's lines never reach addLineToPage
  // Its links as well: each page of the table lists those of its rows.
  placeLeftoverFootnotes();

  // Free the row's words. Everything above exists to make this possible one row at a time.
  t.pendingRow.cells.clear();
  t.pendingRowBytes = 0;
}

ChapterHtmlSlimParser::ImageProbe ChapterHtmlSlimParser::probeImage(const std::string& path, ImageDimensions& size) {
  if (imageManifest) {
    // Resolve + cache on a miss: each image's header is read at most once ever.
    switch (imageManifest->resolve(epub->getPath(), path, size, buildArena_)) {
      case EpubImageManifest::Resolve::Resolved:
        return ImageProbe::Sized;
      case EpubImageManifest::Resolve::Unreadable:
        // Missing, unknown format or corrupt: alt text for good. The direct read below
        // would only repeat the same probe on the same bytes.
        return ImageProbe::Unreadable;
      case EpubImageManifest::Resolve::Deferred: {
        // A valid JPEG whose SOF lies beyond the probe window (Exif/IPTC/XMP/ICC ahead
        // of it — 10-29 KB per image in the books this was measured on). Reaching it
        // means walking the entry through an inflate ring: 16 KB for the first stage,
        // the entry's size (≤32 KB) only when the header runs past that. The heap is
        // asked for exactly the stage the walk takes, within what it can spare now
        // (imageWalkBudget); a stage that does not fit is latched provisional and left
        // to the build's end (Epub::persistImageManifest), after which the caller
        // rebuilds clean. On the reporter's X3 the old entry-sized ring OOMed at page
        // 54 of a 58-page chapter and the alt text was cached as if the file were
        // corrupt.
        using Walk = EpubImageManifest::Walk;
        // The walk's ring comes from the build arena when it has the room (the entry
        // reader scopes its block above the page block and releases it before returning),
        // else from the heap within imageWalkBudget().
        Walk walk = imageManifest->resolveDeferredNow(epub->getPath(), path, size, imageWalkBudget(), buildArena_);
        if (walk == Walk::NeedsHeap && recoverHeapForImageHeader()) {
          walk = imageManifest->resolveDeferredNow(epub->getPath(), path, size, imageWalkBudget(), buildArena_);
        }
        if (walk == Walk::Resolved) return ImageProbe::Sized;
        // The ring did not fit, or the walk found nothing: both are retried at the
        // build's end, so neither may be cached as final.
        if (walk == Walk::NeedsHeap) {
          LOG_DBG("EHP",
                  "Image header walk deferred to build end (%u bytes for its first stage; %u free, %u max "
                  "alloc)",
                  static_cast<unsigned>(imageManifest->deferredWalkBytes(path)), ESP.getFreeHeap(),
                  ESP.getMaxAllocHeap());
        }
        noteImageDroppedForHeap();
        return ImageProbe::NoMemory;
      }
    }
  }
  // Without a manifest the ZIP entry's header is read directly: a ~32 KB inflate ring that can OOM on the reader's
  // tight heap (this is what left the cover.jpeg titlepage blank), so a tight heap costs exactly this image.
  if (!heapAllowsImageHeaderRead() && !(recoverHeapForImageHeader() && heapAllowsImageHeaderRead())) {
    // Latched, because the two ways of arriving at alt text are not the same thing.
    // An unreadable or unsupported image is alt text for good, and caching that is
    // correct. A heap refusal is a statement about this moment only — the same image
    // resolves fine from a build with more headroom — so the result must not be kept.
    // Background callers discard on this; see Section::isImageHeaderDegraded().
    noteImageDroppedForHeap();
    return ImageProbe::NoMemory;
  }
  return ImageDecoderFactory::getDimensionsFromZipEntry(epub->getPath(), path, size) ? ImageProbe::Sized
                                                                                     : ImageProbe::Unreadable;
}

void ChapterHtmlSlimParser::nameTableImage(const std::string& alt) {
  if (alt.empty()) return;
  if (partWordBufferIndex > 0 && !flushPartWordBuffer()) return;
  nextWordContinues = false;
  const std::string name = "[Image: " + alt + "]";
  const int around = italicUntilDepth;
  italicUntilDepth = std::min(italicUntilDepth, depth - 1);  // the <img> is counted as open already
  consumeText(this, name.c_str(), static_cast<int>(name.size()), visibleTextOffset_, /*source=*/false);
  if (partWordBufferIndex > 0) flushPartWordBuffer();
  italicUntilDepth = around;
  nextWordContinues = false;
}

void ChapterHtmlSlimParser::takeTableImage(const std::string& src, const std::string& alt,
                                           const ImageDimensions declared) {
  CellPicture picture;
  bool shown = false;
  if (!src.empty() && imageRendering != 1) {
    picture.path = FsHelpers::bookPathOf(contentBase, src);
    picture.alt = alt;
    if (isImageCandidate(picture.path)) {
      const ImageProbe probe = probeImage(picture.path, picture.size);
      // Its header has to wait for more memory: the size the tag gives it does until then.
      if (probe == ImageProbe::NoMemory && !hasNoFileExtension(picture.path)) picture.size = declared;
      shown = probe != ImageProbe::Unreadable && picture.size.width > 0 && picture.size.height > 0;
    }
  }
  if (!shown) {
    LOG_DBG("EHP", "Table image not shown: %s", src.c_str());
    nameTableImage(alt);
    return;
  }
  picture.linkHash = linkOpenAtImage();

  if (!currentTableCell) {
    // Inside a table inside a table and in none of its cells: below the text before it, as a degraded cell's is.
    if (partWordBufferIndex > 0 && !flushPartWordBuffer()) return;
    if (currentTextBlock && !currentTextBlock->isEmpty()) {
      const BlockStyle cellStyle = currentTextBlock->getBlockStyle();
      startNewTextBlock(cellStyle);
    }
    placeImageBlockAsBlock(buildImage(picture, viewportWidth, viewportHeight));
    return;
  }

  if (!paragraphCellOpen()) {
    size_t charge = TABLE_BUFFER_BYTES_PER_PICTURE;
    if (picture.path.size() > TABLE_BUFFER_SSO_CAPACITY) charge += picture.path.size() + 1;
    if (picture.alt.size() > TABLE_BUFFER_SSO_CAPACITY) charge += picture.alt.size() + 1;
    if (currentTableCell->pictures.size() >= MAX_CELL_IMAGES ||
        currentTable->pendingRowBytes + charge >= MAX_TABLE_ROW_BUFFER_BYTES) {
      if (!degradeRowAtOpenCell("a cell's pictures")) return;
    } else {
      currentTable->pendingRowBytes += charge;
    }
  }
  if (paragraphCellOpen() && !currentTableCell->pictures.empty()) {
    // Laid out as paragraphs, the cell so far goes out (its text, then its pictures, as at </td>) and goes on holding
    // this one: each stands below the text it came after.
    if (partWordBufferIndex > 0 && !flushPartWordBuffer()) return;
    const CssDirection direction = currentTableCell->text->getBlockStyle().direction;
    const bool isHeader = currentTableCell->isHeader;
    streamClosedCell(currentTable->pendingRow);
    currentTableCell = nullptr;  // popped
    if (!openStreamedCell(direction, isHeader)) return;
  }
  if (!heapReserveFor(currentTableCell->pictures, 1)) {
    LOG_ERR("EHP", "Table image dropped: no heap for a cell's list of them");
    noteImageDroppedForHeap();
    nameTableImage(alt);
    return;
  }
  picture.id = nextImageId();
  holdMarksForImage(picture.id);
  currentTableCell->pictures.push_back(std::move(picture));
}

std::unique_ptr<ImageBlock> ChapterHtmlSlimParser::buildImage(const CellPicture& picture, const uint16_t maxWidth,
                                                              const uint16_t maxHeight) {
  if (maxWidth == 0 || maxHeight == 0) return nullptr;
  ImageDimensions dims = picture.size;
  turnIfVertical(dims);

  // Scale to fit the cell box, preserving aspect ratio. Never upscale.
  ImageScale scale;
  if (static_cast<int>(dims.width) > static_cast<int>(maxWidth)) scale = ImageScale(maxWidth, dims.width);
  // Its height at that scale, as a fraction, against the box's.
  if (int64_t{dims.height} * scale.num() > int64_t{maxHeight} * scale.den()) scale = ImageScale(maxHeight, dims.height);
  const int displayWidth = std::max(1, scale.apply(dims.width));
  const int displayHeight = std::max(1, scale.apply(dims.height));

  auto image =
      makeUniqueNoThrow<ImageBlock>(imageCachePathFor(imageBasePath, picture.path), static_cast<int16_t>(displayWidth),
                                    static_cast<int16_t>(displayHeight), picture.alt, epub->getPath(), picture.path);
  if (!image) {
    LOG_ERR("EHP", "Image dropped: ImageBlock allocation failed");
    noteImageDroppedForHeap();
    return nullptr;
  }
  turnIfVertical(image.get());
  if (leavesRoomToTurn(displayWidth, displayHeight)) image->setLinkHash(picture.linkHash);
  return image;
}

void ChapterHtmlSlimParser::turnIfVertical(ImageDimensions& dims) const {
  if (vertical_) std::swap(dims.width, dims.height);
}

void ChapterHtmlSlimParser::turnIfVertical(ImageBlock* image) const {
  if (vertical_ && image) image->setTurned();
}

void ChapterHtmlSlimParser::noteBackgroundImage(const char* name, const std::string& classAttr,
                                                const std::string& idAttr, const std::string& styleAttr) {
  // Only with the book's own styles in play, and only when pictures are shown at all.
  if (!cssParser || imageRendering != 0 || !matches(name, BACKGROUND_PICTURE_TAGS, NUM_BACKGROUND_PICTURE_TAGS)) {
    return;
  }
  // A grid has no room for a block picture between its rows; a table's own picture waits for
  // </table>, which is why the <table> element itself is let through (currentTable is set after).
  if (currentTable || backgroundImageScopes_.size() >= MAX_BACKGROUND_PICTURE_SCOPES) return;

  std::string resolved;
  bool inlineDeclared = false;
  if (!styleAttr.empty()) {
    const CssParser::BackgroundDeclaration bg = CssParser::parseBackground(styleAttr);
    if (bg.declared) {
      inlineDeclared = true;  // outranks the stylesheet, a `none` included
      if (!bg.url.empty() && bg.noRepeat) resolved = FsHelpers::bookPathOf(contentBase, bg.url);
    }
  }
  if (!inlineDeclared) {
    // The sheet's folder and the address in one (CssParser::sheetFolderAddress).
    if (const std::string* address = cssParser->backgroundImageFor(name, classAttr, idAttr)) {
      resolved = FsHelpers::bookPathOf({}, *address);
    }
  }
  if (resolved.empty() || !isImageCandidate(resolved)) return;
  (void)pushOrStop(backgroundImageScopes_, BackgroundImageScope{depth, std::move(resolved)},
                   "the background picture scopes");
}

void ChapterHtmlSlimParser::placeBackgroundImage(const std::string& resolvedPath, const int elementDepth) {
  // The element's text first: the picture follows everything it held.
  if (partWordBufferIndex > 0 && !flushPartWordBuffer()) return;
  if (currentTextBlock && !currentTextBlock->isEmpty()) makePages();
  // That drained the block after the element's close-tag reset had run: the next paragraph merges into it.
  clearSpentBlockStyle(elementDepth);
  applyPendingPageBreak();
  CellPicture picture;
  picture.path = resolvedPath;
  if (probeImage(resolvedPath, picture.size) != ImageProbe::Sized) return;
  if (picture.size.width < MIN_BACKGROUND_PICTURE_SIDE || picture.size.height < MIN_BACKGROUND_PICTURE_SIDE) {
    LOG_DBG("EHP", "Background picture %dx%d is decoration, not placed: %s", picture.size.width, picture.size.height,
            resolvedPath.c_str());
    return;
  }
  LOG_DBG("EHP", "Background picture placed after its block: %s (%dx%d)", resolvedPath.c_str(), picture.size.width,
          picture.size.height);
  takeBackGapUnderPicture();
  if (!placeSpaceAbove()) return;
  placeImageBlockAsBlock(buildImage(picture, viewportWidth, viewportHeight));
}

bool ChapterHtmlSlimParser::placeImageWithBlockSpacing(const std::string& cachedImagePath, const std::string& entryPath,
                                                       const std::string& alt, const int displayWidth,
                                                       const int displayHeight, const ImageMargins margins,
                                                       const uint32_t visibleOffset, const uint32_t linkHash,
                                                       const uint16_t imageId) {
  applyPendingPageBreak();
  moveBelowFloats();

  // Below the space the empty block holds (a figure's, a heading's): a page that has no room for the image after it
  // ends, and the space with it.
  takeBackGapUnderPicture();
  if (!placeSpaceAbove(margins.top) || !makeRoomFor(displayHeight)) return false;
  LOG_DBG("EHP", "Image layout: src=%s display=%dx%d y=%d", entryPath.c_str(), displayWidth, displayHeight,
          currentPageNextY);

  // Create ImageBlock with lazy-extraction source info.
  // The SD file at cachedImagePath does not exist yet — it will be extracted
  // from the EPUB at first render time by ImageBlock::ensureExtracted().
  auto imageBlock =
      makeUniqueNoThrow<ImageBlock>(cachedImagePath, displayWidth, displayHeight, alt, epub->getPath(), entryPath);
#ifdef BLOCK_IMAGE_FAULT_INJECTION
  if (blockImagesLeft() == 0) {
    imageBlock.reset();
  } else if (blockImagesLeft() != SIZE_MAX) {
    --blockImagesLeft();
  }
#endif
  if (!imageBlock) {
    LOG_ERR("EHP", "Failed to create ImageBlock");
    noteImageDroppedForHeap();
    return false;
  }
  turnIfVertical(imageBlock.get());
  const int xPos = blockPictureX(displayWidth);
  const int yPos = currentPageNextY;
  auto pageImage = makeUniqueNoThrow<PageImage>(std::move(imageBlock), xPos, yPos, /*inLine=*/false, linkHash);
  if (!pageImage) {
    LOG_ERR("EHP", "Failed to create PageImage");
    noteImageDroppedForHeap();
    return false;
  }
  noteElementOnPage(visibleOffset);
  placeMarksAtImage(imageId);
  if (!addPageElement(std::move(pageImage))) return false;
  currentPageNextY += displayHeight;
  lastBlockMarginBottom = 0;
  noteBoxContent(currentPageNextY);

  LOG_TRC("EHP", "Image placed: x=%d y=%d w=%d h=%d nextY=%d", xPos, yPos, displayWidth, displayHeight,
          currentPageNextY);

  // Text that goes on after the image is the next line of the paragraph it stands in, in that paragraph's indent,
  // alignment and size (it was set as a paragraph of its own, at the page's edge), or loose in the elements around it.
  // Where the image opens the paragraph, that text is its first line, with a first line's indent.
  BlockStyle below;
  if (currentTextBlock && currentTextBlock->isEmpty()) {
    below = currentTextBlock->getBlockStyle();
    BlockStyle next = below;
    if (below.fromBrElement || below.fromLineFeed || currentTextBlock->isContinuation()) {
      next = lineFeedBlockStyle();
    } else {
      next.clearVerticalSpacing();
      next.floatZoneCount = 0;
    }
    currentTextBlock->setBlockStyle(next);
    clearSpentBlockStyle(depth);
    currentTextBlock->startParagraph();  // also where the paragraph it stands in goes on from a page before (resumeAt)
  }
  below.marginBottom = std::max(below.marginBottom, margins.bottom);
  placeSpaceBelow(below);
  placeExtraGap(GapUnder::Picture);
  return true;
}

bool ChapterHtmlSlimParser::takesLineImage(const CssStyle& imgStyle, const int displayWidth,
                                           const int displayHeight) const {
  // A float keeps pendingInlineImage_, a table cell its own image, a ruby its group whole. The census lays nothing
  // out.
  if (census_ || !currentTextBlock || currentTableCell != nullptr || floatDepth_ > 0 || rubyDepth_ >= 0) return false;
  if (imgStyle.hasDisplay() && imgStyle.display == CssDisplay::Block) return false;
  if (imgStyle.hasCssFloat() && imgStyle.cssFloat != CssFloat::None) return false;
  if (displayWidth <= 0 || displayHeight <= 0) return false;
  // An icon, a glyph image, a formula, an emoji or an ornament is a line or two of the text it sits in; taller, it is a
  // picture. An em-sized image scales with the text, and so does this bound.
  const int lineHeight = effectiveLineHeight(currentTextBlock->getBlockStyle());
  if (displayHeight <= kLineImageMaxLines * lineHeight) return true;
  // Down a column the width is what it takes of the text's run, the height how far it stands out beside the text: an
  // ornament over or under a heading stands out far. As a block it would be a column of its own beside the heading.
  return vertical_ && displayWidth <= kColumnImageMaxLines * lineHeight;
}

bool ChapterHtmlSlimParser::addLineImage(const std::string& entryPath, std::string alt, int displayWidth,
                                         int displayHeight, const LineImageAlign align, const ImageMargins margins) {
  if (!heapReserveFor(pendingLineImages_, 1)) {
    LOG_ERR("EHP", "No room for an inline image's record: placed as a block");
    return false;
  }
  if (looseTextOwnerDepth_ >= 0 && !startLooseText()) return false;
  // The word in progress ends at the image; glued to it unless whitespace came between.
  if (partWordHasText() && !flushPartWordGlued()) return false;
  if (!currentTextBlock) return false;  // a split the flush ran could not lay the block out
  breakAtPendingTocAnchorHere();
  const bool attachToPrevious = nextWordContinues;
  const int blockWidth = displayWidth;
  const int blockHeight = displayHeight;
  // Down a column the image is an upright character (a gaiji, a rare kanji drawn as an image): its size is the content
  // frame's, turned, so its height runs along the column and its width across it, which is one em at most. One over
  // kLineImageMaxLines wide, or over one and a half times as wide as it is high, is no character but an ornament: it
  // keeps its size and widens the column, up to the page (a wider column would leave a blank page before it).
  bool ornament = false;
  if (vertical_) {
    const BlockStyle& bs = currentTextBlock->getBlockStyle();
    ornament = displayHeight > kLineImageMaxLines * effectiveLineHeight(bs) || 2 * displayHeight > 3 * displayWidth;
    const int across = ornament
                           ? viewportHeight - std::max<int>(0, bs.marginTop) - std::max<int>(0, bs.paddingTop)
                           : columnEm(renderer, effectiveFontId(bs), EpdFontFamily::REGULAR, bs.fontSizeMultiplier);
    if (across > 0 && displayHeight > across) {
      displayWidth = std::max(1, static_cast<int>(static_cast<int64_t>(displayWidth) * across / displayHeight));
      displayHeight = across;
    }
  }
  // What stands before a block's first word stands before its image: the item's marker, a float waiting for its text.
  emitPendingListMarker();
  if (pendingInlineImage_.active && currentTextBlock->isEmpty()) {
    attachPendingFloatImage(currentTextBlock->getBlockStyle());
  }
  const uint16_t id = nextImageId();
  const size_t tokens = currentTextBlock->size();
  currentTextBlock->addInlineObject(id, static_cast<uint16_t>(displayWidth), attachToPrevious, visibleTextOffset_,
                                    /*yields=*/ornament, /*shifted=*/effectiveSup || effectiveSub);
  // Refused (the word arrays could not grow): the parse aborts at its next layout gate, as for a refused word.
  if (currentTextBlock->size() == tokens) return true;
  ImageBlock::capAltText(alt);
  PendingLineImage& image = pendingLineImages_.emplace_back();
  image.id = id;
  image.width = static_cast<int16_t>(displayWidth);
  image.height = static_cast<int16_t>(displayHeight);
  image.blockWidth = static_cast<int16_t>(blockWidth);
  image.blockHeight = static_cast<int16_t>(blockHeight);
  image.margins = margins;
  image.align = align;
  image.visibleOffset = visibleTextOffset_;
  image.linkHash = imageLinkHash(displayWidth, displayHeight);
  image.entryPath = entryPath;
  image.alt = std::move(alt);
  holdMarksForImage(id);
  LOG_TRC("EHP", "Line image %u: %dx%d %s", id, displayWidth, displayHeight, entryPath.c_str());
  // Text right after the image is glued to it; whitespace ends that (consumeText).
  nextWordContinues = true;
  flushedWordTarget_ = currentTextBlock.get();
  // A paragraph of many images and little text would hold all their records until it ends: they are laid out a split
  // at a time, as a long paragraph's words are.
  if (pendingLineImages_.size() >= kMaxPendingLineImages &&
      pendingLineImages_.size() >= lineImagesKeptAtSplit_ + kLineImageRegrowth) {
    if (!splitLongBlock()) return true;
    lineImagesKeptAtSplit_ = pendingLineImages_.size();
  }
  return true;
}

bool ChapterHtmlSlimParser::linkLeadsToDocument(const char* href) const {
  if (href[0] == '#') return true;
  // The name first, which turns away a link to an image file without a look at the spine.
  const std::string_view path(href, strcspn(href, "#?"));
  const size_t dot = path.rfind('.');
  if (dot == std::string_view::npos || path.find('/', dot) != std::string_view::npos) return false;
  const std::string_view ext = path.substr(dot + 1);
  const auto is = [&ext](const char* name) {
    return ext.size() == strlen(name) && strncasecmp(ext.data(), name, ext.size()) == 0;
  };
  if (!is("xhtml") && !is("html") && !is("htm") && !is("xht")) return false;
  // A walk of the spine in book.bin, once a link (currentFootnoteLeadsToDocument_). Relative to this document's folder.
  return epub->resolveHrefToSpineIndex(href, contentBase) >= 0;
}

void ChapterHtmlSlimParser::appendLinkText(const char* s, const int len) {
  char (&text)[FOOTNOTE_NUMBER_LEN] = currentFootnote.number;
  size_t& textLen = currentFootnoteLinkTextLen;
  const bool changesCase = TextTransform::changesCase(textTransform_);
  for (int i = 0; i < len && textLen < sizeof(text) - 1; ++i) {
    // The page sets a no-break space (U+00A0, U+202F) as a word of its own, between the two it holds together.
    const int noBreakSpace = len - i >= 2 && memcmp(s + i, "\xC2\xA0", 2) == 0       ? 2
                             : len - i >= 3 && memcmp(s + i, "\xE2\x80\xAF", 3) == 0 ? 3
                                                                                     : 0;
    if (isWhitespace(s[i]) || noBreakSpace != 0) {
      if (textLen > 0 && text[textLen - 1] != ' ') text[textLen++] = ' ';
      if (noBreakSpace != 0) i += noBreakSpace - 1;
      continue;
    }
    if (s[i] == '[' && textLen == 0) continue;
    const uint32_t cp = changesCase ? codepointAt(s + i, len - i) : 0;
    if (cp == 0) {
      text[textLen++] = s[i];
      continue;
    }
    std::string bytes;  // four at most: no allocation
    utf8AppendCodepoint(bytes, TextTransform::apply(cp, textTransform_, typography_.dottedI,
                                                    TextTransform::startsWord(text, static_cast<int>(textLen), true)));
    for (const char byte : bytes) {
      if (textLen < sizeof(text) - 1) text[textLen++] = byte;
    }
    i += utf8CodepointLen(static_cast<unsigned char>(s[i])) - 1;
  }
  text[textLen] = '\0';
}

void ChapterHtmlSlimParser::trimLinkText() {
  char (&text)[FOOTNOTE_NUMBER_LEN] = currentFootnote.number;
  size_t& textLen = currentFootnoteLinkTextLen;
  // A full one ends where the room did: inside a character, or behind a ']' the page's word goes on after.
  const bool full = textLen == sizeof(text) - 1;
  textLen = static_cast<size_t>(utf8SafeTruncateBuffer(text, static_cast<int>(textLen)));
  while (textLen > 0 && (text[textLen - 1] == ' ' || (text[textLen - 1] == ']' && !full))) --textLen;
  text[textLen] = '\0';
}

uint32_t ChapterHtmlSlimParser::linkOpenAtImage() {
  if (!insideFootnoteLink || currentFootnote.href[0] == '\0') return 0;
  if (currentFootnoteLeadsToDocument_ < 0) {
    currentFootnoteLeadsToDocument_ = linkLeadsToDocument(currentFootnote.href) ? 1 : 0;
  }
  if (currentFootnoteLeadsToDocument_ == 0) return 0;
  currentFootnoteHoldsImage_ = true;
  return linkHrefHash(currentFootnote.href);
}

bool ChapterHtmlSlimParser::leavesRoomToTurn(const int width, const int height) const {
  return 2 * static_cast<int64_t>(width) * height <= static_cast<int64_t>(viewportWidth) * viewportHeight;
}

uint32_t ChapterHtmlSlimParser::imageLinkHash(const int width, const int height) {
  const uint32_t link = linkOpenAtImage();
  return leavesRoomToTurn(width, height) ? link : 0;
}

const ChapterHtmlSlimParser::PendingLineImage* ChapterHtmlSlimParser::pendingLineImage(const uint16_t id) const {
  for (const PendingLineImage& image : pendingLineImages_) {
    if (image.id == id) return &image;
  }
  return nullptr;
}

ChapterHtmlSlimParser::LineText ChapterHtmlSlimParser::lineText(const BlockStyle& bs, const int height,
                                                                const uint8_t maxSizePct, const int band) const {
  const int font = effectiveFontId(bs);
  LineText text;
  text.height = height;
  text.ascent = TextBlock::lineAscenderFor(renderer, font, bs.fontSizeMultiplier, maxSizePct);
  text.baseline = band + text.ascent;
  text.descent = std::max(
      0, renderer.getLineHeightScaled(font, bs.fontSizeMultiplier * TextScale::percent(maxSizePct)) - text.ascent);
  if (vertical_) {
    // The centre line TextBlock::render draws a column's characters on: the block's em at its baseline.
    text.column = true;
    text.axis = columnAxis(text.baseline, columnEm(renderer, font, EpdFontFamily::REGULAR, bs.fontSizeMultiplier));
  }
  return text;
}

int ChapterHtmlSlimParser::lineImageTop(const PendingLineImage& image, const LineText& text) {
  const int h = image.height;
  if (text.column) return text.axis - h / 2;
  switch (image.align.align) {
    case CssVerticalAlign::Baseline: {
      // A length raises it (lowers it when negative): in ems of the line's text, or percent of its line height.
      const LineImageAlign& a = image.align;
      const int pixels = a.shiftPercent ? roundedQuotient(a.shift * (text.height - (text.baseline - text.ascent)), 100)
                                        : roundedQuotient(a.shift * text.ascent, 16);
      return text.baseline - h - pixels;
    }
    case CssVerticalAlign::Middle:
      // Its middle at half the x-height above the baseline: a third of the ascent, as the guide dots take it.
      return text.baseline - text.ascent / 3 - h / 2;
    case CssVerticalAlign::TextTop:
      return text.baseline - text.ascent;
    case CssVerticalAlign::TextBottom:
      return text.baseline + text.descent - h;
    case CssVerticalAlign::Top:
      return 0;
    case CssVerticalAlign::Bottom:
      return text.height - h;
    case CssVerticalAlign::Super:
      // Raised and lowered as SUP and SUB text are (TextBlock::render).
      return text.baseline - text.ascent * 2 / 5 - h;
    case CssVerticalAlign::Sub:
      return text.baseline + text.ascent / 4 - h;
  }
  return text.baseline - h;
}

void ChapterHtmlSlimParser::takeLaidOutSizes(const std::span<const ParsedText::LineObject> images) {
  for (const ParsedText::LineObject& object : images) {
    const auto it = std::find_if(pendingLineImages_.begin(), pendingLineImages_.end(),
                                 [&object](const PendingLineImage& image) { return image.id == object.id; });
    if (it == pendingLineImages_.end() || object.width == 0 || object.width >= it->width) continue;
    it->height = static_cast<int16_t>(std::max(1, roundedQuotient(int64_t{it->height} * object.width, it->width)));
    it->width = static_cast<int16_t>(object.width);
    LOG_TRC("EHP", "Line image %u yields: %dx%d", it->id, it->width, it->height);
  }
}

ChapterHtmlSlimParser::LineImageBox ChapterHtmlSlimParser::lineImageBox(
    const LineText& text, const std::span<const ParsedText::LineObject> images) const {
  int above = 0;  // how far the images rise above the text's top
  int below = 0;  // and reach below its bottom
  for (const ParsedText::LineObject& object : images) {
    const PendingLineImage* image = pendingLineImage(object.id);
    if (image == nullptr) continue;
    const int top = lineImageTop(*image, text);
    above = std::max(above, -top);
    below = std::max(below, top + image->height - text.height);
  }
  return LineImageBox{text.height + above + below, above};
}

void ChapterHtmlSlimParser::placeLineImages(const std::span<const ParsedText::LineObject> images, const LineText& text,
                                            const int16_t xOffset, const int textTop) {
  for (const ParsedText::LineObject& object : images) {
    const auto it = std::find_if(pendingLineImages_.begin(), pendingLineImages_.end(),
                                 [&object](const PendingLineImage& image) { return image.id == object.id; });
    if (it == pendingLineImages_.end()) {
      LOG_ERR("EHP", "Inline image %u has no record: not placed", object.id);
      continue;
    }
    placeMarksAtImage(object.id);
    const int y = textTop + lineImageTop(*it, text);
    auto imageBlock = makeUniqueNoThrow<ImageBlock>(imageCachePathFor(imageBasePath, it->entryPath), it->width,
                                                    it->height, std::move(it->alt), epub->getPath(), it->entryPath);
    turnIfVertical(imageBlock.get());  // drawn upright in the reader's frame, as a vertical page's block image is
    std::unique_ptr<PageImage> pageImage;
    if (imageBlock) {
      pageImage =
          makeUniqueNoThrow<PageImage>(std::move(imageBlock), xOffset + object.x, y, /*inLine=*/true, it->linkHash);
    }
    if (pageImage) {
      if (!addPageElement(std::move(pageImage))) return;
      ++lineImagesOnPage_;
    } else {
      LOG_ERR("EHP", "Inline image %u dropped: no memory for its block", object.id);
      noteImageDroppedForHeap();
    }
    pendingLineImages_.erase(it);
  }
}

bool ChapterHtmlSlimParser::placeImageOnlyParagraph() {
  if (pendingLineImages_.empty() || !currentTextBlock || currentTextBlock->isContinuation() ||
      !currentTextBlock->holdsObjectsOnly()) {
    return false;
  }
  // The block empties and keeps its style: the spacing the first image takes, as it did when each <img> was placed the
  // moment it came.
  const BlockStyle paragraph = currentTextBlock->getBlockStyle();
  BlockStyle above = paragraph;
  above.marginBottom = 0;  // below the last of them
  above.paddingBottom = 0;
  currentTextBlock->reset(above);
  for (const PendingLineImage& image : pendingLineImages_) {
    if (!placeImageWithBlockSpacing(imageCachePathFor(imageBasePath, image.entryPath), image.entryPath, image.alt,
                                    image.blockWidth, image.blockHeight, image.margins, image.visibleOffset,
                                    image.linkHash, image.id)) {
      break;
    }
  }
  for (const PendingLineImage& image : pendingLineImages_) placeMarksAtImage(image.id);  // one that found no memory
  pendingLineImages_.clear();
  const bool hasGap = takeBackGapUnderPicture();
  placeSpaceBelow(paragraph);
  if (hasGap) placeExtraGap(GapUnder::Picture);
  settleMarksAfterBlock();
  placeLeftoverFootnotes();  // links that ended inside the paragraph: on the page the images reached
  return true;
}

void ChapterHtmlSlimParser::placeImageBlockAsBlock(std::unique_ptr<ImageBlock> image, const uint16_t imageId) {
  if (!image) {
    placeMarksAtImage(imageId);
    return;
  }
  const int displayWidth = image->getWidth();
  const int displayHeight = image->getRenderedHeight();

  takeBackGapUnderPicture();
  if (!makeRoomFor(displayHeight)) return;

  placeMarksAtImage(imageId);
  const int xPos = blockPictureX(displayWidth);

  // A turned image was sized to fit the viewport, and is never sliced.
  if (displayHeight <= viewportHeight || image->isTurned()) {
    auto pageImage = makeUniqueNoThrow<PageImage>(std::move(image), xPos, currentPageNextY);
    if (!pageImage) {
      LOG_ERR("EHP", "Image dropped: PageImage allocation failed");
      noteImageDroppedForHeap();
      return;
    }
    noteElementOnPage(placementOffset());
    if (!addPageElement(std::move(pageImage))) return;
    currentPageNextY += displayHeight;
    lastBlockMarginBottom = 0;
    noteBoxContent(currentPageNextY);
    placeExtraGap(GapUnder::Picture);
    LOG_TRC("EHP", "Image placed as block: %dx%d", displayWidth, displayHeight);
    return;
  }

  // Image taller than one page: split into per-page crops. The final slice must be at
  // least kMinImageSliceH pixels tall to avoid a near-invisible sliver on the last page;
  // if it would be shorter, absorb it into the preceding slice by shortening that slice.
  static constexpr int kMinImageSliceH = 64;
  int srcOffset = 0;
  while (srcOffset < displayHeight) {
    int remaining = displayHeight - srcOffset;
    int sliceH = std::min(remaining, static_cast<int>(viewportHeight));
    // If the leftover after this slice would be a sliver smaller than kMinImageSliceH,
    // shrink the current slice to leave exactly kMinImageSliceH for the next page.
    int leftover = remaining - sliceH;
    if (leftover > 0 && leftover < kMinImageSliceH) {
      sliceH -= (kMinImageSliceH - leftover);
    }
    auto crop = image->makeCrop(static_cast<int16_t>(srcOffset), static_cast<int16_t>(sliceH));
    if (!crop) {
      LOG_ERR("EHP", "Image slice dropped: ImageBlock allocation failed");
      noteImageDroppedForHeap();
      return;
    }
    if (!ensurePage()) return;
    auto slice = makeUniqueNoThrow<PageImage>(std::move(crop), xPos, currentPageNextY);
    if (!slice) {
      LOG_ERR("EHP", "Image slice dropped: PageImage allocation failed");
      noteImageDroppedForHeap();
      return;
    }
    noteElementOnPage(placementOffset());
    if (!addPageElement(std::move(slice))) return;
    currentPageNextY += sliceH;
    lastBlockMarginBottom = 0;
    noteBoxContent(currentPageNextY);
    srcOffset += sliceH;
    LOG_DBG("EHP", "Image slice placed: offset=%d h=%d", srcOffset - sliceH, sliceH);
    if (srcOffset < displayHeight) {
      emitPage(PageEnd::PictureGoesOn);
    }
  }
  placeExtraGap(GapUnder::Picture);
}

bool ChapterHtmlSlimParser::reserveRowCell(BufferedTableRow& row) {
#ifdef TABLE_CELL_FAULT_INJECTION
  if (tableGrowthFault(tableRowCellsLeft())) return false;
#endif
  return heapReserveFor(row.cells, 1);
}

bool ChapterHtmlSlimParser::reservePackerRows(TableFragmentPacker& packer, const size_t extra) {
#ifdef TABLE_CELL_FAULT_INJECTION
  if (tableGrowthFault(packerRowsLeft())) return false;
#endif
  return heapReserveFor(packer.rows, extra);
}

void ChapterHtmlSlimParser::degradeRow(const char* reason) {
  if (!currentTable) return;
  auto& t = *currentTable;
  if (t.rowDegraded) return;

  LOG_DBG("EHP", "Table row degraded to paragraphs (%s): %u buffered cell(s), %u buffered byte(s)", reason,
          static_cast<unsigned>(t.pendingRow.cells.size()), static_cast<unsigned>(t.pendingRowBytes));

  // Close the fragment first: the paragraphs about to be emitted come AFTER every row already
  // packed, and a fragment written later would land below them on the page. A wordless fragment
  // stands before this row's first word; the counter (or the caller's pin) is already past it.
  {
    uint32_t rowStart = placementOffset();
    for (const auto& cell : t.pendingRow.cells) {
      if (cell.text) {
        if (const auto first = cell.text->firstWordVisibleOffset()) rowStart = std::min(rowStart, *first);
      }
    }
    const PinnedPlacement beforeRow(*this, rowStart);
    flushTableFragment(t.packer);
  }
  (void)layOutTextAboveRow();

  t.rowDegraded = true;
  t.pendingRowBytes = 0;

  // Text first, then images, matching the order the batch fallback always used. Callers only reach
  // this with no cell open (<table>, <td>, </tr>); the mid-cell case goes through
  // degradeRowAtOpenCell(), so clearing currentTableCell here cannot orphan a cell mid-fill.
  // The return is deliberately dropped: degradeRow() is reached from void SAX handlers, and a
  // heap guard that stops the parse has already latched streamFailed, which every handler checks.
  // Only degradeRowAtOpenCell() propagates, because its caller can still refuse the word.
  (void)emitRowAsParagraphs(t.pendingRow);
  emitRowImagesAsBlocks(t.pendingRow);
  t.pendingRow.cells.clear();
  currentTableCell = nullptr;
}

void ChapterHtmlSlimParser::degradeTable(const char* reason) {
  if (!currentTable) return;
  degradeRow(reason);
  currentTable->degraded = true;
}

bool ChapterHtmlSlimParser::degradeRowAtOpenCell(const char* reason) {
  if (!currentTable || currentTable->rowDegraded || currentTable->degraded || !currentTableCell) return true;
  auto& t = *currentTable;
  if (t.pendingRow.cells.empty()) return true;

  // degradeRow() cannot be used here: it drains every buffered cell and clears the row, which
  // would destroy the cell we are still filling. Lift the open cell out first, degrade the rest
  // exactly as the normal path does, then hand it back with its words.
  const size_t openRuby = rubyGroupStart_;  // the paragraphs of the other cells would forget it
  BufferedTableCell open = std::move(t.pendingRow.cells.back());
  t.pendingRow.cells.pop_back();
  currentTableCell = nullptr;  // nothing may route into the detached cell during the drain

  {
    // The earlier cells' images go out ahead of the open cell's words, so they stand before its
    // first word, not before the word whose flush brought us here.
    std::optional<uint32_t> openStart;
    if (open.text) openStart = open.text->firstWordVisibleOffset();
    const PinnedPlacement beforeOpenCell(*this, openStart ? *openStart : placementOffset());
    laterCellsLinks_ = open.links;
    degradeRow(reason);
    laterCellsLinks_ = 0;
  }

  if (!open.text) open.text = makeCellText();
  if (!open.text) return false;  // the parse stops; the open cell is left out (currentTableCell stays null)

  // Cannot grow: the open cell was popped off this list above, so its slot is still there.
  t.pendingRow.cells.push_back(std::move(open));
  t.pendingRow.effectiveCols = 0;
  currentTableCell = &t.pendingRow.cells.back();
  rubyGroupStart_ = openRuby;
  if (streamFailed) return false;
  // From here on it is a cell set as paragraphs, whose words go out by the part. The last line stays for the words to
  // come: the limit falls anywhere in a line, and the page would end the line there and begin a paragraph after it.
  // Its images stay too; a degraded cell emits them at </td>.
  ParsedText& text = *currentTableCell->text;
  const size_t threshold = splitThresholdAfter(0);
  text.setSplitCapacity(threshold + 1);
  return text.size() <= threshold || layOutParagraphCell(/*whole=*/false);
}

void ChapterHtmlSlimParser::setFontFamilies(const BlockFontFamilies& families) {
  fontFamilies_.reset();
  if (families.count == 0) return;
  fontFamilies_ = makeUniqueNoThrow<BlockFontFamilies>(families);
  if (!fontFamilies_) {
    LOG_ERR("EHP", "No heap for the book's font families (%u B): the chapter is set in the body font",
            static_cast<unsigned>(sizeof(BlockFontFamilies)));
  }
}

void ChapterHtmlSlimParser::setBackupFonts(const BackupFontSet& backups) {
  // One small object for the build. Without it the chapter is laid out as it was before there was a backup.
  backupFont_ = makeUniqueNoThrow<BackupFont>(renderer, fontId, fontFamilies_.get(), backups);
  if (!backupFont_) {
    LOG_ERR("EHP", "No heap for the backup font (%u B): characters the font lacks stay missing",
            static_cast<unsigned>(sizeof(BackupFont)));
  }
}

void ChapterHtmlSlimParser::setUpText(ParsedText& text) {
  text.setTypography(typography_);
  text.setTextSpacing(textSpacing_);
  text.setShapingLatch(&shapingDegradedAny_);
  text.setVertical(vertical_);
  text.setBackupFont(backupFont_.get());
}

void ChapterHtmlSlimParser::setUpPageText(ParsedText& text) const {
  text.setHyphenationEnabled(blockHyphenates());
  text.setCodeHang(codeStyle_);
  text.setHoldsLineBack(&holdsLineBackHook_);
}

std::unique_ptr<ParsedText> ChapterHtmlSlimParser::makeCellText() {
#ifdef TABLE_CELL_FAULT_INJECTION
  const bool refused = tableCellTextsLeft() == 0;
  if (!refused && tableCellTextsLeft() != SIZE_MAX) --tableCellTextsLeft();
  auto text = refused ? nullptr : makeUniqueNoThrow<ParsedText>(false, false, BlockStyle(), bionicReadingEnabled);
#else
  auto text = makeUniqueNoThrow<ParsedText>(false, false, BlockStyle(), bionicReadingEnabled);
#endif
  if (!text) {
    stopForHeap("a table cell's text", sizeof(ParsedText));
    return nullptr;
  }
  setUpText(*text);
  text->lendLayoutScratch(&layoutScratch_);
  text->setFirstWordReserve(ParsedText::kCellFirstWordReserve);
  return text;
}

bool ChapterHtmlSlimParser::openStreamedCell(const CssDirection direction, const bool isHeader) {
  BufferedTableRow& row = currentTable->pendingRow;
  // One cell is open at a time: one still open here (malformed markup) goes out first, in order.
  if (currentTableCell) streamClosedCell(row);
  currentTableCell = nullptr;
  std::unique_ptr<ParsedText> text = makeCellText();
  if (!text) return false;  // makeCellText stopped the parse
  // Every cell before it went out and was popped, so this is the row's one entry: a block of
  // sizeof(BufferedTableCell) at most, asked of the heap rather than taken by a throwing growth.
  if (!heapReserveFor(row.cells, 1)) {
    stopForHeap("a nested table's cell", sizeof(BufferedTableCell));
    return false;
  }
  row.cells.emplace_back();
  row.cells.back().isHeader = isHeader;
  row.cells.back().streamed = true;
  row.cells.back().text = std::move(text);
  row.cells.back().text->getBlockStyle().direction = direction;
  currentTableCell = &row.cells.back();
  cellTextStart_ = visibleTextOffset_;
  return true;
}

bool ChapterHtmlSlimParser::closeTableCell() {
  if (partWordBufferIndex > 0 && !flushPartWordBuffer()) return false;
  settleMarksOfCell();
  BufferedTableRow& row = currentTable->pendingRow;
  if (currentTable->degraded || currentTable->rowDegraded) {
    // The cell is complete, so lay it out and drop it now. isHeaderRow is only consulted by the grid layout, which
    // this row can no longer reach.
    streamClosedCell(row);
  } else {
    row.isHeaderRow = !row.cells.empty() &&
                      std::all_of(row.cells.begin(), row.cells.end(), [](const auto& cell) { return cell.isHeader; });
  }
  if (rubyDepth_ >= 0) rubyGroupStart_ = kNoRubyGroup;  // an open ruby's bases stay in this cell
  currentTableCell = nullptr;
  nextWordContinues = false;
  return true;
}

void ChapterHtmlSlimParser::streamClosedCell(BufferedTableRow& row) {
  if (row.cells.empty()) return;
  if (currentTableCell) settleMarksOfCell();
  emitCellAsParagraph(row.cells.back(), /*emitImage=*/true);
  row.cells.pop_back();  // the cell is fully consumed; never accumulates
}

void ChapterHtmlSlimParser::emitRowImagesAsBlocks(BufferedTableRow& row) {
  // Paragraph path: cells are flattened to paragraphs, so any cell image is emitted as a
  // full-width block image below them, one per line — same as any other block image. Runs after
  // emitRowAsParagraphs, which has already released every cell's ParsedText, so the image decodes
  // below get the heap the text was holding.
  const size_t openCellsLinks = laterCellsLinks_;
  for (const auto& cell : row.cells) laterCellsLinks_ += cell.links;
  for (auto& cell : row.cells) {
    placePicturesAsBlocks(cell.pictures);
    laterCellsLinks_ -= cell.links;
    placeLeftoverFootnotes();
  }
  laterCellsLinks_ = openCellsLinks;
}

void ChapterHtmlSlimParser::placePicturesAsBlocks(std::vector<CellPicture>& pictures) {
  for (const CellPicture& picture : pictures) {
    placeImageBlockAsBlock(buildImage(picture, viewportWidth, viewportHeight), picture.id);
  }
  std::vector<CellPicture>().swap(pictures);
}

namespace {
// "" for an attribute the element does not have.
const char* attributeOf(const char** atts, const char* name) {
  for (int i = 0; atts != nullptr && atts[i] != nullptr; i += 2) {
    if (strcmp(atts[i], name) == 0) return atts[i + 1];
  }
  return "";
}
bool hasAttribute(const char** atts, const char* name) {
  for (int i = 0; atts != nullptr && atts[i] != nullptr; i += 2) {
    if (strcmp(atts[i], name) == 0) return true;
  }
  return false;
}
}  // namespace

CellStyles::Style ChapterHtmlSlimParser::cellStyleBelow(const char* name, const char** atts, const int level,
                                                        CellStyleMemo& memo) {
  const std::string classAttr = attributeOf(atts, "class");
  const std::string idAttr = attributeOf(atts, "id");
  const std::string inlineStyle = attributeOf(atts, "style");
  const int at = depth + level;
  // All that the answer depends on: the tag as it stands, and which of the sheet's rules name what it stands in.
  StyleMemo::Key key = StyleMemo::keyOf(name, classAttr);
  const auto add = [&key](const void* data, const size_t size) {
    key.hash = HashUtils::fnvHash64(static_cast<const char*>(data), size, key.hash);
    key.length += static_cast<uint32_t>(size);
  };
  add(hasAttribute(atts, "hidden") ? "|h|" : "|-|", 3);
  add(inlineStyle.data(), inlineStyle.size());
  add("|", 1);
  if (cssParser->hasIdSelectors()) add(idAttr.data(), idAttr.size());
  if (cssParser->hasComplexRules()) {
    const CssParser::Ancestry ancestry = cssAncestry(name, classAttr, idAttr, at);
    if (static_cast<size_t>(at) < kMaxCssAncestors) cssAncestorMasks_[at] = ancestry.self;
    add(ancestry.masks, ancestry.depth * sizeof(uint64_t));
    add(&ancestry.self, sizeof(ancestry.self));
  }
  for (const CellStyleMemo::Entry& entry : memo.entries) {
    if (entry.key == key) return entry.style;
  }
  const CssStyle style = elementStyle(name, classAttr, idAttr, inlineStyle, at);
  CellStyles::Style out;
  if (style.defined.fontWeight) out.weight = style.fontWeight;
  out.hidden = isLeftOut(style, hasAttribute(atts, "hidden"));
  out.wordsHidden = hidesWords(style, name) || isZeroHeightSpacerParagraph(name, inlineStyle);
  memo.entries[memo.next] = {key, out};
  memo.next = static_cast<uint8_t>((memo.next + 1) % memo.entries.size());
  return out;
}

void ChapterHtmlSlimParser::measureTable() {
  if (sourceAhead_ == nullptr) return;
  constexpr size_t kPiece = 512;
  // Gone again at the end: the build's lent region where it has the room, else the heap.
  std::unique_ptr<uint8_t[]> onHeap;
  uint8_t* memory = nullptr;
  BuildArena::Block block;
  if (buildArena_ != nullptr) block = buildArena_->reserveBlock();
  const auto claim = [&](const bool styled) {
    const size_t bytes = TableColumnReader::stateBytes(styled) + kPiece;
    // Styles are resolved while the memory is held: below its floor the resolver skips rules, and the chapter would be
    // one without its styles. On top the strings of a lookup and the few styles a lent build keeps (elementStyle).
    const size_t left = styled ? cssParser->resolveHeapFloor() + 2048 : 0;
    if (buildArena_ != nullptr) memory = static_cast<uint8_t*>(buildArena_->alloc(bytes));
    if (memory == nullptr && heapHasBlockFor(bytes) && heapHasFree(bytes + left)) {
      onHeap = makeUniqueNoThrow<uint8_t[]>(bytes);
      memory = onHeap.get();
    }
    if (memory != nullptr) return true;
    if (styled) {
      LOG_INF("EHP", "No %u bytes to measure a table's columns by the book's CSS: by its tags",
              static_cast<unsigned>(bytes));
      currentTable->measuredByTags = true;
    } else {
      LOG_ERR("EHP", "No %u bytes to measure a table's columns: they are even", static_cast<unsigned>(bytes));
      tableRowDegradedAny_ = true;
    }
    return false;
  };
  // In a build that reads no CSS, or without the room to read attributes, the tags alone tell which words are bold.
  const bool styled = cssParser != nullptr && claim(true);
  if (styled || claim(false)) {
    // The table's elements before the layout comes to them: the ancestors they leave in the slots below the table's are
    // written over as it does.
    struct Styles final : CellStyles {
      ChapterHtmlSlimParser& parser;
      CellStyleMemo memo;
      explicit Styles(ChapterHtmlSlimParser& parser) : parser(parser) {}
      Style styleOf(const char* name, const char** atts, const int level) override {
        return parser.cellStyleBelow(name, atts, level, memo);
      }
    } styles(*this);
    const auto marks = vertical_ ? std::optional<ColumnMarks>(typography_.columnMarks) : std::nullopt;
    const uint8_t codePad = codeStyle_ && !vertical_ ? ParsedText::kCodePad : 0;
    TableColumnReader reader(renderer, fontId, marks, codePad, currentTable->contentWidth, effectiveBold,
                             styled ? &styles : nullptr, bionicReadingEnabled, typography_.cjkLatinGap, textSpacing_);
    uint8_t* const piece = memory + TableColumnReader::stateBytes(styled);
    [[maybe_unused]] const uint32_t startedMs = millis();
    const uint32_t from = saxParser_.elementStart();
    uint32_t at = from;
    bool more = reader.begin(memory, (saxParser_.truncationFlags() & SaxParser::kMarkupRepaired) != 0);
    while (more) {
      const int got = sourceAhead_->read(at, piece, kPiece);
      if (got < 0) {
        LOG_ERR("EHP", "A table cannot be read on to measure its columns");
        tableRowDegradedAny_ = true;
      }
      if (got <= 0) break;  // the rows read so far count
      at += static_cast<uint32_t>(got);
      more = reader.feed(piece, static_cast<size_t>(got));
    }
    if (reader.needs().columns > 0) {
      currentTable->measured = divideTableWidth(reader.needs(), currentTable->contentWidth);
      currentTable->measuredCols = reader.needs().columns;
    }
    LOG_DBG("EHP", "Table of %u columns measured%s: %u bytes read ahead in %u ms", currentTable->measuredCols,
            styled ? " by the book's CSS" : "", static_cast<unsigned>(at - from),
            static_cast<unsigned>(millis() - startedMs));
    if (!sourceAhead_->resume()) {
      LOG_ERR("EHP", "The chapter cannot be read on after a table's columns were measured");
      streamFailed = true;
      saxParser_.stop();
    }
  }
  if (block.valid() && !buildArena_->release(block)) {
    LOG_ERR("EHP", "The block a table was measured in could not be released (out of order); region stays claimed");
  }
}

bool ChapterHtmlSlimParser::layoutTableRow(BufferedTableRow& bufRow, const uint8_t columnCount, LayoutRow& out) {
  // Every row is laid out on the same `columnCount` grid, its columns as wide as they are drawn; a colspan cell simply
  // covers `colSpan` of them.
  const TableColumnWidths& widths = currentTable->widths;

  // Cap an in-cell graphic so it never alone overflows the viewport (which would force the
  // paragraph fallback).
  const uint16_t cellImageMaxHeight = static_cast<uint16_t>(
      std::min<int>(MAX_CELL_IMAGE_HEIGHT, std::max<int>(1, viewportHeight - 2 * TABLE_CELL_PADDING)));
  const uint16_t lineHeight = cellLineHeight();

  out.cells.clear();
  out.isHeaderRow = bufRow.isHeaderRow;
  out.renderCols = columnCount;
  // Spans sum to columnCount, so that is the padded upper bound: at most MAX_TABLE_COLS cells, asked of the heap. A
  // refusal is the paragraph exit, like any other row that cannot be laid out as a grid row.
  bool cellsRefused = false;
#ifdef TABLE_CELL_FAULT_INJECTION
  cellsRefused = tableGrowthFault(layoutCellsLeft());
#endif
  if (!cellsRefused) cellsRefused = !heapReserveFor(out.cells, columnCount);
  if (cellsRefused) {
    LOG_DBG("EHP", "No heap for a row's %u laid-out cells - falling back to paragraphs",
            static_cast<unsigned>(columnCount));
    tableRowDegradedAny_ = true;  // for want of heap, as in commitPendingRow; so are the three below
    return false;
  }
  // The table's first grid row reserves the shared line scratch; later rows find it in place. A refusal sends the row
  // out as paragraphs, like any other grid row that cannot be laid out. Cleared on every way out of this function: a
  // line left in it would outlive the arena block the caller releases.
  bool scratchRefused = false;
  if (cellLineScratch_.capacity() < MAX_CELL_LINES) {
#ifdef TABLE_CELL_FAULT_INJECTION
    if (cellLineScratchLeft() != SIZE_MAX) {
      if (cellLineScratchLeft() == 0) {
        scratchRefused = true;
      } else {
        --cellLineScratchLeft();
      }
    }
#endif
    if (!scratchRefused) scratchRefused = !heapReserveFor(cellLineScratch_, MAX_CELL_LINES);
  }
  if (scratchRefused) {
    LOG_DBG("EHP", "No heap for the cell line scratch (%u B) — falling back to paragraphs",
            static_cast<unsigned>(MAX_CELL_LINES * sizeof(std::unique_ptr<TextBlock>)));
    tableRowDegradedAny_ = true;
    return false;
  }
  struct ScratchGuard {
    std::vector<std::unique_ptr<TextBlock>>& v;
    ~ScratchGuard() { v.clear(); }
  } scratchGuard{cellLineScratch_};
  uint16_t maxContentHeight = 0;  // tallest cell's text + images, in pixels
  uint8_t col = 0;                // first grid column of the cell being laid out

  for (auto& bufCell : bufRow.cells) {
    TableCell cell;
    cell.isHeader = bufCell.isHeader;
    // A row whose spans overrun the grid cannot be represented; effectiveCols feeds columnCount,
    // so this only fires on a malformed row that changed shape after the count was taken.
    const uint8_t span = bufCell.colSpan ? bufCell.colSpan : 1;
    if (col + span > columnCount) {
      LOG_DBG("EHP", "Table row spans past its %u columns — falling back to paragraphs",
              static_cast<unsigned>(columnCount));
      return false;
    }
    cell.colSpan = span;
    const auto renderColWidth =
        static_cast<uint16_t>(std::accumulate(widths.begin() + col, widths.begin() + col + span, 0));
    const uint16_t renderInnerWidth =
        (renderColWidth > 2 * TABLE_CELL_PADDING) ? static_cast<uint16_t>(renderColWidth - 2 * TABLE_CELL_PADDING) : 0;
    const uint16_t cellImageMaxWidth =
        (renderInnerWidth > 0) ? renderInnerWidth : static_cast<uint16_t>(MIN_COL_INNER_WIDTH);
    col = static_cast<uint8_t>(col + span);

    if (bufCell.text && !bufCell.text->isEmpty()) {
      // Count past the cap rather than stopping at it: the overflow itself is the signal, and
      // the grid cannot represent this cell either way.
      // One capture only: a second would take the std::function past its in-place storage, a heap block per cell.
      struct LineSink {
        std::vector<std::unique_ptr<TextBlock>>* lines;
        size_t produced;
      } sink{&cellLineScratch_, 0};
      // Line bytes, and their objects (lineObjectKeepFree), from the lent region on an arena build. No page-fit hook:
      // the row is placed as a whole by the caller, inside a block it commits or releases (see the row emission); a
      // released row's lines are gone by then (lr.cells, and cellLineScratch_ cleared on every return here).
      bufCell.text->setLineArena(buildArena_, lineRoom());
      bufCell.text->setWordCache(&wordCache_);
      bufCell.text->setBeforeLineHook(nullptr);
      bufCell.text->setGridCell(true);
      resolveBackupFont(*bufCell.text);
      const bool laidOut = bufCell.text->layoutAndExtractLines(
          renderer, fontId, renderInnerWidth,
          [&sink](std::unique_ptr<TextBlock> tb, bool, bool) {
            ++sink.produced;
            // Stop collecting past the cap: the cell is going to the paragraph fallback anyway,
            // and a cell that needs 139 lines would otherwise build 139 TextBlocks to throw away.
            // The scratch holds MAX_CELL_LINES, so this push never reallocates.
            if (sink.lines->size() < MAX_CELL_LINES) {
              sink.lines->push_back(std::move(tb));
            }
            return ParsedText::LineProcessResult::Accepted;
          },
          /*includeLastLine=*/true, /*blockStartY=*/0, /*lineHeight=*/0, /*preserveSource=*/true);
      if (!laidOut) {
        tableRowDegradedAny_ = true;
        return false;
      }
      // A cell that lays out to more lines than the grid can carry used to be TRUNCATED here --
      // silently, with no log and no fallback, so the tail of the cell was simply deleted from
      // the book. Measured on alice-illustrated: 189 words lost from one cell. Fall back to
      // paragraphs instead, which is what the colspan check above already does for a table the
      // grid cannot represent.
      //
      // This only works because of the preserveSource argument above. Without it the layout call
      // that DETECTS the overflow also erases the words it laid out, so the caller's fallback
      // would find this cell -- and every cell laid out before it -- already empty, and would
      // emit nothing at all. Nothing has been written to a page from here, so bailing is clean.
      if (sink.produced > MAX_CELL_LINES) {
        LOG_DBG("EHP", "Table cell needs %u lines (max %u) — falling back to paragraphs",
                static_cast<unsigned>(sink.produced), static_cast<unsigned>(MAX_CELL_LINES));
        return false;
      }
      // The cell's line list at its exact size, in one allocation; the pointers move out of the scratch.
      if (!cellLineScratch_.empty()) {
        bool refused = !heapReserveFor(cell.lines, cellLineScratch_.size());
#ifdef TABLE_CELL_FAULT_INJECTION
        if (cellLinesLeft() != SIZE_MAX) {
          if (cellLinesLeft() == 0) {
            refused = true;
          } else {
            --cellLinesLeft();
          }
        }
        if (!refused) ++cellLinesAllocated();
#endif
        if (refused) {
          LOG_DBG("EHP", "No heap for a cell's %u lines — falling back to paragraphs",
                  static_cast<unsigned>(cellLineScratch_.size()));
          tableRowDegradedAny_ = true;
          return false;
        }
        for (auto& line : cellLineScratch_) cell.lines.push_back(std::move(line));
        cellLineScratch_.clear();
      }
    }

    if (!bufCell.pictures.empty()) {
      if (!heapReserveFor(cell.images, bufCell.pictures.size())) {
        LOG_DBG("EHP", "No heap for a cell's %u images — falling back to paragraphs",
                static_cast<unsigned>(bufCell.pictures.size()));
        tableRowDegradedAny_ = true;
        return false;
      }
      for (const CellPicture& picture : bufCell.pictures) {
        auto image = buildImage(picture, cellImageMaxWidth, cellImageMaxHeight);
        if (image) cell.images.push_back(std::move(image));
      }
    }

    for (const auto& cellLine : cell.lines) {
      // A column of a vertical page's table. Set here, not in the layout callback above: one more capture would take
      // that std::function past its in-place storage, a heap block per cell.
      cellLine->setVertical(vertical_);
      cellLine->setColumnMarks(vertical_ ? typography_.columnMarks : ColumnMarks::Standard);
    }
    const int contentHeight = PageTableFragment::cellContentHeight(renderer, cell, fontId, lineHeight);
    // A cell taller than the whole viewport can never be a grid row on any device, so the
    // fragment packer would emit a row that cannot be displayed. Adopted from CrossInk,
    // which guards this case and we did not. A bordered table has a line above the row and one below it.
    const int borderLines = currentTable->packer.hasBorder ? 2 : 0;
    if (nextPageTop() + contentHeight + 2 * TABLE_CELL_PADDING + borderLines > viewportHeight) {
      LOG_DBG("EHP", "Table cell is %u px, taller than the %u px viewport — falling back to paragraphs",
              static_cast<unsigned>(contentHeight), static_cast<unsigned>(viewportHeight));
      return false;
    }
    if (contentHeight > maxContentHeight) maxContentHeight = static_cast<uint16_t>(contentHeight);
    out.cells.push_back(std::move(cell));
  }

  // Pad a short row out to the full grid so the renderer's spans always sum to columnCount.
  while (col < columnCount) {
    out.cells.emplace_back();
    ++col;
  }
  // The grid is placed left to right; a right-to-left row reads its first cell on the right (padding cells, which
  // follow the last, land on the left).
  if (currentTable->rtl) std::reverse(out.cells.begin(), out.cells.end());

  if (maxContentHeight == 0) maxContentHeight = lineHeight;
  out.height = static_cast<uint16_t>(maxContentHeight + 2 * TABLE_CELL_PADDING);
  return true;
}

uint16_t ChapterHtmlSlimParser::cellLineHeight() const {
  return static_cast<uint16_t>(lineCompression.apply(renderer.getLineHeight(fontId)));
}

void ChapterHtmlSlimParser::noteTablePart(const char* name) {
  if (static_cast<unsigned>(depth) >= 64) return;
  const uint64_t bit = uint64_t{1} << depth;
  tableParts_ = holdsTableParts(name) ? tableParts_ | bit : tableParts_ & ~bit;
}

bool ChapterHtmlSlimParser::betweenTableParts() const {
  const unsigned element = static_cast<unsigned>(depth) - 1;
  return element < 64 && ((tableParts_ >> element) & 1) != 0;
}

bool ChapterHtmlSlimParser::placeWaitingRows() {
  if (!tableRowsWait()) return true;
  // Rows without a word stand before the text that follows them. The count is past that text already.
  uint32_t next = placementOffset();
  if (currentTextBlock) {
    if (const auto first = currentTextBlock->firstWordVisibleOffset()) next = std::min(next, *first);
  }
  if (partWordHasText()) next = std::min(next, partWordVisibleOffset_);
  const PinnedPlacement beforeNext(*this, next);
  flushTableFragment(currentTable->packer);
  return !streamFailed && !layoutFailed;
}

bool ChapterHtmlSlimParser::layOutTextAboveRow() {
  if (currentTextBlock && !currentTextBlock->isEmpty()) {
    // The row's links are read already, and wait for the row.
    const size_t openCellsLinks = laterCellsLinks_;
    for (const auto& cell : currentTable->pendingRow.cells) laterCellsLinks_ += cell.links;
    makePages();
    laterCellsLinks_ = openCellsLinks;
    // It keeps the block it drained, as the <table> handler does: what comes after the row, or the row itself where it
    // is set as paragraphs, merges into it and takes none of that text's size, alignment or indent.
    clearSpentBlockHeadingStyle();
    clearSpentBlockStyle(currentTable->tagDepth);
  }
  // Nor does the row stand beside a picture that floats there.
  if (!tableRowsWait()) moveBelowFloats();
  return !streamFailed && !layoutFailed;
}

void ChapterHtmlSlimParser::flushTableFragment(TableFragmentPacker& packer) {
  if (packer.rows.empty()) return;

  // When bordered: outer drawRect covers top+bottom; inter-row separators (+1 per row) are already
  // in packer.height; add 1 for the bottom border. When borderless: packer.height is exact.
  const uint16_t fragTotalHeight =
      packer.hasBorder ? static_cast<uint16_t>(packer.height + 1) : static_cast<uint16_t>(packer.height);

  if (needsNextPage(fragTotalHeight, viewportHeight)) {
    if (buildArena_ != nullptr) {
      // The rows were laid out in this page's block, which emitPage() rewinds: the packer's test said they fit.
      packer.reset();
      stopOnLinesPastTheirPage("a table fragment");
      return;
    }
    emitPage(PageEnd::Full);
    if (!currentPage) return;  // no heap for the next page: emitPage stopped the build
  }

  std::unique_ptr<PageTableFragment> fragment;
#ifdef TABLE_CELL_FAULT_INJECTION
  if (!tableGrowthFault(fragmentAllocLeft()))
#endif
  {
    fragment = makeUniqueNoThrow<PageTableFragment>(
        packer.cols, packer.widths, packer.totalWidth, fragTotalHeight, cellLineHeight(), std::move(packer.rows),
        /*xPos=*/packer.xInset,
        /*yPos=*/static_cast<int16_t>(currentPageNextY), packer.hasBorder, packer.rtl);
  }
  if (!fragment) {
    // The rows are packed text the section has no other copy of: stop the build, which marks the section truncated,
    // rather than drop them and go on as if the table had been laid out.
    stopForHeap("a table fragment", sizeof(PageTableFragment));
    return;
  }
  noteElementOnPage(packer.firstVisibleOffset != UINT32_MAX ? packer.firstVisibleOffset : placementOffset());
  if (!addPageElement(std::move(fragment))) return;
  textLaidOutTo_ = std::max(textLaidOutTo_, packer.textTo);
  currentPageNextY += fragTotalHeight;
  lastBlockMarginBottom = 0;
  noteBoxContent(currentPageNextY);
  packer.reset();
}

bool ChapterHtmlSlimParser::layOutCellText(ParsedText& text, const bool includeLastLine) {
  // Guard here rather than once per table: in streaming mode this is the only gate the
  // cells pass through, and layoutAndExtractLines below is the allocation that fails.
  if (!ensureHeapForTextLayout("table cell paragraph", &text)) return false;
  // Set across the page, a cell is in no column to be aligned in: a figure would stand far from what it is about.
  clearAlignment(text.getBlockStyle());
  // A paragraph's first part starts a block, which lays out what the page's block holds and settles a waiting anchor.
  // A later part goes on in it: the count of its lines' tokens runs on, for the footnote links it holds.
  if (!text.isContinuation()) {
    auto cellBlockStyle = BlockStyle();
    cellBlockStyle.textAlignDefined = true;
    cellBlockStyle.alignment = (paragraphAlignment == static_cast<uint8_t>(CssTextAlign::None))
                                   ? CssTextAlign::Justify
                                   : static_cast<CssTextAlign>(paragraphAlignment);
    startNewTextBlock(cellBlockStyle);
  }
  // Laid out as page paragraphs now, so wired as page paragraphs. layoutTableRow left this text
  // wired for a grid row: lines in the arena with NO page-fit hook, the row being placed whole
  // inside a block of its own. Kept like that here, a line that did not fit was materialised in
  // the current page's block BEFORE addLineToPage emitted that page -- and the emit rewound the
  // block under it. The line went on to the next page pointing at reclaimed bytes, the lines
  // after it overwrote them, and the page was written with a corrupt TextBlock ("corrupt word
  // offset", the page unreadable even after a rebuild). Seen on an X3 in Alice's chapter 2,
  // where a cell holding a tall picture fell back to paragraphs. Arena builds only.
  wireParagraphLines(text);
  setUpPageText(text);
  resolveBackupFont(text);
  cellBeingPlaced_ = &text;
  const bool laidOut = text.layoutAndExtractLines(
      renderer, fontId, viewportWidth,
      [this, &text](std::unique_ptr<TextBlock> tb, bool lineEndsWithHyphen, bool suppressRetry) {
        return addLineToPage(std::move(tb), lineEndsWithHyphen, suppressRetry, text.lastLineVisibleOffset(),
                             text.lastLineNextOffset(), text.lastLineTextEnd(), text.lastLineTokenCount());
      },
      includeLastLine);
  cellBeingPlaced_ = nullptr;
  if (!laidOut) stopForHeap("a table cell's line", sizeof(TextBlock));
  return laidOut;
}

bool ChapterHtmlSlimParser::paragraphCellOpen() const {
  return currentTableCell != nullptr && currentTableCell->text && currentTable &&
         (currentTableCell->streamed || currentTable->degraded || currentTable->rowDegraded);
}

void ChapterHtmlSlimParser::breakCellLine(const TokenBoundary::LineStart start) {
  if (!currentTableCell || !currentTableCell->text) return;
  dropHeldBidiControls();
  endCjkSegment();
  flushedWordTarget_ = nullptr;
  nextWordContinues = false;
  if (rubyDepth_ >= 0) rubyGroupStart_ = kNoRubyGroup;  // a base stands over no two lines
  currentTableCell->text->breakLine(start);
  reopenBidiEdges();
}

bool ChapterHtmlSlimParser::endCellParagraph() {
  if (paragraphCellOpen() && !layOutParagraphCell(/*whole=*/true)) return false;
  breakCellLine(TokenBoundary::LineStart::Paragraph);
  return true;
}

bool ChapterHtmlSlimParser::layOutParagraphCell(const bool whole) {
  BufferedTableCell& cell = *currentTableCell;
  ParsedText& text = *cell.text;
  if (whole) settleMarksOfCell();
  if (text.isEmpty()) {
    // A chapter laid out from the middle of the cell (settleResume) takes it for the rest of a paragraph.
    if (whole) text.startParagraph();
    return true;
  }
  // The bases waiting for their reading are the text's last tokens: the ones in the line that is kept stay the start
  // of their group (splitLongBlock).
  size_t pendingBases = kNoRubyGroup;
  if (rubyDepth_ >= 0) {
    if (!whole && rubyGroupStart_ <= text.size()) pendingBases = text.size() - rubyGroupStart_;
    rubyGroupStart_ = kNoRubyGroup;
    if (pendingBases != kNoRubyGroup) text.keepUnmergedFrom(text.size() - pendingBases);
  }
  if (!layOutCellText(text, /*includeLastLine=*/whole)) return false;
  if (pendingBases <= text.size()) rubyGroupStart_ = text.size() - pendingBases;
  cell.splitTextBytes = 0;
  if (whole) {
    // The next paragraph's, in the cell's direction; the text keeps the capacity its words grew it to.
    const BlockStyle style = text.getBlockStyle();
    text.reset(style);
    cell.splitKept = 0;
  } else {
    cell.splitKept = static_cast<uint16_t>(std::min<size_t>(text.size(), UINT16_MAX));
  }
  text.setSplitCapacity(splitThresholdAfter(cell.splitKept) + 1);
  return true;
}

// Greedily pack laid-out rows into fragments, page-breaking between fragments. A row whose
// renderCols differs from the pending fragment flushes it first, since each PageTableFragment
// carries a single fixed column count.
bool ChapterHtmlSlimParser::emitCellAsParagraph(BufferedTableCell& cell, const bool emitImage) {
  // The cell's ParsedText is released before returning either way: this is the one place
  // that consumes a buffered cell, and holding it past layout is what made the fallback
  // path peak at buffer + emit simultaneously.
  std::unique_ptr<ParsedText> text = std::move(cell.text);

  const size_t linksBefore = pendingFootnotes.size();
  if (text && !text->isEmpty() && !layOutCellText(*text, /*includeLastLine=*/true)) {
    return false;  // parse already stopped; cell text freed on return
  }
  text.reset();  // free the words before the image decode below needs contiguous heap
  if (currentPage) placeFootnotes(kLinkOfPicture - 1);
  // What is left waits for the cell's pictures.
  cell.links -= std::min<size_t>(cell.links, linksBefore - pendingFootnotes.size());

  // degradeRow() emits images in a second pass (emitRowImagesAsBlocks) to keep all of the row's
  // text above all of its images, matching the historical fallback order. A cell closed while
  // already degraded has no second pass, so it emits its images inline here.
  if (emitImage) {
    placePicturesAsBlocks(cell.pictures);
    placeLeftoverFootnotes();
  }
  return true;
}

bool ChapterHtmlSlimParser::emitRowAsParagraphs(BufferedTableRow& row) {
  // Emit each cell as a sequential paragraph (content-preserving fallback).
  // Each cell's ParsedText is released as it is laid out (see emitCellAsParagraph), so the
  // buffer shrinks while the emit grows instead of both peaking together. The cell shells stay
  // until emitRowImagesAsBlocks has run — it still needs the pictures — and are dropped by the caller.
  const size_t openCellsLinks = laterCellsLinks_;
  for (const auto& cell : row.cells) laterCellsLinks_ += cell.links;
  for (auto& cell : row.cells) {
    laterCellsLinks_ -= cell.links;
    if (!emitCellAsParagraph(cell, /*emitImage=*/false)) {
      // Heap guard stopped the parse. Drop the remaining buffered text now rather than holding it
      // until the row is destroyed; nothing further will be laid out.
      for (auto& c : row.cells) c.text.reset();
      laterCellsLinks_ = openCellsLinks;
      return false;
    }
  }
  return true;
}
