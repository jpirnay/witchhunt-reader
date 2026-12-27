#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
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
//   kAttrValueLen meaningful values (epub path / OPDS URL) fit in 256, but
//                 inline style="..." on content HTML and data: URIs in src can
//                 exceed it. The corpus max for a *consumed* value was a 517-char
//                 Calibre JSON blob we never read, so 384 is chosen as a safety
//                 margin for real style/href values without budgeting the blob.
//                 A value past the cap is truncated and flagged (kTruncAttrValue).
//   kMaxAttrs     corpus max was 8 (alice-illustrated content.opf), but that
//                 corpus under-samples attribute-heavy content HTML: a single
//                 <td>/<a>/<span> can carry class+style+id+colspan+rowspan+
//                 role+aria-*+epub:type, and ChapterHtmlSlimParser *consumes*
//                 id/class/style/colspan/epub:type — dropping the 9th+ attr
//                 silently drifts anchors, table layout and styling. 12 gives
//                 1.5× headroom over the observed max for the realistic case.
//                 Excess attrs are dropped and flagged (kTruncMaxAttrs).
//   kMaxDepth     max seen: 48 (deeply nested HTML in Manticore ACTD_split).
//                 ChapterHtmlSlimParser feeds content HTML through SaxParser,
//                 so this bound applies. 64 gives 1.3× headroom.
//   kCharBufLen   text nodes up to 8730 chars seen (content.opf long
//                 description), but charCb flushes mid-node when full so
//                 callers already handle fragmented delivery. 256 batches
//                 most structural nodes in one call.
//
// RAM note: SaxParserImpl is heap-allocated once per parse and freed at reset().
// The attr table dominates: attrs[kMaxAttrs] = kMaxAttrs*(kElemNameLen +
// kAttrValueLen + 8). At 12*(32+384+8) ≈ 5.0 KB (was 8*(32+256+8) ≈ 2.3 KB),
// a ~2.7 KB transient bump. For chapter parsing this lands while the secondary
// framebuffer is released (~52 KB headroom), so it does not tighten the hot path.
// The table sits in the same allocation, after SaxParserImpl; Profile::Lean leaves it
// out (stateBytes(Lean) = sizeof(SaxParserImpl)) for callers that never read attributes.
// ---------------------------------------------------------------------------
static constexpr size_t kStackSize = 2048;
static constexpr size_t kElemNameLen = 32;
static constexpr size_t kAttrValueLen = 384;
static constexpr size_t kMaxAttrs = 12;
static constexpr size_t kMaxDepth = 64;
static constexpr size_t kCharBufLen = 256;

// ---------------------------------------------------------------------------
// Internal state — entirely stack/struct allocated, zero heap after new.
// ---------------------------------------------------------------------------
struct AttrPair {
  char name[kElemNameLen];
  char value[kAttrValueLen];
  size_t valueLen = 0;  // cursor: avoids strlen() on each ATTRVAL character
};

struct SaxParserImpl {
  yxml_t x;
  unsigned char yxmlStack[kStackSize];

  SaxStartCb startCb = nullptr;
  SaxEndCb endCb = nullptr;
  SaxCharCb charCb = nullptr;
  SaxDefaultCb defaultCb = nullptr;
  void* userData = nullptr;

  // Character-data accumulation; flushed before every start/end event and at
  // the end of each text node (ELEMEND).
  char charBuf[kCharBufLen];
  size_t charLen = 0;

  // Opening-tag accumulation: collected between ELEMSTART and the first
  // non-ATTR token, then fired as a single startCb call. `attrs` is the table
  // placed after this struct in the same allocation (Profile::Full), or null with
  // attrCapacity 0 (Profile::Lean: attributes are parsed by yxml but not kept).
  char pendingElem[kElemNameLen];  // element name waiting to be fired
  AttrPair* attrs = nullptr;
  size_t attrCapacity = 0;
  size_t attrCount = 0;
  bool inOpeningTag = false;

  // Source positions for elementStart(), in the bytes feed() was given: those of the calls before this one, the last
  // '<' read, and the '<' of the element waiting in pendingElem.
  uint32_t sourceBase = 0;
  uint32_t lastTagOpen = 0;
  uint32_t pendingElemStart = 0;

  // Element-name stack for end-tag callbacks (yxml's x.elem points to the
  // parent at ELEMEND time, not the element just closed).
  char elemStack[kMaxDepth][kElemNameLen];
  size_t elemDepth = 0;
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

  // Running byte offset (updated once per yxml_parse call).
  uint32_t byteOffset = 0;

  // Bitmask of SaxParser::TruncationFlag values — records which fixed-capacity
  // limits were hit (and silently truncated) over the lifetime of the parse.
  uint32_t truncFlags = 0;

  // Holds back an '&' and the name behind it until ';' or a byte that is in no name: see takeReference in feed().
  // Longest standard HTML entity name is ~8 chars; 24 bytes covers all cases.
  char entityBuf[24];
  int entityLen = 0;  // 0 = not accumulating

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
  size_t tagNameLen = 0;
  bool tagIsVoid = false;
  char tagQuote = 0;          // 0, '\'' or '"' — attribute value quote currently open
  bool tagPrevSlash = false;  // last unquoted body byte was '/' (already self-closing)
  // Opt-in (see SaxParser::init): repair is for HTML-flavored documents only.
  // Strict-XML documents (EPUB3 OPF) pair <meta>...</meta> and must not be touched.
  bool voidRepairEnabled = false;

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
  size_t voidCloseLen = 0;                 // 0 = armed but not yet buffering
};

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

// The numbers 128 to 159 are control codes that show nothing. Whoever writes one means the character a Windows PC has
// there ("&#151;" for a dash), and HTML reads it so.
static constexpr uint16_t WINDOWS_1252[32] = {0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
                                              0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
                                              0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
                                              0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178};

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
  if (code >= 0x80 && code < 0xA0) code = WINDOWS_1252[code - 0x80];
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

static void flushChar(SaxParserImpl* impl) {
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
    impl->attrCount = 0;
    impl->inOpeningTag = false;
    return;
  }

  if (impl->startCb) {
    // Build flat key/value pointer array on the stack.
    const char* atts[kMaxAttrs * 2 + 1];
    size_t n = impl->attrCount;
    for (size_t i = 0; i < n; ++i) {
      atts[i * 2] = impl->attrs[i].name;
      atts[i * 2 + 1] = impl->attrs[i].value;
    }
    atts[n * 2] = nullptr;
    impl->startCb(impl->userData, impl->pendingElem, atts);
  }

  impl->attrCount = 0;
  impl->inOpeningTag = false;
}

// ---------------------------------------------------------------------------
// SaxParser implementation
// ---------------------------------------------------------------------------

// The attribute table follows SaxParserImpl in the same block, so the struct's size must keep it
// aligned; both are plain data, so neither needs a destructor call when the block is freed.
static_assert(alignof(SaxParserImpl) >= alignof(AttrPair), "attribute table must be aligned after the state");
static_assert(sizeof(SaxParserImpl) % alignof(AttrPair) == 0, "attribute table must be aligned after the state");
static_assert(std::is_trivially_destructible<SaxParserImpl>::value, "state is freed without a destructor call");
static_assert(std::is_trivially_destructible<AttrPair>::value, "state is freed without a destructor call");

static size_t attrTableBytes(const SaxParser::Profile profile) {
  return profile == SaxParser::Profile::Full ? kMaxAttrs * sizeof(AttrPair) : 0;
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
                     bool htmlVoidTagRepair, const Profile profile) {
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
    auto* table = reinterpret_cast<AttrPair*>(static_cast<unsigned char*>(block) + sizeof(SaxParserImpl));
    for (size_t i = 0; i < kMaxAttrs; ++i) new (&table[i]) AttrPair;
    impl->attrs = table;
    impl->attrCapacity = kMaxAttrs;
  }
  impl->startCb = startCb;
  impl->endCb = endCb;
  impl->charCb = charCb;
  impl->defaultCb = defaultCb;
  impl->userData = userData;
  impl->voidRepairEnabled = htmlVoidTagRepair;

  yxml_init(&impl->x, impl->yxmlStack, kStackSize);
  if (htmlVoidTagRepair) yxml_foldcase(&impl->x);
  impl_ = impl;
  return true;
}

bool SaxParser::feed(const uint8_t* buf, size_t len) {
  if (!impl_) return false;
  if (!buf && len > 0) return false;
  auto* impl = static_cast<SaxParserImpl*>(impl_);

  // Dispatch one yxml token. Used from both the normal byte path and the
  // entity-flush path. Returns false on hard parse error.
  auto dispatchToken = [this, impl](yxml_ret_t r) -> bool {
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
      flushChar(impl);  // the text before the error is good
      return false;
    }
    switch (r) {
      case YXML_ELEMSTART:
        if (impl->inOpeningTag) fireStart(impl);
        flushChar(impl);
        ++impl->openElems;
        if (strlen(impl->x.elem) > kElemNameLen - 1) impl->truncFlags |= SaxParser::kTruncElemName;
        strncpy(impl->pendingElem, impl->x.elem, kElemNameLen - 1);
        impl->pendingElem[kElemNameLen - 1] = '\0';
        impl->pendingElemStart = impl->lastTagOpen;
        impl->attrCount = 0;
        impl->inOpeningTag = true;
        break;
      case YXML_ATTRSTART:
        if (impl->attrCapacity == 0) break;  // Profile::Lean: parsed by yxml, not kept, not a truncation
        if (impl->attrCount < impl->attrCapacity) {
          AttrPair& a = impl->attrs[impl->attrCount];
          if (strlen(impl->x.attr) > kElemNameLen - 1) impl->truncFlags |= SaxParser::kTruncAttrName;
          strncpy(a.name, impl->x.attr, kElemNameLen - 1);
          a.name[kElemNameLen - 1] = '\0';
          a.value[0] = '\0';
          a.valueLen = 0;
        } else {
          impl->truncFlags |= SaxParser::kTruncMaxAttrs;
        }
        break;
      case YXML_ATTRVAL:
        if (impl->attrCount < impl->attrCapacity) {
          AttrPair& a = impl->attrs[impl->attrCount];
          const char* p = impl->x.data;
          for (; *p && a.valueLen < kAttrValueLen - 1; ++p) {
            a.value[a.valueLen++] = *p;
          }
          if (*p) impl->truncFlags |= SaxParser::kTruncAttrValue;
          a.value[a.valueLen] = '\0';
        }
        break;
      case YXML_ATTREND:
        if (impl->attrCount < impl->attrCapacity) ++impl->attrCount;
        break;
      case YXML_ELEMEND:
        if (impl->inOpeningTag) fireStart(impl);
        flushChar(impl);
        if (impl->overflowDepth > 0) {
          --impl->overflowDepth;  // its start was never reported; see fireStart
        } else {
          if (impl->endCb && impl->elemDepth > 0) {
            impl->endCb(impl->userData, impl->elemStack[impl->elemDepth - 1]);
          }
          if (impl->elemDepth > 0) --impl->elemDepth;
        }
        if (impl->openElems > 0 && --impl->openElems == 0) impl->rootClosed = true;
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

  // Feed one byte to yxml and dispatch the result.
  auto feedByte = [&](unsigned char c) -> bool { return dispatchToken(yxml_parse(&impl->x, static_cast<int>(c))); };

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
    bool ok = true;
    if (place == YXML_INLITERAL || (whole && knownToYxml)) {
      ok = feedText(ref);
    } else if (place == YXML_INMARKUP) {
      // Around the root or between attributes: it means nothing, and what follows is good.
      if (!whole) ok = feedText(ref);
    } else if (whole && !number && place == YXML_INCONTENT && impl->defaultCb) {
      // The start of the element and the text before it come first.
      if (impl->inOpeningTag) {
        impl->byteOffset = static_cast<uint32_t>(impl->x.total);
        fireStart(impl);
      }
      flushChar(impl);
      impl->defaultCb(impl->userData, ref, impl->entityLen);
    } else {
      char character[8];
      const char* value = nullptr;
      if (number) {
        if (readNumber(ref, character)) value = character;
      } else if (whole) {
        value = lookupHtmlEntity(ref, static_cast<size_t>(impl->entityLen));
      }
      ok = value ? feedText(value) : feedText("&amp;") && feedText(ref + 1);
    }
    impl->x.total = sourceBytes;  // byteOffset() counts the document's bytes, not those given for them
    return ok;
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
  // is a known HTML void element and the tag isn't already self-closed, a
  // synthetic '/' is fed to yxml immediately before the real '>', turning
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
    if (!impl->voidRepairEnabled) return true;  // strict XML: never rewrite the byte stream
    if (impl->tagScan == TagScan::kNone) {
      if (c == '<') impl->tagScan = TagScan::kPendingKind;
      return true;
    }
    if (impl->tagScan == TagScan::kPendingKind) {
      if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) {
        impl->tagNameLen = 1;
        impl->tagNameBuf[0] = static_cast<char>(c);
        impl->tagScan = TagScan::kName;
      } else {
        impl->tagScan = TagScan::kNone;  // end tag / PI / comment / doctype: not our concern
      }
      return true;
    }
    if (impl->tagScan == TagScan::kName) {
      if (isTagNameByte(c)) {
        if (impl->tagNameLen < kElemNameLen - 1) impl->tagNameBuf[impl->tagNameLen++] = static_cast<char>(c);
        return true;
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
      return true;
    }
    if (c == '"' || c == '\'') {
      impl->tagQuote = static_cast<char>(c);
      impl->tagPrevSlash = false;
      return true;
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
        return feedByte('/');  // synthesize self-close before the caller feeds the real '>'
      }
      return true;
    }
    impl->tagPrevSlash = (c == '/');
    return true;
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
        if (impl->attrCount < impl->attrCapacity) {
          AttrPair& a = impl->attrs[impl->attrCount];
          const size_t take = std::min(run, kAttrValueLen - 1 - a.valueLen);
          memcpy(a.value + a.valueLen, s, take);
          a.valueLen += take;
          a.value[a.valueLen] = '\0';
          if (run > take) impl->truncFlags |= SaxParser::kTruncAttrValue;
        }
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
          if (!tagScanByte(b)) return false;
          if (!feedByte(b)) return false;
        }
        impl->voidCloseLen = 0;
        impl->voidCloseName[0] = '\0';
        if (stopped_) break;
      }
    }

    if (!tagScanByte(c)) return false;
    if (stopped_) break;

    // A reference is held back until it is whole, or shows that it is none: see takeReference.
    if (impl->entityLen > 0) {
      const bool isNameChar = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '#' ||
                              c == '_' || c == ':';
      if (isNameChar && impl->entityLen < (int)sizeof(impl->entityBuf) - 2) {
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
    if (c == '&') {
      impl->entityBuf[0] = '&';
      impl->entityLen = 1;
      continue;
    }

    // Fast-path the two most frequent tokens without entering the switch.
    // In content-heavy XHTML, YXML_CONTENT fires on almost every byte of text;
    // in structural XML, YXML_OK dominates.
    yxml_ret_t r = yxml_parse(&impl->x, static_cast<int>(c));
    if (r == YXML_OK) {
      if (isYxmlNameByte(c)) pending = Run::kName;  // a name's first byte, or one a run stopped short of
      continue;
    }
    if (r == YXML_CONTENT) {
      pending = Run::kText;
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
    if (r == YXML_ATTRVAL) pending = Run::kValue;
    if (!dispatchToken(r)) return false;
  }

  impl->sourceBase += static_cast<uint32_t>(len);
  return true;
}

bool SaxParser::finalize() {
  if (!impl_) return false;
  auto* impl = static_cast<SaxParserImpl*>(impl_);

  if (stopped_) return true;

  flushChar(impl);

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
