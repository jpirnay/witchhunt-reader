#include <strings.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <new>
#include <type_traits>

#include "SaxParser/HtmlEntities.h"
#include "SaxParser/SaxParser.h"
#include "yxml.h"

// ---------------------------------------------------------------------------
// Capacity constants — all fixed, no heap allocation after init().
//
// Derived from measured maximums across 57 real epub files (2326 XML files):
//
//   kStackSize    yxml internal name stack (element path + attr/PI name).
//                 Holds NUL-separated element path. kMaxDepth(64) ×
//                 kElemNameLen(32) = 2048 B worst case; 2048 is exact fit.
//   kElemNameLen  longest seen: "enc:EncryptionMethod" = 20,
//                 "preserveAspectRatio" = 19 → 32 (1.6× headroom)
//   kAttrPoolLen  the values of one tag share this, each with its NUL. Ordinary ones take
//                 a few dozen bytes; the longest consumed ones are file names, which a
//                 book writes percent-encoded: 6 bytes a Cyrillic letter, 9 a Chinese
//                 character. With a slot of 384 bytes each, a chapter file named with 42
//                 Chinese characters was not found, and did not open.
//   kAttrValueMax a name of 255 such characters, for the attributes that hold an address
//                 (holdsAddress()). It takes more than kAttrValueShare only while
//                 kAttrPoolReserve stays free for the attributes after it.
//   kAttrValueShare  any other value: inline style="...", class, srcset, Calibre's JSON.
//                 The callers copy these into strings and keep some for a whole chapter
//                 (ChapterHtmlSlimParser's style memos), so this bounds those as well.
//                 Past its limit a value is cut and flagged (kTruncAttrValue).
//   kMaxAttrs     corpus max was 8 (alice-illustrated content.opf), but that
//                 corpus under-samples attribute-heavy content HTML: a single
//                 <td>/<a>/<span> can carry class+style+id+colspan+rowspan+
//                 role+aria-*+epub:type, and ChapterHtmlSlimParser *consumes*
//                 id/class/style/colspan/epub:type — dropping the 9th+ attr
//                 silently drifts anchors, table layout and styling.
//                 Excess attrs are dropped and flagged (kTruncMaxAttrs). data-*
//                 attributes, which pages saved from the web carry by the dozen and
//                 nothing here reads, take no place and are not reported. Whoever
//                 wants one (the real target of a javascript: link can stand in one)
//                 has to let that name through in AttrTable::begin().
//   kMaxDepth     max seen: 48 (deeply nested HTML in Manticore ACTD_split).
//                 ChapterHtmlSlimParser feeds content HTML through SaxParser,
//                 so this bound applies. 64 gives 1.3× headroom.
//   kCharBufLen   text nodes up to 8730 chars seen (content.opf long
//                 description), but charCb flushes mid-node when full so
//                 callers already handle fragmented delivery. 256 batches
//                 most structural nodes in one call.
//
// RAM note: SaxParserImpl is heap-allocated once per parse and freed at reset().
// The attr table dominates: about 5 KB. For chapter parsing this lands while the secondary
// framebuffer is released (~52 KB headroom), so it does not tighten the hot path.
// The table sits in the same allocation, after SaxParserImpl; Profile::Lean leaves it
// out (stateBytes(Lean) = sizeof(SaxParserImpl)) for callers that never read attributes.
// ---------------------------------------------------------------------------
static constexpr size_t kStackSize = 2048;
static constexpr size_t kElemNameLen = 32;
static constexpr size_t kMaxAttrs = 16;
static constexpr size_t kAttrPoolLen = 4480;
static constexpr size_t kAttrValueMax = 255 * 9;
static constexpr size_t kAttrValueShare = 383;
static constexpr size_t kAttrPoolReserve = 4 * (kAttrValueShare + 1);
static constexpr size_t kMaxDepth = 64;
static constexpr size_t kCharBufLen = 256;

// ---------------------------------------------------------------------------
// Internal state — entirely stack/struct allocated, zero heap after new.
// ---------------------------------------------------------------------------
// The attributes whose value names a file or an address, as those who parse with this ask for them.
static bool holdsAddress(const char* const name) {
  static constexpr const char* const kNames[] = {"src", "href", "xlink:href", "full-path", "URI", "template"};
  return std::any_of(std::begin(kNames), std::end(kNames), [name](const char* n) { return strcmp(n, name) == 0; });
}

// The attributes of the start tag being read.
struct AttrTable {
  struct Slot {
    char name[kElemNameLen];
    uint16_t value;  // where it starts in `values`
  };
  Slot slots[kMaxAttrs];
  char values[kAttrPoolLen];
  uint16_t count = 0;
  uint16_t used = 0;   // of `values`, by the attributes read whole
  uint16_t end = 0;    // the value being read ends here, with its NUL
  uint16_t limit = 0;  // as far as `end` may go
  uint16_t held = 0;   // `end` where the value came to its first '>' (SaxParserImpl::heldAt), if it is kept
  bool open = false;   // the attribute being read is kept

  void clear() {
    count = 0;
    used = 0;
    open = false;
  }

  // Both return the SaxParser::TruncationFlag of what was cut, or 0.
  uint32_t begin(const char* const name) {
    open = false;
    if (strncmp(name, "data-", 5) == 0) return 0;
    if (count == kMaxAttrs) return SaxParser::kTruncMaxAttrs;
    open = true;
    Slot& slot = slots[count];
    strncpy(slot.name, name, kElemNameLen - 1);
    slot.name[kElemNameLen - 1] = '\0';
    slot.value = used;
    end = used;
    values[end] = '\0';
    // One byte stays for the NUL of this value and of each that may still come.
    const size_t left = kAttrPoolLen - used - (kMaxAttrs - count);
    const size_t beyondReserve = holdsAddress(name) && left > kAttrPoolReserve ? left - kAttrPoolReserve : 0;
    limit =
        static_cast<uint16_t>(end + std::min(left, std::max(kAttrValueShare, std::min(kAttrValueMax, beyondReserve))));
    return strlen(name) > kElemNameLen - 1 ? SaxParser::kTruncAttrName : 0;
  }

  uint32_t append(const void* const bytes, const size_t len) {
    if (!open) return 0;
    const size_t take = std::min<size_t>(len, limit - end);
    memcpy(values + end, bytes, take);
    end = static_cast<uint16_t>(end + take);
    values[end] = '\0';
    return take < len ? SaxParser::kTruncAttrValue : 0;
  }

  void finish() {
    if (!open) return;
    used = static_cast<uint16_t>(end + 1);
    ++count;
    open = false;
  }

  // The value being read, without the '/' it ends in.
  void dropSlash() {
    if (open && end > slots[count].value && values[end - 1] == '/') values[--end] = '\0';
  }

  static constexpr uint16_t kNotKept = UINT16_MAX;
  void hold() { held = open ? end : kNotKept; }
  // The value that came to hold(), being read or the last one read, ends there.
  void endAtHeld(const bool slash) {
    if (held == kNotKept) return;
    end = held;
    values[end] = '\0';
    if (open) {
      if (slash) dropSlash();
      return;
    }
    open = true;
    --count;
    if (slash) dropSlash();
    finish();
  }
};
static_assert(kAttrPoolLen <= UINT16_MAX, "the pool is addressed with 16 bits");
static_assert(kMaxDepth <= UINT8_MAX, "the depth is counted in 8 bits");

struct SaxParserImpl {
  yxml_t x;
  unsigned char yxmlStack[kStackSize];

  SaxStartCb startCb = nullptr;
  SaxEndCb endCb = nullptr;
  SaxCharCb charCb = nullptr;
  SaxDefaultCb defaultCb = nullptr;
  SaxReferenceCb referenceCb = nullptr;  // with these two the source is reported: see SaxParser::reportSource()
  SaxBreakCb breakCb = nullptr;
  void* userData = nullptr;

  // Character-data accumulation; flushed before every start/end event and at
  // the end of each text node (ELEMEND).
  char charBuf[kCharBufLen];
  uint16_t charLen = 0;

  // Opening-tag accumulation: collected between ELEMSTART and the first
  // non-ATTR token, then fired as a single startCb call. `attrs` is the table
  // placed after this struct in the same allocation (Profile::Full), or null
  // (Profile::Lean: attributes are parsed by yxml but not kept).
  char pendingElem[kElemNameLen];  // element name waiting to be fired
  bool inOpeningTag = false;
  AttrTable* attrs = nullptr;

  // Source positions for elementStart(), in the bytes feed() was given: those of the calls before this one, the last
  // '<' read, and the '<' of the element waiting in pendingElem.
  uint32_t sourceBase = 0;
  uint32_t lastTagOpen = 0;
  uint32_t pendingElemStart = 0;
  // For reportSource(): the byte behind the last '\r' of a text. A '\n' there is the other half of that line end.
  uint32_t textAfterCr = UINT32_MAX;

  // Element-name stack for end-tag callbacks (yxml's x.elem points to the
  // parent at ELEMEND time, not the element just closed).
  char elemStack[kMaxDepth][kElemNameLen];
  uint8_t elemDepth = 0;
  // Elements opened past kMaxDepth. They are not reported at all (no startCb, and their ELEMEND
  // fires no endCb), so the reported tree is the document flattened at kMaxDepth. Before this
  // the push was skipped but the callbacks still fired: every later endCb then named the wrong
  // element (the stack had shifted) and the last (depth - kMaxDepth) closes got no endCb at all
  // (memory audit 2026-09, F5).
  size_t overflowDepth = 0;

  // Open-element count and root-closed latch, for the trailing-data tolerance in
  // dispatchToken(). Deliberately NOT elemDepth: that one stops growing at
  // kMaxDepth (the name stack is fixed-capacity) while still counting every
  // close, so an over-deep document would drive it to zero -- and latch the root
  // as closed -- with real elements still open. This counter has no capacity.
  size_t openElems = 0;
  bool rootClosed = false;
  bool pastRoot = false;  // it was once: an HTML document goes on behind it

  // Running byte offset (updated once per yxml_parse call).
  uint32_t byteOffset = 0;

  // Bitmask of SaxParser::TruncationFlag values — records which fixed-capacity
  // limits were hit (and silently truncated) over the lifetime of the parse.
  uint32_t truncFlags = 0;

  // Holds back an '&' and the name behind it until ';' or a byte that is in no name: see takeReference in feed().
  // Longest standard HTML entity name is ~8 chars; 24 bytes covers all cases.
  char entityBuf[24];
  uint8_t entityLen = 0;  // 0 = not accumulating

  // Void-element pre-processor: tracks raw start-tag bytes independently of
  // yxml's own token stream so an HTML-style unclosed void tag (<br>, <hr>, ...)
  // can be turned into a self-closing one (<br/>) before yxml ever sees it.
  enum class TagScan : uint8_t {
    kNone,         // not inside a tag
    kPendingKind,  // just saw '<', deciding what kind of tag this is
    kName,         // accumulating the start-tag name
    kBody,         // past the name, watching for the terminating '>'
  };
  TagScan tagScan = TagScan::kNone;
  char tagNameBuf[kElemNameLen];
  uint8_t tagNameLen = 0;
  bool tagIsVoid = false;
  char tagQuote = 0;          // 0, '\'' or '"' — attribute value quote currently open
  bool tagPrevSlash = false;  // last unquoted body byte was '/' (already self-closing)
  // Opt-in (see SaxParser::init): repair is for HTML-flavored documents only.
  // Strict-XML documents (EPUB3 OPF) pair <meta>...</meta> and must not be touched.
  bool voidRepairEnabled = false;
  bool stopsAtErrors = false;  // Errors::Stop
  uint8_t strayBytes = 0;      // left out before the root
  uint8_t bareAttrs = 0;       // of the start tag being read, those without a value
  bool endedLast = false;      // an element ended, and no text came after it: see endsWhole()

  // A quoted value with a '>' in it may be one whose closing quote was left out: then the tag ended at that '>', and
  // the rest is text. Which it is shows only behind it (see endTagAtHeld() in feed()), so the value's bytes from there
  // on are kept as well, in the part of yxmlStack that is free while a value is read.
  uint16_t heldAt = 0;  // in yxmlStack; 0: none
  uint16_t heldLen = 0;
  bool heldShort : 1 = false;   // there was no room for all of it
  bool heldSlash : 1 = false;   // the '>' came behind a '/'
  bool valueHasLt : 1 = false;  // a '<' came before any '>': the value holds markup, and its quotes are right
  char valueLast = 0;           // the value's last byte

  // Explicit-end-tag suppression, armed whenever a self-close is synthesized.
  //
  // Self-closing <meta ...> into <meta ... /> is only half the job: an XHTML
  // document may also carry the matching </meta>, which would then close an
  // element that is no longer open and abort the parse. So after synthesizing,
  // watch for that end tag and drop it if it comes.
  //
  // Buffered rather than decided byte-by-byte because the candidate can be
  // split across feed() chunks, and because a non-match must be replayed to
  // yxml intact — same shape as the entity pre-processor below.
  char voidCloseName[kElemNameLen] = {0};  // element just self-closed; "" = not armed
  char voidCloseBuf[kElemNameLen + 4];     // candidate "</name>" bytes seen so far
  uint8_t voidCloseLen = 0;                // 0 = armed but not yet buffering
};

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

// The character a numeric reference ("&#233;", "&#xE9;") stands for, as yxml takes it: its UTF-8 bytes, or the
// reference again where the character is ASCII and could be markup. False where it holds no number.
//
// yxml reads such references itself, but ends the parse at many good ones: more than seven characters, leading zeros
// included, and U+E000 to U+E7FD, where fonts keep signs of their own. And at those that are no character, which HTML
// shows as U+FFFD.
static bool readNumber(const char* ref, char (&out)[8]) {
  const char* s = ref + 2;  // past "&#"
  const uint32_t base = *s == 'x' || *s == 'X' ? 16 : 10;
  if (base == 16) ++s;
  if (*s == ';') return false;
  uint32_t code = 0;
  for (; *s != ';'; ++s) {
    const char lower = static_cast<char>(*s | 0x20);
    uint32_t digit = 0;
    if (*s >= '0' && *s <= '9') {
      digit = static_cast<uint32_t>(*s - '0');
    } else if (base == 16 && lower >= 'a' && lower <= 'f') {
      digit = static_cast<uint32_t>(lower - 'a' + 10);
    } else {
      return false;
    }
    code = std::min<uint32_t>(code * base + digit, 0x110000);  // past the last character: stays there
  }
  if (code == 0 || code > 0x10FFFF || (code >= 0xD800 && code < 0xE000)) code = 0xFFFD;
  code = characterOfNumber(code);
  if (code < 0x80) {
    snprintf(out, sizeof(out), "&#%u;", static_cast<unsigned>(code));
    return true;
  }
  size_t n = 0;
  if (code < 0x800) {
    out[n++] = static_cast<char>(0xC0 | (code >> 6));
  } else {
    if (code < 0x10000) {
      out[n++] = static_cast<char>(0xE0 | (code >> 12));
    } else {
      out[n++] = static_cast<char>(0xF0 | (code >> 18));
      out[n++] = static_cast<char>(0x80 | ((code >> 12) & 0x3F));
    }
    out[n++] = static_cast<char>(0x80 | ((code >> 6) & 0x3F));
  }
  out[n++] = static_cast<char>(0x80 | (code & 0x3F));
  out[n] = '\0';
  return true;
}

// HTML5 void elements — never carry content or a matching end tag. Compared
// case-insensitively since sloppy converters aren't consistent about case.
static bool isHtmlVoidElement(const char* name) {
  static const char* const kVoidElements[] = {"area",  "base", "br",   "col",   "embed",  "hr",    "img",
                                              "input", "link", "meta", "param", "source", "track", "wbr"};
  for (const char* v : kVoidElements) {
    const char* a = name;
    const char* b = v;
    while (*a && *b) {
      char ca = (*a >= 'A' && *a <= 'Z') ? static_cast<char>(*a + 32) : *a;
      if (ca != *b) break;
      ++a;
      ++b;
    }
    if (*a == '\0' && *b == '\0') return true;
  }
  return false;
}

// The bytes the void-tag scanner (SaxParser::feed) takes into a start tag's name.
static bool isTagNameByte(const uint8_t c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == ':';
}

// The bytes yxml takes into a name (yxml_isName): a name run can follow one.
static bool isYxmlNameByte(const uint8_t c) { return isTagNameByte(c) || c == '.' || c >= 0x80; }

// Whether the text that waits to be reported is white space only, or none.
static bool onlySpaceWaits(const SaxParserImpl* impl) {
  return std::all_of(impl->charBuf, impl->charBuf + impl->charLen,
                     [](const char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t'; });
}

static void flushChar(SaxParserImpl* impl) {
  // White space can be reported before the end is reached: a comment behind it does that with reportSource().
  if (impl->endedLast && !onlySpaceWaits(impl)) impl->endedLast = false;
  if (impl->charCb && impl->charLen > 0) {
    impl->charCb(impl->userData, impl->charBuf, static_cast<int>(impl->charLen));
  }
  impl->charLen = 0;
}

// Append a NUL-terminated string to charBuf, flushing when full.
static void appendChar(SaxParserImpl* impl, const char* s) {
  for (; *s; ++s) {
    if (impl->charLen == kCharBufLen) flushChar(impl);
    impl->charBuf[impl->charLen++] = *s;
  }
}

// The bytes of a value behind its first '>'.
static void keepHeld(SaxParserImpl* impl, const void* const bytes, const size_t len) {
  if (impl->heldAt == 0) return;
  const size_t at = impl->heldAt + impl->heldLen;
  const size_t take = std::min(len, kStackSize - at);
  memcpy(impl->yxmlStack + at, bytes, take);
  impl->heldLen = static_cast<uint16_t>(impl->heldLen + take);
  if (take < len) impl->heldShort = true;
}

static void fireStart(SaxParserImpl* impl) {
  // Push element name so ELEMEND knows what to report.
  if (impl->elemDepth < kMaxDepth) {
    strncpy(impl->elemStack[impl->elemDepth], impl->pendingElem, kElemNameLen - 1);
    impl->elemStack[impl->elemDepth][kElemNameLen - 1] = '\0';
    ++impl->elemDepth;
  } else {
    // Over-deep: not reported (see overflowDepth). Its character data still reaches the
    // deepest reported element through the normal charCb path.
    ++impl->overflowDepth;
    impl->truncFlags |= SaxParser::kTruncMaxDepth;
    impl->inOpeningTag = false;
    return;
  }

  if (impl->startCb) {
    // Build flat key/value pointer array on the stack.
    const char* atts[kMaxAttrs * 2 + 1];
    const size_t n = impl->attrs ? impl->attrs->count : 0;
    for (size_t i = 0; i < n; ++i) {
      atts[i * 2] = impl->attrs->slots[i].name;
      atts[i * 2 + 1] = impl->attrs->values + impl->attrs->slots[i].value;
    }
    atts[n * 2] = nullptr;
    impl->startCb(impl->userData, impl->pendingElem, atts);
  }

  impl->inOpeningTag = false;
}

// An element begins: its start is reported with the next token, when its attributes are read.
static void beginElement(SaxParserImpl* impl, const char* const name) {
  if (impl->inOpeningTag) fireStart(impl);
  flushChar(impl);
  ++impl->openElems;
  impl->rootClosed = false;  // another root, see placeElement()
  impl->endedLast = false;
  if (strlen(name) > kElemNameLen - 1) impl->truncFlags |= SaxParser::kTruncElemName;
  strncpy(impl->pendingElem, name, kElemNameLen - 1);
  impl->pendingElem[kElemNameLen - 1] = '\0';
  impl->pendingElemStart = impl->lastTagOpen;
  impl->bareAttrs = 0;
  if (impl->attrs) impl->attrs->clear();
  impl->inOpeningTag = true;
}

// The innermost open element ends. yxml has it off its stack already.
static void endElement(SaxParserImpl* impl) {
  if (impl->inOpeningTag) fireStart(impl);
  flushChar(impl);
  impl->endedLast = true;
  if (impl->overflowDepth > 0) {
    --impl->overflowDepth;  // its start was never reported; see fireStart
  } else {
    if (impl->endCb && impl->elemDepth > 0) {
      impl->endCb(impl->userData, impl->elemStack[impl->elemDepth - 1]);
    }
    if (impl->elemDepth > 0) --impl->elemDepth;
  }
  if (impl->openElems > 0 && --impl->openElems == 0) impl->rootClosed = impl->pastRoot = true;
}

static bool isOneOf(const char* const name, const std::initializer_list<const char*> names) {
  return std::any_of(names.begin(), names.end(), [name](const char* const n) { return strcmp(name, n) == 0; });
}

// Whether an end tag `name` has no say over the elements around `open`: a cell's text none over its table, an item's
// none over the list around its own. HTML draws the lines in the same places ("has an element in scope").
static bool endsNothingAround(const char* const open, const char* const name) {
  // A script can write tags. Where its own end tag was left out, that of the document's part ends it.
  if (isOneOf(open, {"script", "style"})) return !isOneOf(name, {"head", "body", "html"});
  if (isOneOf(name, {"table", "body", "html"})) return false;
  if (isOneOf(name, {"tr", "td", "th", "tbody", "thead", "tfoot"})) return strcmp(open, "table") == 0;
  if (strcmp(name, "li") == 0 && isOneOf(open, {"ul", "ol"})) return true;
  return isOneOf(open, {"td", "th", "caption", "table"});
}

static bool isHeading(const char* const name) {
  return name[0] == 'h' && name[1] >= '1' && name[1] <= '6' && name[2] == '\0';
}

// How many elements the end tag `name` ends, which is not the innermost one's: that of an element further out ends
// what is open inside it as well. 0 for one that ends nothing.
static size_t strayEndReach(const SaxParserImpl* impl, const char* const name) {
  size_t count = 0;
  for (const char* open = impl->x.elem; open[0] != '\0'; open = yxml_outer(&impl->x, open)) {
    ++count;
    if (strcmp(open, name) == 0) return count;
    if (isHeading(open) && isHeading(name)) return count;  // "<h2>..</h3>": its number is wrong, not its place
    if (endsNothingAround(open, name)) return 0;
  }
  return 0;
}

// The elements whose end tags HTML lets a writer leave out, by what begins then.
enum class Kin : uint8_t { kNone, kParagraph, kItem, kTerm, kCell, kRow, kRows };
static Kin kinOf(const char* const name) {
  switch (name[0]) {
    case 'p':
      return name[1] == '\0' ? Kin::kParagraph : Kin::kNone;
    case 'l':
      return strcmp(name, "li") == 0 ? Kin::kItem : Kin::kNone;
    case 'd':
      return isOneOf(name, {"dt", "dd"}) ? Kin::kTerm : Kin::kNone;
    case 't':
      if (isOneOf(name, {"td", "th"})) return Kin::kCell;
      if (strcmp(name, "tr") == 0) return Kin::kRow;
      return isOneOf(name, {"tbody", "thead", "tfoot"}) ? Kin::kRows : Kin::kNone;
    default:
      return Kin::kNone;
  }
}

// Whether `open`, inside an element of this kin, ends with it when the next one begins.
static bool endsWith(const Kin kin, const char* const open) {
  switch (kin) {
    case Kin::kNone:
    case Kin::kParagraph:
      return false;
    case Kin::kItem:
    case Kin::kTerm:
      return isOneOf(open, {"p", "div", "a", "span", "b", "i", "em", "strong", "font"});
    case Kin::kCell:
      return !isOneOf(open, {"tr", "tbody", "thead", "tfoot", "table"});
    case Kin::kRow:
      return !isOneOf(open, {"tbody", "thead", "tfoot", "table"});
    case Kin::kRows:
      return strcmp(open, "table") != 0;
  }
  return false;
}

// How many elements the start tag just read ends, whose end tags were left out: "<li>a<li>b" are two items. In XML the
// second would be inside the first, and is, until the document has shown that it is none: by an error, or by what
// nobody means, a fourth item, paragraph or row inside three others.
static size_t impliedEnds(const SaxParserImpl* impl) {
  static constexpr size_t kNestedByMistake = 3;
  const Kin kin = kinOf(impl->x.elem);
  if (kin == Kin::kNone) return 0;
  size_t ends = 0;
  size_t inside = 0;
  size_t count = 0;
  for (const char* open = yxml_outer(&impl->x, impl->x.elem); open[0] != '\0'; open = yxml_outer(&impl->x, open)) {
    ++count;
    if (kinOf(open) == kin) {
      ends = count;
      ++inside;
    } else if (!endsWith(kin, open)) {
      break;
    }
  }
  return inside >= kNestedByMistake || (impl->truncFlags & SaxParser::kMarkupRepaired) != 0 ? ends : 0;
}

// How many elements the start tag just read ends because it has no place in a <head>, whose end tag was left out.
static size_t headEnds(const SaxParserImpl* impl) {
  const char* const name = impl->x.elem;
  const char* open = yxml_outer(&impl->x, name);
  if (strcmp(name, "body") == 0) {
    for (size_t count = 1; open[0] != '\0'; ++count, open = yxml_outer(&impl->x, open)) {
      if (strcmp(open, "head") == 0) return count;  // the title's may be missing as well
      if (strcmp(open, "script") == 0) return 0;    // written by it
    }
    return 0;
  }
  if (strcmp(open, "head") != 0 || strchr(name, ':') != nullptr) return 0;
  return isOneOf(name, {"title", "meta", "link", "style", "script", "base", "noscript", "object", "template"}) ? 0 : 1;
}

// Whether the document ends here with all of its text, though elements are open: an HTML document whose last end tags
// were left out, of elements that frame it. One that breaks off does so in an element with text of its own, or behind
// a start tag, or in the middle of the frame's own text; only between two paragraphs the two look the same.
static bool endsWhole(const SaxParserImpl* impl) {
  if (!impl->voidRepairEnabled || impl->stopsAtErrors || impl->entityLen != 0) return false;
  if (yxml_place(&impl->x) != YXML_INCONTENT) return false;
  // Text behind </html>, in the <body> put around it, ends where the file does.
  if (impl->pastRoot && impl->openElems == 1 && strcmp(impl->x.elem, "body") == 0) return true;
  if (!impl->endedLast || !onlySpaceWaits(impl)) return false;
  for (const char* open = impl->x.elem; open[0] != '\0'; open = yxml_outer(&impl->x, open)) {
    if (!isOneOf(open, {"html", "body", "div", "section"})) return false;
  }
  return true;
}

// Reports what was read before the document broke off, at an error or its end: a start tag is held back until the next
// token, which does not come now, and the text after the last tag until a tag. A tag that broke off itself is left out.
static void fireRest(SaxParserImpl* impl) {
  if (impl->inOpeningTag && !yxml_instarttag(&impl->x)) fireStart(impl);
  flushChar(impl);
}

// ---------------------------------------------------------------------------
// SaxParser implementation
// ---------------------------------------------------------------------------

// The attribute table follows SaxParserImpl in the same block, so the struct's size must keep it
// aligned; both are plain data, so neither needs a destructor call when the block is freed.
static_assert(alignof(SaxParserImpl) >= alignof(AttrTable), "attribute table must be aligned after the state");
static_assert(sizeof(SaxParserImpl) % alignof(AttrTable) == 0, "attribute table must be aligned after the state");
static_assert(std::is_trivially_destructible<SaxParserImpl>::value, "state is freed without a destructor call");
static_assert(std::is_trivially_destructible<AttrTable>::value, "state is freed without a destructor call");

static size_t attrTableBytes(const SaxParser::Profile profile) {
  return profile == SaxParser::Profile::Full ? sizeof(AttrTable) : 0;
}

size_t SaxParser::stateBytes(const Profile profile) { return sizeof(SaxParserImpl) + attrTableBytes(profile); }

void SaxParser::setExternalState(void* storage, const size_t bytes) {
  externalState_ = storage;
  externalBytes_ = bytes;
}

void SaxParser::reset() {
  if (!impl_) return;
  // SaxParserImpl and its attribute table are plain data (arrays, pointers, counters): no
  // destructor call, and external state must get none -- the arena it sits in may already have
  // been rewound. A heap block came from ::operator new and goes back the same way.
  if (!implExternal_) ::operator delete(impl_);
  impl_ = nullptr;
  implExternal_ = false;
}

SaxParser::~SaxParser() { reset(); }

bool SaxParser::init(void* userData, SaxStartCb startCb, SaxEndCb endCb, SaxCharCb charCb, SaxDefaultCb defaultCb,
                     bool htmlVoidTagRepair, const Profile profile, const Errors errors) {
  reset();
  stopped_ = false;
  errorLine_ = 0;
  errorString_ = nullptr;

  // nothrow + null-check: firmware builds with -fno-exceptions, so a bare new
  // would abort() on OOM instead of letting init() honour its "returns false on
  // allocation failure" contract. The Full state is ~10 KB (attr table + stacks),
  // large enough to fail under heap fragmentation during a section build.
  const size_t bytes = stateBytes(profile);
  void* block = nullptr;
  if (externalState_ && externalBytes_ >= bytes &&
      (reinterpret_cast<uintptr_t>(externalState_) % alignof(SaxParserImpl)) == 0) {
    block = externalState_;
    implExternal_ = true;
  } else {
    block = ::operator new(bytes, std::nothrow);
  }
  externalState_ = nullptr;  // one init per offer
  externalBytes_ = 0;
  if (!block) {
    errorString_ = "SaxParser: out of memory allocating parser state";
    return false;
  }
  SaxParserImpl* impl = new (block) SaxParserImpl;
  if (profile == Profile::Full) {
    impl->attrs = new (static_cast<unsigned char*>(block) + sizeof(SaxParserImpl)) AttrTable;
  }
  impl->startCb = startCb;
  impl->endCb = endCb;
  impl->charCb = charCb;
  impl->defaultCb = defaultCb;
  impl->userData = userData;
  impl->voidRepairEnabled = htmlVoidTagRepair;
  impl->stopsAtErrors = errors == Errors::Stop;

  yxml_init(&impl->x, impl->yxmlStack, kStackSize);
  if (htmlVoidTagRepair) yxml_foldcase(&impl->x);
  impl_ = impl;
  return true;
}

void SaxParser::reportSource(const SaxReferenceCb referenceCb, const SaxBreakCb breakCb) {
  if (!impl_) return;
  auto* impl = static_cast<SaxParserImpl*>(impl_);
  impl->referenceCb = referenceCb;
  impl->breakCb = breakCb;
}

void SaxParser::expectErrors() {
  if (impl_) static_cast<SaxParserImpl*>(impl_)->truncFlags |= kMarkupRepaired;
}

bool SaxParser::feed(const uint8_t* buf, size_t len) {
  if (!impl_) return false;
  if (!buf && len > 0) return false;
  auto* impl = static_cast<SaxParserImpl*>(impl_);

  // Puts right what is around the element yxml has just begun, where an HTML document left out tags before it.
  auto placeElement = [this, impl]() {
    if (!impl->voidRepairEnabled || impl->stopsAtErrors) return;
    const size_t ofHead = headEnds(impl);
    const size_t implied = ofHead > 0 ? 0 : impliedEnds(impl);
    if (implied > 0) impl->truncFlags |= SaxParser::kMarkupRepaired | SaxParser::kRepairNeedsStart;
    if (ofHead > 0) impl->truncFlags |= SaxParser::kMarkupRepaired;
    for (size_t left = ofHead + implied; left > 0 && !stopped_; --left) {
      yxml_endouter(&impl->x);
      endElement(impl);
    }
    // Text belongs in a <body>: those who count it, for a position or a search, begin there.
    if (stopped_ || (ofHead == 0 && !impl->rootClosed)) return;
    if (isOneOf(impl->x.elem, {"html", "head", "body"}) || !yxml_putouter(&impl->x, "body")) return;
    impl->truncFlags |= SaxParser::kRepairNeedsStart;
    beginElement(impl, "body");
  };

  // Dispatch one yxml token. Used from both the normal byte path and the
  // entity-flush path. Returns false on hard parse error.
  auto dispatchToken = [this, impl, &placeElement](yxml_ret_t r) -> bool {
    if (r == YXML_OK) return true;
    if (r == YXML_CONTENT) {
      if (impl->inOpeningTag) {
        impl->byteOffset = static_cast<uint32_t>(impl->x.total);
        fireStart(impl);
      }
      if (impl->charCb) {
        if (impl->charLen < kCharBufLen) {
          impl->charBuf[impl->charLen++] = impl->x.data[0];
          if (impl->x.data[1] != '\0') appendChar(impl, impl->x.data + 1);
        } else {
          flushChar(impl);
          appendChar(impl, impl->x.data);
        }
      }
      return true;
    }
    impl->byteOffset = static_cast<uint32_t>(impl->x.total);
    if (r < 0) {
      // ---------------------------------------------------------------------------
      // Trailing non-XML data after the root element
      //
      // Real EPUBs turn up with padding bytes (\x05\x05..., \x02\x02, \x10\x10...)
      // appended after </html>. Browsers and HTML parsers ignore anything past the
      // root close; yxml is a strict XML engine and reports a syntax error, which
      // fails the whole chapter parse even though every byte of content was already
      // delivered. On this firmware that lands as a section cache marked
      // truncatedCache, so the finished build is discarded, rebuilt on the released
      // path and the reading position resets -- for every spine of the book.
      //
      // Once the root element has closed the document is complete, so treat any
      // error past that point as end-of-input: stop (no further callbacks, and
      // finalize() reports success) and record the repair for the caller's log.
      //
      // An HTML document goes on with what HTML reads there, see yxml_mend(): text
      // in elements behind </html>, or a second file glued to the first, was lost
      // here. Padding of control bytes still ends it.
      //
      // Ported from crosspoint-reader#3134 by Yo'av Moshe (@bjesus), which fixed the
      // same failure in their expat backend by latching on </html>. The latch here
      // is the root element close instead of a tag name, so it covers the OPF, NCX,
      // nav and page-map parsers too.
      // ---------------------------------------------------------------------------
      if (impl->rootClosed) {
        impl->truncFlags |= SaxParser::kTrailingDataIgnored;
        stopped_ = true;
        return true;
      }
      errorLine_ = static_cast<int>(impl->x.line);
      errorString_ = "yxml parse error";
      fireRest(impl);  // what came before the error is good
      return false;
    }
    switch (r) {
      case YXML_ELEMSTART:
        placeElement();
        if (!stopped_) beginElement(impl, impl->x.elem);
        break;
      case YXML_ATTRSTART:
        impl->heldAt = 0;
        impl->valueHasLt = false;
        impl->valueLast = '\0';
        // Profile::Lean: parsed by yxml, not kept, not a truncation.
        if (impl->attrs) impl->truncFlags |= impl->attrs->begin(impl->x.attr);
        break;
      case YXML_ATTRVAL: {
        const size_t n = strlen(impl->x.data);
        if (impl->attrs) impl->truncFlags |= impl->attrs->append(impl->x.data, n);
        keepHeld(impl, impl->x.data, n);
        impl->valueLast = impl->x.data[n - 1];
        break;
      }
      case YXML_ATTREND:
        if (impl->attrs) impl->attrs->finish();
        impl->tagQuote = 0;  // an unquoted value can end at a quote, which then opens none
        break;
      case YXML_ELEMEND:
        endElement(impl);
        break;
      case YXML_STRAYEND:
        if (impl->voidRepairEnabled && strcmp(impl->x.attr, "br") == 0) {
          beginElement(impl, "br");  // written for <br/>, and a line break in every browser
          endElement(impl);
          break;
        }
        for (size_t left = strayEndReach(impl, impl->x.attr); left > 0 && !stopped_; --left) {
          yxml_endelem(&impl->x);
          endElement(impl);
        }
        break;
      case YXML_PISTART:
      case YXML_PICONTENT:
      case YXML_PIEND:
        break;
      default:
        break;
    }
    return true;
  };

  // ---------------------------------------------------------------------------
  // HTML void-element pre-processor
  //
  // Real-world EPUB/OPDS/XHTML content frequently contains HTML-style void
  // elements (<br>, <hr>, <img src="..">, ...) without the XML-required
  // self-closing slash. yxml is a strict well-formed-XML engine: an unclosed
  // <br> parses as an open element awaiting a matching </br>, and the
  // document eventually fails with a syntax/EOF error rather than laying out
  // as intended (this is the same class of failure expat had).
  //
  // This watches raw start-tag bytes independently of yxml's own token
  // stream: name, then body up to the terminating unquoted '>'. If the name
  // is a known HTML void element and the tag isn't already self-closed, it
  // answers true: a '/' belongs before this byte, the real '>', turning
  // "<br>" into "<br/>" from yxml's point of view. End tags, comments, CDATA,
  // PIs and DOCTYPE are left completely alone (identified by the byte right
  // after '<' and never tracked here), so this can't disturb them.
  //
  // A document that pairs a void element with a real end tag (<meta ...></meta>)
  // is handled too: synthesizing the self-close arms voidCloseName, and the
  // matching end tag is dropped in feed() before yxml sees it.
  //
  // That pairing was once written off here as "essentially never emitted by real
  // tools". It is not rare at all — XHTML 1.1 requires a void element to either
  // self-close or be paired, so converters targeting it emit the paired form, and
  // a FictionBook->XHTML book whose every content file began
  // <meta ...></meta><link ...></link> failed to open on every single spine.
  // ---------------------------------------------------------------------------
  auto tagScanByte = [&](uint8_t c) -> bool {
    using TagScan = SaxParserImpl::TagScan;
    if (!impl->voidRepairEnabled) return false;  // strict XML: never rewrite the byte stream
    if (impl->tagScan == TagScan::kNone) {
      if (c == '<') impl->tagScan = TagScan::kPendingKind;
      return false;
    }
    if (impl->tagScan == TagScan::kPendingKind) {
      if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) {
        impl->tagNameLen = 1;
        impl->tagNameBuf[0] = static_cast<char>(c);
        impl->tagScan = TagScan::kName;
      } else {
        impl->tagScan = TagScan::kNone;  // end tag / PI / comment / doctype: not our concern
      }
      return false;
    }
    if (impl->tagScan == TagScan::kName) {
      if (isTagNameByte(c)) {
        if (impl->tagNameLen < kElemNameLen - 1) impl->tagNameBuf[impl->tagNameLen++] = static_cast<char>(c);
        return false;
      }
      impl->tagNameBuf[impl->tagNameLen] = '\0';
      impl->tagIsVoid = isHtmlVoidElement(impl->tagNameBuf);
      impl->tagQuote = 0;
      impl->tagPrevSlash = false;
      impl->tagScan = TagScan::kBody;
      // fall through: this byte (whitespace, '/' or '>') is itself body content
    }
    // TagScan::kBody
    if (impl->tagQuote) {
      if (c == impl->tagQuote) impl->tagQuote = 0;
      impl->tagPrevSlash = false;
      return false;
    }
    if (c == '"' || c == '\'') {
      impl->tagQuote = static_cast<char>(c);
      impl->tagPrevSlash = false;
      return false;
    }
    if (c == '>') {
      impl->tagScan = TagScan::kNone;
      if (impl->tagIsVoid && !impl->tagPrevSlash) {
        impl->truncFlags |= SaxParser::kVoidTagRepaired;
        // Arm end-tag suppression: having just made this element self-closing, a
        // matching </name> in the source would now close nothing. See the
        // voidCloseName block in feed().
        strncpy(impl->voidCloseName, impl->tagNameBuf, kElemNameLen - 1);
        impl->voidCloseName[kElemNameLen - 1] = '\0';
        impl->voidCloseLen = 0;
        return true;
      }
      return false;
    }
    impl->tagPrevSlash = (c == '/');
    return false;
  };

  // ---------------------------------------------------------------------------
  // Errors of the markup
  //
  // yxml ends the parse at the first one. A browser reads on, and so does this: what is missing there is the rest of
  // the chapter. yxml_mend() says what the byte yxml stopped at means, readPast() does it, and the byte is given again
  // where it now fits.
  // ---------------------------------------------------------------------------

  // Gives yxml what the document has left out, or written otherwise. None of it is an error where it is given, and
  // byteOffset() does not count it.
  auto give = [&](const char* s) -> bool {
    const uint64_t sourceBytes = impl->x.total;
    const uint32_t line = impl->x.line;
    for (; *s != '\0' && !stopped_; ++s) {
      const yxml_ret_t r = yxml_parse(&impl->x, static_cast<int>(*s));
      impl->x.total = sourceBytes;
      impl->x.line = line;
      if (!dispatchToken(r)) return false;
    }
    return true;
  };

  // The start tag being read ends here.
  auto endStartTag = [&]() -> bool {
    impl->tagQuote = 0;
    if (tagScanByte('>') && !give("/")) return false;
    return give(">");
  };

  // The tag ended at the '>' that the value being read holds, or the one read last when its end was `quoted`: the
  // closing quote was left out, and what was taken for the value from there on is text.
  auto endTagAtHeld = [&](const bool quoted) -> bool {
    impl->truncFlags |= SaxParser::kRepairNeedsStart;
    const char quote[2] = {static_cast<char>(impl->x.quote), '\0'};
    const bool closes = impl->heldSlash && (!impl->voidRepairEnabled || impl->tagIsVoid);
    if (impl->attrs) impl->attrs->endAtHeld(closes);
    if (!quoted && !give(quote)) return false;
    impl->tagPrevSlash = closes;
    if ((closes && !give("/")) || !endStartTag()) return false;
    const char* const held = reinterpret_cast<const char*>(impl->yxmlStack) + impl->heldAt;
    size_t len = impl->heldLen;
    impl->heldAt = 0;
    if (impl->heldShort) {
      impl->truncFlags |= SaxParser::kTextLost;
      while (len > 0 && (held[len - 1] & 0xC0) == 0x80) --len;  // the last character may be in pieces
      if (len > 0 && (held[len - 1] & 0x80) != 0) --len;
    }
    if (impl->inOpeningTag) {
      impl->byteOffset = static_cast<uint32_t>(impl->x.total);
      fireStart(impl);
    }
    if (!impl->charCb) return true;
    for (size_t k = 0; k < len && !stopped_; ++k) {
      if (impl->charLen == kCharBufLen) flushChar(impl);
      impl->charBuf[impl->charLen++] = held[k];
    }
    if (quoted && !stopped_) appendChar(impl, quote);
    return true;
  };

  // Whether text was taken for something else, and is gone: what a tag or a "<!" without its '>' took up to the next
  // '<', and more before the root than a byte order mark or two, also one encoded twice.
  auto textWentBy = [impl](const yxml_mend_t how, const bool skipped) -> bool {
    static constexpr uint8_t kStrayAttrs = 2;
    static constexpr uint8_t kStrayBytes = 12;
    if (skipped) return yxml_place(&impl->x) == YXML_INCONTENT;
    if (how == YXML_MEND_TAG) return impl->bareAttrs >= kStrayAttrs;
    if (how != YXML_MEND_DROP || impl->openElems > 0 || impl->pastRoot || !impl->voidRepairEnabled) return false;
    if (impl->strayBytes <= kStrayBytes) ++impl->strayBytes;
    return impl->strayBytes > kStrayBytes;
  };

  enum class Mend : uint8_t { kNone, kTaken, kAgain };  // the error stands; c is dealt with; c is to be given again
  auto mend = [&](const uint8_t c, const yxml_ret_t error) -> Mend {
    using TagScan = SaxParserImpl::TagScan;
    // Behind the root of an XML document nothing is worth reading.
    if (impl->stopsAtErrors || (impl->rootClosed && !impl->voidRepairEnabled)) return Mend::kNone;
    if (impl->heldAt != 0 && yxml_behindvalue(&impl->x)) {
      // No attribute begins behind a quote, and this value holds a '>': the quote is one of the text's.
      impl->truncFlags |= SaxParser::kMarkupRepaired;
      if (!endTagAtHeld(/*quoted=*/true)) return Mend::kNone;
      if (c == '<') impl->tagScan = TagScan::kPendingKind;
      return Mend::kAgain;
    }
    const bool begun = yxml_instarttag(&impl->x);
    const bool skipped = yxml_skips(&impl->x);
    const char* before = "";
    const yxml_mend_t how = yxml_mend(&impl->x, static_cast<int>(c), error, &before);
    if (how == YXML_MEND_NONE) return Mend::kNone;
    impl->truncFlags |=
        impl->rootClosed && how == YXML_MEND_DROP ? SaxParser::kTrailingDataIgnored : SaxParser::kMarkupRepaired;
    if (begun) impl->truncFlags |= SaxParser::kRepairNeedsStart;
    if (begun && before[0] == '=' && impl->bareAttrs < UINT8_MAX) ++impl->bareAttrs;
    if (textWentBy(how, skipped)) impl->truncFlags |= SaxParser::kTextLost;
    const bool inQuotes = yxml_place(&impl->x) == YXML_INATTRVAL && impl->x.quote != 0;
    bool good = true;
    switch (how) {
      case YXML_MEND_NONE:
        break;
      case YXML_MEND_DROP:
        if (!inQuotes) impl->tagQuote = 0;  // c can be a quote, and opens none
        return Mend::kTaken;
      case YXML_MEND_AGAIN:
        if (inQuotes && impl->heldAt == 0) impl->valueHasLt = true;
        good = give(before);
        break;
      case YXML_MEND_TEXT: {
        if (begun) {  // "<http://": the start was taken for an element's, and waits to be reported
          impl->inOpeningTag = false;
          --impl->openElems;
        }
        // The scanner has the name in the document's letters, unless it ended it earlier.
        const bool sameName = impl->tagScan == TagScan::kBody && strcasecmp(impl->tagNameBuf, before) == 0;
        impl->tagScan = TagScan::kNone;
        good = give("&lt;") && give(sameName ? impl->tagNameBuf : before) && (!begun || give("/"));
        break;
      }
      case YXML_MEND_TAG:
        if (inQuotes && impl->heldAt == 0) {
          impl->valueHasLt = true;
          good = give(before);
          break;
        }
        impl->tagPrevSlash = false;
        good = (inQuotes ? endTagAtHeld(/*quoted=*/false) : give(before) && endStartTag()) && give("<");
        impl->tagScan = TagScan::kPendingKind;
        tagScanByte(c);
        break;
      case YXML_MEND_SLASH: {
        const bool closes = !impl->voidRepairEnabled || impl->tagIsVoid;
        if (closes && impl->attrs) impl->attrs->dropSlash();
        good = give(before) && (!closes || give("/"));
        break;
      }
    }
    if (c == '<' && yxml_place(&impl->x) == YXML_INCONTENT) impl->tagScan = TagScan::kPendingKind;
    return good ? Mend::kAgain : Mend::kNone;
  };

  // c is where yxml stopped. Returns false where the error stands.
  auto readPast = [&](const uint8_t c, yxml_ret_t error) -> bool {
    const uint64_t sourceBytes = impl->x.total;
    const uint32_t line = impl->x.line;
    while (error == YXML_ESYN || error == YXML_ECLOSE) {
      const Mend how = mend(c, error);
      if (how == Mend::kNone) break;
      if (how == Mend::kTaken || stopped_) return true;
      error = yxml_parse(&impl->x, static_cast<int>(c));
      impl->x.total = sourceBytes;
      impl->x.line = line;
    }
    return dispatchToken(error);
  };

  // Feed one byte to yxml and dispatch the result.
  auto feedByte = [&](unsigned char c) -> bool {
    const yxml_ret_t r = yxml_parse(&impl->x, static_cast<int>(c));
    return r < 0 ? readPast(c, r) : dispatchToken(r);
  };

  // What a '<', a '=' or a quote read last means, when c comes behind it and is not what yxml gets next.
  auto settle = [&](const uint8_t c) -> bool {
    const bool open = yxml_unsettled(&impl->x, c) || (c == '&' && impl->heldAt != 0 && yxml_behindvalue(&impl->x));
    return impl->stopsAtErrors || !open || mend(c, YXML_ESYN) != Mend::kNone;
  };

  // Gives the scanner c, and yxml the '/' that belongs before it.
  auto scanByte = [&](const uint8_t c) -> bool { return !tagScanByte(c) || (settle(c) && !stopped_ && feedByte('/')); };

  // The start of the element and the text before the place that the parser stands at, for a callback that comes after
  // them.
  auto deliverBefore = [impl] {
    if (impl->inOpeningTag) {
      impl->byteOffset = static_cast<uint32_t>(impl->x.total);
      fireStart(impl);
    }
    flushChar(impl);
  };

  // ---------------------------------------------------------------------------
  // References
  //
  // XHTML names characters that only its DTD defines (&nbsp;, &eacute;). yxml reads no DTD: it knows most numbers (see
  // readNumber) and the five names of XML, and ends the parse at any other. It ends it as well at an '&' that begins no
  // reference at all, as in "AT&T" or href="a?b=1&c=2", which every browser shows as it is written.
  //
  // So nothing but what yxml knows is given to it as a reference. entityBuf holds a `whole` one ("&nbsp;"), or an '&'
  // with the letters behind it. In text a named one goes to defaultCb, whose owner knows what it means there. In an
  // attribute's value, and for the parsers without a defaultCb (contents, OPF, OPDS), its character is put in its
  // place. What nobody knows stays as it is written.
  // ---------------------------------------------------------------------------
  auto takeReference = [&](const bool whole) -> bool {
    const char* const ref = impl->entityBuf;
    const auto feedText = [&](const char* s) -> bool {
      for (; *s != '\0' && !stopped_; ++s) {
        if (!feedByte(static_cast<unsigned char>(*s))) return false;
      }
      return true;
    };
    const bool knownToYxml = strcmp(ref, "&amp;") == 0 || strcmp(ref, "&lt;") == 0 || strcmp(ref, "&gt;") == 0 ||
                             strcmp(ref, "&quot;") == 0 || strcmp(ref, "&apos;") == 0;
    const bool number = whole && ref[1] == '#';
    const yxml_place_t place = yxml_place(&impl->x);
    const uint64_t sourceBytes = impl->x.total + strlen(ref);
    const auto tellLength = [&] {
      if (!impl->referenceCb || place != YXML_INCONTENT) return;
      deliverBefore();
      impl->referenceCb(impl->userData, static_cast<uint32_t>(impl->entityLen - 1));
    };
    bool ok = true;
    if (place == YXML_INLITERAL || (whole && knownToYxml && (place != YXML_INMARKUP || impl->stopsAtErrors))) {
      if (whole) tellLength();
      ok = feedText(ref);
    } else if (place == YXML_INMARKUP) {
      // Around the root or between attributes: it means nothing, and what follows is good.
      if (!whole) ok = feedText(ref);
    } else if (whole && !number && place == YXML_INCONTENT && impl->defaultCb) {
      deliverBefore();
      impl->defaultCb(impl->userData, ref, impl->entityLen);
    } else {
      char character[8];
      const char* value = nullptr;
      if (number) {
        if (readNumber(ref, character)) value = character;
      } else if (whole) {
        value = lookupHtmlEntity(ref, static_cast<size_t>(impl->entityLen));
      }
      if (value) tellLength();
      ok = value ? feedText(value) : feedText("&amp;") && feedText(ref + 1);
    }
    impl->x.total = sourceBytes;  // byteOffset() counts the document's bytes, not those given for them
    return ok;
  };

  // ---------------------------------------------------------------------------
  // Plain runs
  //
  // Most bytes of a book are text, and most of a TOC's are names, indentation and attribute values. Byte by byte each
  // costs a pass through the pre-processors below, a yxml_parse() call and, for text, a dispatch. Once yxml has taken
  // one byte of text, of an attribute value or of a name, the bytes up to the next one that matters (markup, a
  // reference, a quote, a '\r', the end of the name) are taken whole: yxml counts them in one call
  // (yxml_contentrun / yxml_attrvalrun / yxml_namerun) and they are copied as one.
  //
  // The callbacks see what they saw byte by byte: text is never taken past the byte whose arrival flushes the char
  // buffer, so a charCb that calls stop() there stops at the same byte. Nothing else can fire inside a run.
  // ---------------------------------------------------------------------------
  enum class Run : uint8_t { kNone, kText, kValue, kName };
  auto takePlainRun = [&](const Run kind, const uint8_t* s, const size_t avail) -> size_t {
    using TagScan = SaxParserImpl::TagScan;
    if (impl->entityLen != 0 || impl->voidCloseName[0] != '\0') return 0;  // a pre-processor holds bytes back
    switch (kind) {
      case Run::kText: {
        if (impl->inOpeningTag) return 0;  // the first byte of text fires the start first
        if (impl->voidRepairEnabled && impl->tagScan != TagScan::kNone) return 0;
        const size_t room = kCharBufLen - impl->charLen;
        const size_t run = yxml_contentrun(&impl->x, s, impl->charCb ? std::min(avail, room + 1) : avail);
        if (run == 0 || !impl->charCb) return run;
        size_t take = run;
        if (take > room) {  // the last byte: byte by byte it arrived at a full buffer, which flushed first
          memcpy(impl->charBuf + impl->charLen, s, room);
          impl->charLen = kCharBufLen;
          flushChar(impl);
          s += room;
          take -= room;
        }
        memcpy(impl->charBuf + impl->charLen, s, take);
        impl->charLen += take;
        return run;
      }
      case Run::kValue: {
        // The void-tag scanner reads these bytes too: only where it stands inside the same quote.
        if (impl->voidRepairEnabled &&
            (impl->tagScan != TagScan::kBody || static_cast<unsigned char>(impl->tagQuote) != impl->x.quote)) {
          return 0;
        }
        const size_t run = yxml_attrvalrun(&impl->x, s, avail);
        if (run == 0) return 0;
        impl->tagPrevSlash = false;
        if (impl->attrs) impl->truncFlags |= impl->attrs->append(s, run);
        keepHeld(impl, s, run);
        impl->valueLast = static_cast<char>(s[run - 1]);
        return run;
      }
      case Run::kName: {
        // The void-tag scanner keeps a start tag's name, by a narrower rule than yxml's: the run ends where the
        // scanner's name does. In the tag's body (an attribute name) it only notes that no byte is a '/'; end tags it
        // does not read.
        const bool scannerName = impl->voidRepairEnabled && impl->tagScan == TagScan::kName;
        if (impl->voidRepairEnabled &&
            (impl->tagScan == TagScan::kPendingKind || (impl->tagScan == TagScan::kBody && impl->tagQuote != 0))) {
          return 0;
        }
        size_t limit = avail;
        if (scannerName) {
          limit = 0;
          while (limit < avail && isTagNameByte(s[limit])) ++limit;
        }
        const size_t run = yxml_namerun(&impl->x, s, limit);
        if (run == 0) return 0;
        if (scannerName) {
          for (size_t k = 0; k < run && impl->tagNameLen < kElemNameLen - 1; ++k) {
            impl->tagNameBuf[impl->tagNameLen++] = static_cast<char>(s[k]);
          }
        } else if (impl->voidRepairEnabled && impl->tagScan == TagScan::kBody) {
          impl->tagPrevSlash = false;
        }
        return run;
      }
      case Run::kNone:
        break;
    }
    return 0;
  };
  Run pending = Run::kNone;  // what the last byte was part of, when a run of it may follow

  for (size_t i = 0; i < len; ++i) {
    if (stopped_) break;

    if (pending != Run::kNone) {
      const Run kind = pending;
      pending = Run::kNone;
      const size_t run = takePlainRun(kind, buf + i, len - i);
      if (run > 0) {
        i += run - 1;    // the loop's ++i steps past the run's last byte
        pending = kind;  // it ended at a byte that matters or at a flush: look again at the next one
        continue;
      }
    }

    const uint8_t c = buf[i];
    // A NUL belongs to nothing around it: a UTF-16 file, or a block that was never written. Behind the root it is
    // padding.
    if (c == '\0' && !impl->stopsAtErrors && !impl->rootClosed) {
      impl->truncFlags |= SaxParser::kMarkupRepaired;
      ++impl->x.total;
      continue;
    }
    // Where it stands in the source, whatever is withheld, replayed or added below. A '<' that opens no element (a
    // comment's, one inside CDATA) is overtaken by the next one's.
    if (c == '<') impl->lastTagOpen = impl->sourceBase + static_cast<uint32_t>(i);

    // ---------------------------------------------------------------------------
    // Explicit end tag after a synthesized self-close
    //
    // tagScanByte() rewrites <meta ...> into <meta ... />. If the document also
    // supplies </meta> -- which XHTML 1.1 output does routinely, since there a void
    // element must either self-close or be paired -- that end tag now closes an
    // element that is no longer open, and yxml aborts the whole document. Observed
    // on a FictionBook->XHTML conversion whose every content file opens with
    // <meta ...></meta><link ...></link>, making the book unopenable.
    //
    // So drop the end tag that belongs to a self-close we synthesized. Only that
    // one: the name must match, and anything else disarms. A partial candidate is
    // replayed byte-for-byte, so a non-match costs nothing.
    // ---------------------------------------------------------------------------
    if (impl->voidCloseName[0] != '\0') {
      if (impl->voidCloseLen == 0) {
        // Armed, nothing buffered yet. Whitespace between the two tags is
        // insignificant and passes through; anything else that is not the start of
        // a tag means the end tag is not coming.
        if (c == '<') {
          impl->voidCloseBuf[impl->voidCloseLen++] = '<';
          continue;
        }
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') {
          impl->voidCloseName[0] = '\0';
        }
      } else {
        const size_t pos = impl->voidCloseLen;
        const size_t nameLen = strlen(impl->voidCloseName);
        char expect;
        if (pos == 1) {
          expect = '/';
        } else if (pos - 2 < nameLen) {
          expect = impl->voidCloseName[pos - 2];
        } else {
          expect = '>';
        }
        const char cl = (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : static_cast<char>(c);
        const char el = (expect >= 'A' && expect <= 'Z') ? static_cast<char>(expect + 32) : expect;
        if (cl == el) {
          if (expect == '>') {
            // Complete match — drop the buffered "</name>" entirely.
            impl->voidCloseLen = 0;
            impl->voidCloseName[0] = '\0';
            continue;
          }
          if (impl->voidCloseLen < sizeof(impl->voidCloseBuf)) {
            impl->voidCloseBuf[impl->voidCloseLen++] = static_cast<char>(c);
          }
          continue;
        }
        // Not our end tag. Replay what was withheld through the normal path (the
        // scanner must see these bytes too — the candidate may itself have been the
        // start of a tag), then fall through and process c as usual.
        for (size_t j = 0; j < impl->voidCloseLen && !stopped_; ++j) {
          const uint8_t b = static_cast<uint8_t>(impl->voidCloseBuf[j]);
          if (!scanByte(b)) return false;
          if (!feedByte(b)) return false;
        }
        impl->voidCloseLen = 0;
        impl->voidCloseName[0] = '\0';
        if (stopped_) break;
      }
    }

    // A reference is held back until it is whole, or shows that it is none: see takeReference.
    if (impl->entityLen > 0) {
      const bool isNameChar = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '#' ||
                              c == '_' || c == ':';
      if (isNameChar && impl->entityLen < sizeof(impl->entityBuf) - 2) {
        impl->entityBuf[impl->entityLen++] = c;
        continue;
      }
      const bool whole = c == ';' && impl->entityLen > 1;
      if (whole) impl->entityBuf[impl->entityLen++] = ';';
      impl->entityBuf[impl->entityLen] = '\0';
      if (!takeReference(whole)) return false;
      impl->entityLen = 0;
      if (whole) continue;
      if (stopped_) break;
      // c is not part of it: read below like any other byte, or begins the next one.
    }
    if (!scanByte(c)) return false;
    if (stopped_) break;
    if (c == '&') {
      if (!settle(c)) return false;
      impl->entityBuf[0] = '&';
      impl->entityLen = 1;
      continue;
    }

    const uint32_t sourceAt = impl->sourceBase + static_cast<uint32_t>(i);
    // Comments, CDATA sections and instructions, for reportSource(): one begins with this byte, or may end with it.
    bool literalMayEnd = false;
    if (impl->breakCb && (c == '!' || c == '?' || c == '>')) {
      const bool inLiteral = yxml_place(&impl->x) == YXML_INLITERAL;
      literalMayEnd = inLiteral && c == '>';
      // None begins in a start tag: a '<' there is one of a value, or ends the tag, which yxml learns with this byte.
      if (!inLiteral && c != '>' && sourceAt == impl->lastTagOpen + 1 && !yxml_instarttag(&impl->x)) {
        deliverBefore();
        impl->breakCb(impl->userData, c == '?');
        if (stopped_) break;
      }
    }

    // Fast-path the two most frequent tokens without entering the switch.
    // In content-heavy XHTML, YXML_CONTENT fires on almost every byte of text;
    // in structural XML, YXML_OK dominates.
    yxml_ret_t r = yxml_parse(&impl->x, static_cast<int>(c));
    if (r == YXML_OK) {
      if (literalMayEnd && yxml_place(&impl->x) != YXML_INLITERAL) {
        deliverBefore();
        impl->breakCb(impl->userData, false);
        continue;
      }
      if (isYxmlNameByte(c)) pending = Run::kName;  // a name's first byte, or one a run stopped short of
      if (c == '\n' && sourceAt == impl->textAfterCr && impl->charCb) appendChar(impl, "\r");
      continue;
    }
    if (r == YXML_CONTENT) {
      pending = Run::kText;
      if (c == '\r' && impl->referenceCb) impl->textAfterCr = sourceAt + 1;
      if (impl->inOpeningTag) {
        impl->byteOffset = static_cast<uint32_t>(impl->x.total);
        fireStart(impl);
      }
      if (impl->charCb) {
        // Inline single-byte append — x.data is a single char in >99% of cases.
        if (impl->charLen < kCharBufLen) {
          impl->charBuf[impl->charLen++] = impl->x.data[0];
          if (impl->x.data[1] == '\0') continue;
          appendChar(impl, impl->x.data + 1);
        } else {
          flushChar(impl);
          appendChar(impl, impl->x.data);
        }
      }
      continue;
    }
    if (r < 0) {
      if (!readPast(c, r)) return false;
      continue;
    }
    if (r == YXML_ATTRVAL) {
      pending = Run::kValue;
      if (c == '>' && impl->heldAt == 0 && !impl->valueHasLt && !impl->stopsAtErrors) {
        impl->heldSlash = impl->valueLast == '/';
        if (impl->attrs) impl->attrs->hold();
        dispatchToken(r);
        impl->heldAt = static_cast<uint16_t>(impl->x.stacklen + 1);
        impl->heldLen = 0;
        impl->heldShort = false;
        continue;
      }
    }
    if (!dispatchToken(r)) return false;
  }

  impl->sourceBase += static_cast<uint32_t>(len);
  return true;
}

bool SaxParser::finalize() {
  if (!impl_) return false;
  auto* impl = static_cast<SaxParserImpl*>(impl_);

  if (stopped_) return true;

  const bool whole = endsWhole(impl);
  fireRest(impl);
  if (whole) {
    impl->truncFlags |= kMarkupRepaired;
    while (impl->openElems > 0 && !stopped_) {
      yxml_endelem(&impl->x);
      endElement(impl);
    }
    if (stopped_) return true;
  }

  // Behind the root nothing is missing, whatever broke off there. But a comment that never ends may hide more.
  if (impl->rootClosed && !impl->stopsAtErrors && yxml_place(&impl->x) != YXML_INLITERAL) return true;
  yxml_ret_t r = yxml_eof(&impl->x);
  if (r != YXML_OK) {
    errorLine_ = static_cast<int>(impl->x.line);
    errorString_ = "yxml unexpected EOF";
    return false;
  }
  return true;
}

void SaxParser::stop() {
  if (!impl_) return;
  stopped_ = true;
}

uint32_t SaxParser::byteOffset() const {
  if (!impl_) return 0;
  return static_cast<SaxParserImpl*>(impl_)->byteOffset;
}

uint32_t SaxParser::elementStart() const {
  if (!impl_) return 0;
  return static_cast<SaxParserImpl*>(impl_)->pendingElemStart;
}

void SaxParser::flushText() {
  if (!impl_ || stopped_) return;
  flushChar(static_cast<SaxParserImpl*>(impl_));
}

uint32_t SaxParser::truncationFlags() const {
  if (!impl_) return 0;
  return static_cast<SaxParserImpl*>(impl_)->truncFlags;
}
