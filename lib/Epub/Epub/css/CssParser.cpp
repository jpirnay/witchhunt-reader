#include "CssParser.h"

#include <Arduino.h>
#include <BufferedFileIO.h>
#include <BuildArena.h>
#include <FsHelpers.h>
#include <HeapFit.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <new>
#include <optional>
#include <string_view>

#include "../CacheVersion.h"

// Sparse resident-style codec (defined below, used by lookupRules before its definition).
static size_t compressStyle(const CssStyle& s, uint8_t* out);
static void decompressStyle(const uint8_t* in, CssStyle& out);

namespace {

// Stack-allocated string buffer to avoid heap reallocations during parsing
// Provides string-like interface with fixed capacity
struct StackBuffer {
  static constexpr size_t CAPACITY = 1024;
  char data[CAPACITY];
  size_t len = 0;
  bool overflowed = false;  // set once content exceeds CAPACITY so callers can reject the whole token

  void push_back(char c) {
    if (len < CAPACITY - 1) {
      data[len++] = c;
    } else {
      overflowed = true;  // dropping this char would silently truncate — flag it instead
    }
  }

  void clear() {
    len = 0;
    overflowed = false;
  }
  bool empty() const { return len == 0; }
  size_t size() const { return len; }

  // Get string view of current content (zero-copy)
  std::string_view view() const { return std::string_view(data, len); }

  // Heap copy of the token. Kept for callers that genuinely need to own the bytes; the parse
  // loop uses view() instead — its consumers take string_view, so str()'s allocation there was
  // pure waste (one per declaration plus one per rule block, i.e. thousands of short-lived
  // blocks per stylesheet, each leaving a hole the heap never reclaims).
  std::string str() const { return std::string(data, len); }
};

// Buffer size for reading CSS files
constexpr size_t READ_BUFFER_SIZE = 512;

// Minimum free heap required to apply CSS during rendering
// If below this threshold, we skip CSS to avoid display artifacts.
#ifndef CSS_MIN_FREE_HEAP_FOR_CSS
#define CSS_MIN_FREE_HEAP_FOR_CSS (40 * 1024)
#endif

constexpr size_t MIN_FREE_HEAP_FOR_CSS = CSS_MIN_FREE_HEAP_FOR_CSS;

// Lean-mode floor (setLeanResolve): the index lives off-heap in the arena and the hot cache
// is disabled, so resolveStyle allocates only a few small transient strings. The real fault
// zone is ~13-15 KB free (see EpubReaderActivity RESIDENT_BUILD_ABORT_*), so 24 KB keeps a
// comfortable margin while letting a borrowed build (~40 KB free) resolve without degrading.
#ifndef CSS_LEAN_MIN_FREE_HEAP_FOR_CSS
#define CSS_LEAN_MIN_FREE_HEAP_FOR_CSS (24 * 1024)
#endif

constexpr size_t LEAN_MIN_FREE_HEAP_FOR_CSS = CSS_LEAN_MIN_FREE_HEAP_FOR_CSS;

// In-memory CSS rule cache sizing for disk-backed lookup mode.
// Keeps memory bounded on large books while retaining hot selectors.
#ifndef CSS_HOT_RULE_CACHE_SIZE
#define CSS_HOT_RULE_CACHE_SIZE 128
#endif

#ifndef CSS_NEGATIVE_CACHE_SIZE
#define CSS_NEGATIVE_CACHE_SIZE 256
#endif

constexpr size_t HOT_RULE_CACHE_SIZE = CSS_HOT_RULE_CACHE_SIZE;
constexpr size_t NEGATIVE_CACHE_SIZE = CSS_NEGATIVE_CACHE_SIZE;

// Maximum length for a single selector string
// Prevents parsing of extremely long or malformed selectors
constexpr size_t MAX_SELECTOR_LENGTH = 256;

constexpr size_t CSS_LENGTH_FIELD_COUNT = 11;
constexpr size_t CSS_LENGTH_BYTES = sizeof(int32_t) + sizeof(uint8_t);
// Layout: 4 enum bytes + 11 lengths + display byte + definedBits uint16 + 3 vertAlign bytes (value, defined and
//         percent flags, the length; v35) + cssFloat byte (bits 0-1 = value, bit 2 = defined; v42)
//         + smallCaps byte (bit 2 = text-emphasis defined, bits 3-6 = its mark; v31) + fontSizeMultiplier u32 +
//         fontSize flags byte + block flags byte (list-style-type / pageBreakBefore / pageBreakAfter value+defined
//         pairs; the list-style-type's upper two bits are bits 6-7; v40)
//         + visibility flags byte (colorTransparent / opacityZero / visibilityHidden value+defined pairs; v19)
//         + fontFamily hash (uint32; defined is bit 2 of the font-size flags byte; v28)
//         + line-height in ems (u32; defined is bit 3 of the font-size flags byte; v30; text-transform is bits 4-6
//           of that byte, v39)
//         Lengths are 16.16 (CssLength), the multiplier and the line-height TextScale (v37; floats before)
//         + the flow word (uint16: writing-mode, direction, text-combine-upright, unicode-bidi; packFlow; v30;
//           white-space, v35)
//         + the initial-letter byte (CssStyle::initialLetter; v35)
//         + the box (CssBox's three bytes: the borders, the background and the <hr> facts; v35)
constexpr size_t CSS_FIXED_STYLE_BYTES =
    4 * sizeof(uint8_t) + (CSS_LENGTH_FIELD_COUNT * CSS_LENGTH_BYTES) + sizeof(uint8_t) + sizeof(uint16_t) +
    3 * sizeof(uint8_t) + sizeof(uint8_t) + sizeof(uint8_t) + sizeof(uint32_t) + sizeof(uint8_t) + sizeof(uint8_t) +
    sizeof(uint8_t) + sizeof(uint32_t) + sizeof(uint32_t) + sizeof(uint16_t) + sizeof(uint8_t) + CssBox::kBytes;
static_assert(CSS_FIXED_STYLE_BYTES == 88,
              "style payload layout changed — update read/writeCssStylePayload and bump CSS_CACHE_VERSION");
// A rule record is selectorLen(2) selector order(2) payload; the order sits between selector and
// payload so a reader that has matched the selector reads the rest in one go (v22).
constexpr size_t CSS_RULE_ORDER_BYTES = sizeof(uint16_t);
// The read and write windows of endCacheCompile's copy of the staged rules into the cache.
constexpr size_t CSS_FINALIZE_WINDOW_BYTES = 2048;
// What staging a rule leaves free besides the index the rules read so far will need: the next block of stagedRules_,
// the strings of the parse, the windows above and the card's handles.
constexpr size_t CSS_COMPILE_HEAP_LEFT = 8 * 1024;

// The order a lookup's binary search wants.
template <typename Entry>
void sortByHash(Entry* const entries, const size_t count) {
  std::sort(entries, entries + count, [](const Entry& a, const Entry& b) { return a.hash < b.hash; });
}

// Specificity, packed so that comparing two values compares (ids, classes, element names) in that
// order: five bits each, the element count lowest. resolveStyle ranks a rule as
// specificity << 16 | source order (CssStyle::applyOver), so a rank is ordered by specificity first.
constexpr uint32_t SPECIFICITY_TAG = 1u;
constexpr uint32_t SPECIFICITY_CLASS = 1u << 5;
constexpr uint32_t SPECIFICITY_ID = 1u << 10;

// Cache file name (version is CssParser::CSS_CACHE_VERSION)
constexpr char rulesCache[] = "/css_rules.cache";
// What a ::first-letter rule's key ends with: its selector, normalized, and this (CssParser::resolveFirstLetterStyle).
constexpr std::string_view kFirstLetterPseudo = "::first-letter";
// Background pictures (CssParser::backgroundImageFor), when the book has any:
// version(1) + count(2) + count x {selectorLen(2) selector pathLen(2) path}.
constexpr char backgroundImagesFile[] = "/css_bg.bin";
constexpr uint8_t BACKGROUND_IMAGES_FILE_VERSION = 1;
// @font-face rules (CssParser::loadFontFaces), when the book has any: CSS_CACHE_VERSION(1), then
// one record per face to the end of the file: {weight(2) italic(1) nameLen(1) name hrefLen(1) href}.
constexpr char fontFacesFile[] = "/css_fonts.bin";
constexpr size_t MAX_FONT_FACE_TEXT = 255;  // a name or href longer than this is not recorded
constexpr char compileTempRulesCache[] = "/css_rules.compile.tmp";

// The sheet table (CssParser::sheetRanges), the end of the rules cache: sheetCount(1) importCount(1), each range
// pathHash(4) firstOrder(2) endOrder(2), each import importer(1) importedHash(4), and last the table's byte count (2),
// from which a reader finds where it starts.
constexpr size_t SHEET_TABLE_HEADER_BYTES = 2;
constexpr size_t SHEET_RANGE_BYTES = 8;
constexpr size_t SHEET_IMPORT_BYTES = 5;

// Check if character is CSS whitespace
bool isCssWhitespace(const char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }

// Resolver supports: tag, .class, tag.class, #id, tag#id
bool isSelectorUsableByResolver(std::string_view selector) {
  if (selector.empty()) {
    return false;
  }

  // Reject combinators, pseudo-classes, wildcards, and whitespace
  if (selector.find_first_of("+>:[~* ") != std::string_view::npos) {
    return false;
  }

  const size_t hashPos = selector.find('#');
  const size_t dotPos = selector.find('.');

  // Reject selectors with both # and . (too complex)
  if (hashPos != std::string_view::npos && dotPos != std::string_view::npos) {
    return false;
  }

  if (hashPos != std::string_view::npos) {
    // #id  (hashPos == 0, must have content after)
    if (hashPos == 0) {
      return selector.size() > 1 && selector.find('#', 1) == std::string_view::npos;
    }
    // tag#id (no second #, must have content after #)
    return hashPos + 1 < selector.size() && selector.find('#', hashPos + 1) == std::string_view::npos;
  }

  if (dotPos == std::string_view::npos) {
    return true;  // tag
  }

  if (dotPos == 0) {
    return selector.size() > 1 && selector.find('.', 1) == std::string_view::npos;  // .class only
  }

  // tag.class only, no additional dots
  return dotPos + 1 < selector.size() && selector.find('.', dotPos + 1) == std::string_view::npos;
}

// Where a normalized selector's ::first-letter (or CSS 2's :first-letter) begins when it ends with one, else npos.
size_t firstLetterPseudoAt(const std::string_view selector) {
  for (const std::string_view pseudo : {std::string_view("::first-letter"), std::string_view(":first-letter")}) {
    if (selector.size() > pseudo.size() && selector.substr(selector.size() - pseudo.size()) == pseudo) {
      return selector.size() - pseudo.size();
    }
  }
  return std::string_view::npos;
}

// FNV-1a 32-bit (CssParser::selectorHash, and the names of complex-rule compounds).
uint32_t fnv1a32(const std::string_view s) {
  uint32_t h = 2166136261u;
  for (const unsigned char c : s) {
    h ^= c;
    h *= 16777619u;
  }
  return h;
}

// The complex-rule table (CssParser::complexTable). Caps keep it a few KB at most; a selector
// past one is counted unsupported like any other the resolver cannot use.
constexpr size_t MAX_COMPLEX_BYTES = 4096;
constexpr uint8_t MAX_COMPLEX_COMPOUNDS = 64;  // one bit each in an element's u64 compound mask
constexpr uint8_t MAX_COMPLEX_RULES = 255;
constexpr size_t MAX_COMPOUND_CLASSES = 7;  // the low 3 bits of a compound's flags byte
constexpr size_t COMPLEX_HEADER_BYTES = 4;  // compoundCount(1) ruleCount(1) compoundBytes(2)
constexpr size_t COMPLEX_RULE_HEADER_BYTES = 6;
constexpr uint8_t COMPOUND_HAS_TAG = 0x80;
constexpr uint8_t COMPOUND_HAS_ID = 0x40;
constexpr uint8_t COMPOUND_CLASS_COUNT = 0x07;
// An element's classes past this many take no part in compound matching.
constexpr size_t MAX_ELEMENT_CLASSES = 8;
// A complex rule's steps: the compound index, and whether the step must be the parent of the one
// before it (child combinator) rather than any ancestor (descendant combinator).
constexpr uint8_t STEP_COMPOUND = 0x3F;
constexpr uint8_t STEP_CHILD = 0x40;
// A complex rule's steps byte: the step count, and whether the rule is a ::first-letter's.
constexpr uint8_t RULE_STEP_COUNT = 0x0F;
constexpr uint8_t RULE_FIRST_LETTER = 0x80;
constexpr size_t MAX_COMPLEX_STEPS = 8;

bool isNameChar(const char c) {
  return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || static_cast<unsigned char>(c) >= 0x80;
}

// Selector form of CssParser::normalizedInto: collapses whitespace the same way, but folds only element names.
// Class and id names are case-sensitive in XHTML (as Kindle, ADE and Readest match them), and folding them let The
// Anarchy's `.Dial` style its `class="dial"` speaker names. A name after `.` or `#` keeps its case to its end; any
// other name (an element name, also after a combinator: `DIV.Foo SPAN` is `div.Foo span`) folds.
void normalizedSelectorInto(const std::string_view s, std::string& out) {
  out.clear();
  out.reserve(s.size());
  bool inSpace = true;  // Start true to skip leading space
  bool inName = false;  // inside a class or id name
  for (const char c : s) {
    if (isCssWhitespace(c)) {
      if (!inSpace) {
        out.push_back(' ');
        inSpace = true;
      }
      inName = false;
      continue;
    }
    inSpace = false;
    if (c == '.' || c == '#') {
      inName = true;
    } else if (!isNameChar(c)) {
      inName = false;
    }
    out.push_back(inName ? c : static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
  }
  if (!out.empty() && out.back() == ' ') {
    out.pop_back();
  }
}

// One compound selector -- an element name or `*`, then any .class and at most one #id -- with
// its names hashed. False for anything else: an escape, an attribute or pseudo part, a combinator.
struct Compound {
  uint8_t flags = 0;
  uint32_t tag = 0;
  uint32_t id = 0;
  uint32_t classes[MAX_COMPOUND_CLASSES] = {};

  uint8_t classCount() const { return flags & COMPOUND_CLASS_COUNT; }
  uint32_t specificity() const {
    return ((flags & COMPOUND_HAS_ID) ? SPECIFICITY_ID : 0) + classCount() * SPECIFICITY_CLASS +
           ((flags & COMPOUND_HAS_TAG) ? SPECIFICITY_TAG : 0);
  }
  // The table form: flags, then the names it has, classes sorted.
  size_t serialize(uint8_t* out) const {
    uint8_t* p = out;
    *p++ = flags;
    if (flags & COMPOUND_HAS_TAG) p = static_cast<uint8_t*>(std::memcpy(p, &tag, 4)) + 4;
    if (flags & COMPOUND_HAS_ID) p = static_cast<uint8_t*>(std::memcpy(p, &id, 4)) + 4;
    for (uint8_t i = 0; i < classCount(); ++i) p = static_cast<uint8_t*>(std::memcpy(p, &classes[i], 4)) + 4;
    return static_cast<size_t>(p - out);
  }
};
constexpr size_t MAX_COMPOUND_BYTES = 1 + 4 + 4 + 4 * MAX_COMPOUND_CLASSES;

bool parseCompound(const std::string_view text, Compound& out) {
  out = Compound{};
  if (text.empty()) return false;
  size_t i = 0;
  if (text[0] == '*') {
    i = 1;
  } else {
    while (i < text.size() && isNameChar(text[i])) ++i;
    if (i > 0) {
      out.flags |= COMPOUND_HAS_TAG;
      out.tag = fnv1a32(text.substr(0, i));
    }
  }
  uint8_t classCount = 0;
  while (i < text.size()) {
    const char marker = text[i++];
    const size_t start = i;
    while (i < text.size() && isNameChar(text[i])) ++i;
    if (i == start) return false;
    const uint32_t name = fnv1a32(text.substr(start, i - start));
    if (marker == '#' && !(out.flags & COMPOUND_HAS_ID)) {
      out.flags |= COMPOUND_HAS_ID;
      out.id = name;
    } else if (marker == '.' && classCount < MAX_COMPOUND_CLASSES) {
      out.classes[classCount++] = name;
    } else {
      return false;
    }
  }
  std::sort(out.classes, out.classes + classCount);
  out.flags |= classCount;
  return true;
}

uint16_t readU16(const uint8_t* p) {
  uint16_t v;
  std::memcpy(&v, p, sizeof(v));
  return v;
}

size_t compoundSize(const uint8_t flags) {
  return 1 + ((flags & COMPOUND_HAS_TAG) ? 4 : 0) + ((flags & COMPOUND_HAS_ID) ? 4 : 0) +
         4 * (flags & COMPOUND_CLASS_COUNT);
}

// Bounds-checks a table read from the cache, so a damaged file cannot send the per-element scan
// past its end.
bool complexTableValid(const uint8_t* table, const size_t bytes) {
  if (bytes < COMPLEX_HEADER_BYTES) return false;
  size_t pos = COMPLEX_HEADER_BYTES;
  for (uint8_t i = 0; i < table[0]; ++i) {
    if (pos >= bytes) return false;
    pos += compoundSize(table[pos]);
  }
  if (pos != COMPLEX_HEADER_BYTES + readU16(table + 2)) return false;
  for (uint8_t r = 0; r < table[1]; ++r) {
    if (pos + COMPLEX_RULE_HEADER_BYTES > bytes) return false;
    if ((table[pos + 4] & ~(RULE_STEP_COUNT | RULE_FIRST_LETTER)) != 0) return false;
    const uint8_t steps = table[pos + 4] & RULE_STEP_COUNT;
    const uint8_t styleLen = table[pos + 5];
    if (steps == 0 || pos + COMPLEX_RULE_HEADER_BYTES + steps + styleLen > bytes) return false;
    for (uint8_t s = 0; s < steps; ++s) {
      if ((table[pos + COMPLEX_RULE_HEADER_BYTES + s] & STEP_COMPOUND) >= table[0]) return false;
    }
    pos += COMPLEX_RULE_HEADER_BYTES + steps + styleLen;
  }
  return pos == bytes;
}

// FNV-1a of the lowercased name, without building the lowercase copy.
uint32_t fnv1a32Lower(const std::string_view s) {
  uint32_t h = 2166136261u;
  for (const char c : s) {
    h ^= static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(c)));
    h *= 16777619u;
  }
  return h;
}

// The specificity of a selector is the sum of its compounds', field by field, each field
// saturating at its five bits.
uint32_t addSpecificity(const uint32_t a, const uint32_t b) {
  uint32_t sum = 0;
  for (int shift = 0; shift <= 10; shift += 5) {
    sum |= std::min<uint32_t>(31, ((a >> shift) & 31) + ((b >> shift) & 31)) << shift;
  }
  return sum;
}

// Whether a complex rule's ancestor steps (steps[1..count)) sit on the element's ancestors, whose
// compound masks are masks[0..depth), masks[depth - 1] the parent. Right to left: a run of child
// steps must sit on consecutive ancestors, and a descendant step starts a run that may sit on any
// ancestor above the last one matched. Placing each run as near as it fits leaves the most
// ancestors to the runs further left, so the first fit is the answer and nothing backtracks:
// linear in depth x steps whatever the sheet.
bool chainMatches(const uint8_t* steps, const uint8_t count, const uint64_t* masks, size_t depth) {
  for (uint8_t i = 1; i < count;) {
    uint8_t end = i + 1;
    while (end < count && (steps[end] & STEP_CHILD)) ++end;
    const size_t run = end - i;
    // The run with step i on masks[top], step i + k on masks[top - k].
    const auto runAt = [&](const size_t top) {
      if (top + 1 < run) return false;
      for (size_t k = 0; k < run; ++k) {
        if (!((masks[top - k] >> (steps[i + k] & STEP_COMPOUND)) & 1u)) return false;
      }
      return true;
    };
    if (depth == 0) return false;
    size_t top = depth - 1;
    if (steps[i] & STEP_CHILD) {
      if (!runAt(top)) return false;
    } else {
      while (!runAt(top)) {
        if (top == 0) return false;
        --top;
      }
    }
    depth = top + 1 - run;
    i = end;
  }
  return true;
}

// Each name of a class attribute, as written: class names are case-sensitive (normalizedSelectorInto).
template <typename Fn>
void forEachClassToken(const std::string& classAttr, std::string& tokenBuf, Fn&& fn) {
  size_t i = 0;
  while (i < classAttr.size()) {
    while (i < classAttr.size() && isCssWhitespace(classAttr[i])) {
      ++i;
    }
    if (i >= classAttr.size()) {
      break;
    }

    const size_t start = i;
    while (i < classAttr.size() && !isCssWhitespace(classAttr[i])) {
      ++i;
    }

    tokenBuf.assign(classAttr, start, i - start);
    fn(tokenBuf);
  }
}

std::string_view stripTrailingImportant(std::string_view value) {
  constexpr std::string_view IMPORTANT = "!important";

  while (!value.empty() && isCssWhitespace(value.back())) {
    value.remove_suffix(1);
  }

  if (value.size() < IMPORTANT.size()) {
    return value;
  }

  const size_t suffixPos = value.size() - IMPORTANT.size();
  if (value.substr(suffixPos) != IMPORTANT) {
    return value;
  }

  value.remove_suffix(IMPORTANT.size());
  while (!value.empty() && isCssWhitespace(value.back())) {
    value.remove_suffix(1);
  }
  return value;
}

std::string_view trimCss(std::string_view v) {
  while (!v.empty() && isCssWhitespace(v.front())) v.remove_prefix(1);
  while (!v.empty() && isCssWhitespace(v.back())) v.remove_suffix(1);
  return v;
}

// `lower` is lowercase: compares `a` to it ignoring ASCII case.
bool equalsIgnoreCase(const std::string_view a, const std::string_view lower) {
  if (a.size() != lower.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(a[i])) != lower[i]) return false;
  }
  return true;
}

// Where lowercase `needle` first occurs in `hay`, ignoring ASCII case.
size_t findIgnoreCase(const std::string_view hay, const std::string_view needle) {
  if (needle.size() > hay.size()) return std::string_view::npos;
  for (size_t i = 0; i + needle.size() <= hay.size(); ++i) {
    size_t k = 0;
    while (k < needle.size() && std::tolower(static_cast<unsigned char>(hay[i + k])) == needle[k]) ++k;
    if (k == needle.size()) return i;
  }
  return std::string_view::npos;
}

std::string_view unquoteCss(std::string_view v) {
  v = trimCss(v);
  if (v.size() >= 2 && (v.front() == '"' || v.front() == '\'') && v.back() == v.front()) {
    v = trimCss(v.substr(1, v.size() - 2));
  }
  return v;
}

// Takes the first `name: value` declaration off `rest` (a block's ';'-separated declarations),
// both trimmed. A declaration without a colon is passed over; false when none is left.
bool nextDeclaration(std::string_view& rest, std::string_view& name, std::string_view& value) {
  while (!rest.empty()) {
    const std::string_view decl(rest.data(), std::min(rest.find(';'), rest.size()));
    rest.remove_prefix(std::min(decl.size() + 1, rest.size()));
    const size_t colon = decl.find(':');
    if (colon == std::string_view::npos) continue;
    name = trimCss(std::string_view(decl.data(), colon));
    value = trimCss(std::string_view(decl.data() + colon + 1, decl.size() - colon - 1));
    return true;
  }
  return false;
}

// A font-family list (normalized text) as CssStyle::fontFamily keeps it: the first family hashed, 0 when it is a
// generic family or a keyword, which leave the text in the reader's font; with the list's first generic serif or
// sans-serif in the low bits (CssFontFamily). Ported from crosspoint-reader PR #3934 (Justin Mitchell,
// @itsthisjustin); the generic fallback is ours.
uint32_t firstFontFamily(std::string_view value) {
  constexpr std::string_view GENERIC[] = {"serif",   "sans-serif", "monospace", "cursive",  "fantasy",
                                          "inherit", "initial",    "unset",     "system-ui"};
  constexpr size_t kNotGeneric = sizeof(GENERIC) / sizeof(GENERIC[0]);
  uint32_t identity = 0;
  for (bool first = true;; first = false) {
    const size_t comma = value.find(',');
    const std::string_view name = unquoteCss(value.substr(0, comma));
    size_t generic = 0;
    while (generic < kNotGeneric && name != GENERIC[generic]) ++generic;
    if (generic < 2) return identity | static_cast<uint32_t>(generic + 1);  // CssFontFamily::kSerif, kSansSerif
    if (first && generic == kNotGeneric && !name.empty()) identity = CssParser::fontFamilyHash(name);
    if (generic < kNotGeneric || comma == std::string_view::npos) return identity;
    value.remove_prefix(comma + 1);
  }
}

}  // anonymous namespace

// FNV-1a 32-bit hash — no heap, good distribution over short selector strings.
// 32 bits keep the selector index at 8 bytes/entry; collisions are resolved by
// verifying the on-disk selector string in readRuleFromDiskAtOffset().
uint32_t CssParser::selectorHash(std::string_view s) { return fnv1a32(s); }

// String utilities implementation

std::string CssParser::normalized(const std::string& s) {
  std::string result;
  result.reserve(s.size());

  bool inSpace = true;  // Start true to skip leading space
  for (const char c : s) {
    if (isCssWhitespace(c)) {
      if (!inSpace) {
        result.push_back(' ');
        inSpace = true;
      }
    } else {
      result.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
      inSpace = false;
    }
  }

  // Remove trailing space
  while (!result.empty() && (result.back() == ' ' || result.back() == '\n')) {
    result.pop_back();
  }
  return result;
}

void CssParser::normalizedInto(const std::string_view s, std::string& out) {
  out.clear();
  out.reserve(s.size());

  bool inSpace = true;  // Start true to skip leading space
  for (const char c : s) {
    if (isCssWhitespace(c)) {
      if (!inSpace) {
        out.push_back(' ');
        inSpace = true;
      }
    } else {
      out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
      inSpace = false;
    }
  }

  if (!out.empty() && out.back() == ' ') {
    out.pop_back();
  }
}

std::vector<std::string> CssParser::splitWhitespace(const std::string& s) {
  std::vector<std::string> parts;
  size_t start = 0;
  bool inWord = false;

  for (size_t i = 0; i <= s.size(); ++i) {
    const bool isSpace = i == s.size() || isCssWhitespace(s[i]);
    if (isSpace && inWord) {
      parts.push_back(s.substr(start, i - start));
      inWord = false;
    } else if (!isSpace && !inWord) {
      start = i;
      inWord = true;
    }
  }
  return parts;
}

// Property value interpreters
//
// These take a std::string_view and do NOT normalize. Every caller already passes normalized
// text: parseDeclarationIntoStyle fills propValueBuf via normalizedInto(), splitOnChar()
// normalizes each part it emits, and splitWhitespace() splits an already-normalized string on
// single spaces. normalized() is idempotent (lowercase + collapse whitespace + trim), so the
// re-normalization these used to do was provably a no-op that cost one heap string per call.
//
// That waste is not free even though CSS compiles once per book: on a no-compaction heap the
// holes a short-lived string leaves are permanent for the session, so first-open churn is still
// there when a later chapter needs a contiguous block.

CssTextAlign CssParser::interpretAlignment(const std::string_view v) {
  if (v == "inherit") return CssTextAlign::Inherit;
  if (v == "left") return CssTextAlign::Left;
  if (v == "right") return CssTextAlign::Right;
  if (v == "start") return CssTextAlign::Start;  // left or right by the element's direction: CssStyle::resolveLogical
  if (v == "end") return CssTextAlign::End;
  if (v == "center") return CssTextAlign::Center;
  if (v == "justify") return CssTextAlign::Justify;

  return CssTextAlign::Left;
}

CssFontStyle CssParser::interpretFontStyle(const std::string_view v) {
  if (v == "inherit") return CssFontStyle::Inherit;
  if (v == "italic" || v == "oblique") return CssFontStyle::Italic;
  return CssFontStyle::Normal;
}

CssFontWeight CssParser::interpretFontWeight(const std::string_view v) {
  // Named values
  if (v == "inherit") return CssFontWeight::Inherit;
  if (v == "bold" || v == "bolder") return CssFontWeight::Bold;
  if (v == "normal" || v == "lighter") return CssFontWeight::Normal;

  // Numeric values: 100-900, 400 being normal and 700 bold. There is a regular and a bold face to set them in, and CSS
  // takes the bold one for a weight above 500 (CSS Fonts 4, font matching).
  // Parsed digit-by-digit rather than via strtol so no NUL-terminated copy is needed; the
  // range is 3 digits, so overflow is not a concern once the length is bounded.
  if (v.empty() || v.size() > 4) return CssFontWeight::Normal;
  long numericWeight = 0;
  for (const char c : v) {
    if (c < '0' || c > '9') return CssFontWeight::Normal;  // not a pure number (e.g. "inherit")
    numericWeight = numericWeight * 10 + (c - '0');
  }
  return numericWeight > 500 ? CssFontWeight::Bold : CssFontWeight::Normal;
}

std::optional<uint8_t> CssParser::parseTextEmphasisStyle(const std::string_view value) {
  uint8_t shape = TextEmphasis::None;
  bool open = false;
  bool filled = false;
  bool none = false;
  size_t pos = 0;
  while (pos < value.size()) {
    while (pos < value.size() && isCssWhitespace(value[pos])) ++pos;
    const size_t start = pos;
    while (pos < value.size() && !isCssWhitespace(value[pos])) ++pos;
    const std::string_view word = value.substr(start, pos - start);
    if (word.empty()) break;
    if (word.front() == '"' || word.front() == '\'') return std::nullopt;  // a string mark
    if (word == "none") {
      none = true;
    } else if (word == "open") {
      open = true;
    } else if (word == "filled") {
      filled = true;
    } else if (word == "dot") {
      shape = TextEmphasis::Dot;
    } else if (word == "circle") {
      shape = TextEmphasis::Circle;
    } else if (word == "double-circle") {
      shape = TextEmphasis::DoubleCircle;
    } else if (word == "triangle") {
      shape = TextEmphasis::Triangle;
    } else if (word == "sesame") {
      shape = TextEmphasis::Sesame;
    }
    // Anything else is the shorthand's colour.
  }
  if (none) return static_cast<uint8_t>(0);
  if (shape == TextEmphasis::None) {
    // A fill alone names the default shape, a circle in horizontal text.
    if (!open && !filled) return std::nullopt;
    shape = TextEmphasis::Circle;
  }
  return static_cast<uint8_t>(shape | (open ? TextEmphasis::kOpen : 0));
}

CssTextDecoration CssParser::interpretDecoration(const std::string_view v) {
  // text-decoration can have multiple space-separated values
  const bool underline = v.find("underline") != std::string_view::npos;
  const bool lineThrough = v.find("line-through") != std::string_view::npos;
  uint8_t result = 0;
  if (underline) result |= static_cast<uint8_t>(CssTextDecoration::Underline);
  if (lineThrough) result |= static_cast<uint8_t>(CssTextDecoration::LineThrough);
  return static_cast<CssTextDecoration>(result);
}

CssLength CssParser::interpretLength(const std::string_view val) {
  CssLength result;
  tryInterpretLength(val, result);
  return result;
}

namespace {
// A length's number, read exactly, and its unit as written (the text after the number: "em", "%", nothing). The number
// is what leads up to the first character that is no digit, point or sign, as CSS lengths are written; false when no
// number starts it (auto, inherit, initial).
bool splitLength(const std::string_view v, CssNumber& number, std::string_view& unit) {
  size_t unitStart = v.size();
  for (size_t i = 0; i < v.size(); ++i) {
    const char c = v[i];
    if (!std::isdigit(static_cast<unsigned char>(c)) && c != '.' && c != '-' && c != '+') {
      unitStart = i;
      break;
    }
  }
  // Anything this long is no length.
  if (unitStart == 0 || unitStart >= 24) return false;
  unit = v.substr(unitStart);
  return CssNumber::parse(v.substr(0, unitStart), number, /*exponent=*/false) != 0;
}

// vw, vh, vmin and vmax. The small, large and dynamic forms (svh, lvw, dvmin, ...) differ only where a browser's
// toolbars come and go; a page has none, so each is its plain unit. Keeping vh and vw as units of the page rather than
// pixels is the idea of CrossInk commit dbfaf99ee (Julia Nguyen), which did it for an image's width and height.
bool viewportUnit(std::string_view unit, CssUnit& out) {
  if (unit.size() > 2 && (unit[0] == 's' || unit[0] == 'l' || unit[0] == 'd') && unit[1] == 'v') unit.remove_prefix(1);
  if (unit == "vw") {
    out = CssUnit::ViewportWidth;
  } else if (unit == "vh") {
    out = CssUnit::ViewportHeight;
  } else if (unit == "vmin") {
    out = CssUnit::ViewportMin;
  } else if (unit == "vmax") {
    out = CssUnit::ViewportMax;
  } else {
    return false;
  }
  return true;
}
}  // namespace

bool CssParser::tryInterpretLength(const std::string_view v, CssLength& out) {
  // Was three heap strings per call — normalized(val) plus a substr for each of the number and
  // unit halves — on a function invoked for every margin/padding/indent in the sheet (and four
  // times over for each shorthand). Now zero: the input is already normalized (see the note
  // above the interpreters) and both halves are views into it.
  CssNumber number;
  std::string_view unitPart;
  if (!splitLength(v, number, unitPart)) {
    out = CssLength{};
    return false;
  }

  auto unit = CssUnit::Pixels;
  if (unitPart == "em") {
    unit = CssUnit::Em;
  } else if (unitPart == "rem") {
    unit = CssUnit::Rem;
  } else if (unitPart == "pt") {
    unit = CssUnit::Points;
  } else if (unitPart == "%") {
    unit = CssUnit::Percent;
  } else if (!viewportUnit(unitPart, unit)) {
    unit = CssUnit::Pixels;  // px, and the units read as it (ex, ch, cm, ...), as they always have been
  }

  out = CssLength::of(number, unit);
  return true;
}

bool CssParser::interpretVerticalAlignLength(const std::string_view v, int8_t& shift, bool& percent) {
  // The units a formula image's offset comes in. Everything but % in sixteenths of an em: px and pt at CSS's 16 px
  // medium, as interpretLineHeight takes them, and ex as half an em; rounded, and clamped to what a byte holds (about
  // eight ems either way). A length that rounds to nothing is not kept, as before lengths were read: it is the
  // baseline anyway, and kept it would cancel a <sup>'s raise.
  CssNumber number;
  std::string_view unit;
  if (!splitLength(v, number, unit)) return false;
  // The length in sixteenths, exactly: number x times / per.
  int64_t times = 1;
  int64_t per = 1;
  percent = false;
  if (unit == "em" || unit == "rem") {
    times = 16;
  } else if (unit == "ex") {
    times = 8;
  } else if (unit == "pt") {
    times = 4;
    per = 3;
  } else if (unit == "%") {
    percent = true;
  } else if (unit != "px") {
    return false;
  }
  const CssNumber sixteenths{number.num * times, number.den * per};
  const int64_t rounded = sixteenths.num > 127 * sixteenths.den    ? 127
                          : sixteenths.num < -127 * sixteenths.den ? -127
                                                                   : sixteenths.rounded();
  if (rounded == 0) return false;
  shift = static_cast<int8_t>(rounded);
  return true;
}

bool CssParser::interpretWritingMode(const std::string_view v, CssWritingMode& out) {
  // The SVG 1.1 and IE values CSS Writing Modes 3 maps, and the sideways modes by the block direction they share.
  if (v == "horizontal-tb" || v == "lr" || v == "lr-tb" || v == "rl" || v == "rl-tb" || v == "initial") {
    out = CssWritingMode::HorizontalTb;
  } else if (v == "vertical-rl" || v == "tb" || v == "tb-rl" || v == "sideways-rl") {
    out = CssWritingMode::VerticalRl;
  } else if (v == "vertical-lr" || v == "tb-lr" || v == "sideways-lr") {
    out = CssWritingMode::VerticalLr;
  } else {
    return false;  // inherit, unset, revert and the unknown: the parent's mode
  }
  return true;
}

bool CssParser::interpretTextCombine(const std::string_view v, CssTextCombine& out) {
  // text-combine-upright: none | all | digits [2-4]; -webkit-text-combine and -epub-text-combine: horizontal [n];
  // -ms-text-combine-horizontal takes the unprefixed values.
  if (v == "none" || v == "initial") {
    out = CssTextCombine::None;
    return true;
  }
  if (v == "all" || v == "horizontal") {
    out = CssTextCombine::All;
    return true;
  }
  const auto digits = [&out](const std::string_view count) {
    const int n = count.empty() ? 2 : (count.size() == 1 ? count[0] - '0' : 0);  // `digits` alone is two
    if (n < 2 || n > 4) return false;
    out = static_cast<CssTextCombine>(static_cast<int>(CssTextCombine::Digits2) + n - 2);
    return true;
  };
  if (v == "digits") return digits({});
  if (v.substr(0, 7) == "digits ") return digits(v.substr(7));
  if (v.substr(0, 11) == "horizontal ") return digits(v.substr(11));
  return false;
}

bool CssParser::interpretDirection(const std::string_view v, CssDirection& out) {
  if (v == "ltr" || v == "initial") {
    out = CssDirection::Ltr;
  } else if (v == "rtl") {
    out = CssDirection::Rtl;
  } else {
    return false;  // auto exists only for the HTML dir attribute
  }
  return true;
}

bool CssParser::interpretUnicodeBidi(std::string_view v, CssUnicodeBidi& out) {
  if (v.substr(0, 8) == "-webkit-") v.remove_prefix(8);  // the old prefixed values
  if (v.substr(0, 5) == "-moz-") v.remove_prefix(5);
  if (v == "normal" || v == "initial") {
    out = CssUnicodeBidi::Normal;
  } else if (v == "embed") {
    out = CssUnicodeBidi::Embed;
  } else if (v == "isolate") {
    out = CssUnicodeBidi::Isolate;
  } else if (v == "bidi-override") {
    out = CssUnicodeBidi::BidiOverride;
  } else if (v == "isolate-override") {
    out = CssUnicodeBidi::IsolateOverride;
  } else if (v == "plaintext") {
    out = CssUnicodeBidi::Plaintext;
  } else {
    return false;
  }
  return true;
}

bool CssParser::interpretWhiteSpace(std::string_view v, CssWhiteSpace& out) {
  if (v == "-moz-pre-wrap" || v == "-pre-wrap" || v == "-o-pre-wrap") v = "pre-wrap";  // the old prefixed spellings
  if (v == "normal" || v == "initial") {
    out = CssWhiteSpace::Normal;
  } else if (v == "nowrap") {
    out = CssWhiteSpace::Nowrap;
  } else if (v == "pre") {
    out = CssWhiteSpace::Pre;
  } else if (v == "pre-wrap") {
    out = CssWhiteSpace::PreWrap;
  } else if (v == "pre-line") {
    out = CssWhiteSpace::PreLine;
  } else if (v == "break-spaces") {
    out = CssWhiteSpace::BreakSpaces;
  } else {
    return false;
  }
  return true;
}

bool CssParser::interpretTextTransform(const std::string_view v, CssTextTransform& out) {
  if (v == "none" || v == "initial") {
    out = CssTextTransform::None;
  } else if (v == "uppercase") {
    out = CssTextTransform::Uppercase;
  } else if (v == "lowercase") {
    out = CssTextTransform::Lowercase;
  } else if (v == "capitalize") {
    out = CssTextTransform::Capitalize;
  } else {
    return false;
  }
  return true;
}

bool CssParser::interpretInitialLetter(const std::string_view v, uint8_t& out) {
  if (v == "normal" || v == "initial") {
    out = CssInitialLetter::kNormal;
    return true;
  }
  // The size, a number of lines, and the sink: an integer, `drop` (as deep as the letter is tall) or `raise` (one
  // line); the keyword may come first.
  std::string_view size = v;
  std::string_view sink;
  if (const size_t space = v.find(' '); space != std::string_view::npos) {
    size = v.substr(0, space);
    sink = trimCss(v.substr(space + 1));
    if (size == "drop" || size == "raise") std::swap(size, sink);
  }
  // The whole of `text` a number.
  const auto number = [](const std::string_view text, CssNumber& value) {
    return !text.empty() && text.size() < 16 && CssNumber::parse(text, value) == text.size();
  };
  CssNumber lines;
  if (!number(size, lines) || lines.num < lines.den) return false;  // below 1
  uint8_t sinkLines = 0;                                            // as deep as the letter is tall
  if (sink == "raise") {
    sinkLines = 1;
  } else if (!sink.empty() && sink != "drop") {
    CssNumber k;
    if (!number(sink, k) || k.num < k.den || !k.whole()) return false;
    sinkLines = static_cast<uint8_t>(std::min<int64_t>(k.num / k.den, CssInitialLetter::kMaxLines));
  }
  out = CssInitialLetter::pack(static_cast<uint8_t>(std::min<int64_t>(lines.rounded(), CssInitialLetter::kMaxLines)),
                               sinkLines);
  return true;
}

bool CssParser::interpretLineHeight(const std::string_view v, TextScale& em) {
  // A multiple of the element's font size, as CSS has it. px and pt are taken at CSS's 16 px medium, so a book written
  // in pixels keeps its ratio to the text. Clamped to what a page can sensibly show; zero and below are not a value.
  // normal, which is also the initial value, is 0: declared, so that it takes a lower rule's or a parent's value off.
  if (v == "normal" || v == "initial") {
    em = TextScale::fromRaw(0);
    return true;
  }
  CssNumber number;
  std::string_view unit;
  if (!splitLength(v, number, unit)) return false;
  int64_t per = 1;
  if (unit == "%") {
    per = 100;
  } else if (unit == "px") {
    per = 16;
  } else if (unit == "pt") {
    per = 12;
  } else if (!unit.empty() && unit != "em" && unit != "rem") {
    return false;
  }
  if (number.num <= 0) return false;
  em = std::max(TextScale::percent(50), std::min(TextScale::ratio(4, 1), number.scale(per)));
  return true;
}

bool CssParser::interpretImageSize(const std::string_view v, CssLength& out) {
  if (tryInterpretLength(v, out)) return true;

  // `auto` has to CLEAR a length set earlier in the cascade, not be dropped as unparseable.
  // `img { height: 100%; ...; height: auto; width: 100% }` is a common EPUB idiom (it is what
  // sent us here): ignoring the `auto` left the 100% standing, so a wide picture got an image
  // box the full height of the viewport and only the top of it was ever drawn.
  // inherit is excluded on purpose: width/height are not inherited properties, so it is not
  // equivalent to auto and we keep ignoring it.
  if (v == "auto" || v == "initial" || v == "unset" || v == "revert") {
    out = CssLength{0, CssUnit::Auto};
    return true;
  }
  return false;
}

// Declaration parsing

namespace {
// "0", "0.0", ".0", "0%" -> true. No strtof: it is locale-sensitive and this only has to recognise
// zero. Leading/trailing spaces tolerated because the value inside rgba( ... ) is not re-normalised.
bool isZeroNumber(std::string_view s) {
  while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
  while (!s.empty() && (s.back() == ' ' || s.back() == '%')) s.remove_suffix(1);
  if (s.empty()) return false;
  bool sawDigit = false;
  for (const char c : s) {
    if (c == '0')
      sawDigit = true;
    else if (c != '.')
      return false;
  }
  return sawDigit;
}

// A colour value that paints nothing: the keyword, an rgba()/hsla() with alpha 0, or a hex
// colour with an alpha channel of 00 (#rrggbb00, #rgb0). Six-digit hex has no alpha, so
// #000000 is opaque black even though it ends in "00". Values are already lowercased.
// A value that keeps what the cascade gave the element, rather than saying anything of its own.
bool isCascadeKeyword(const std::string_view v) {
  return v.empty() || v == "inherit" || v == "initial" || v == "unset" || v == "revert";
}

// One token of a border value that draws nothing: none, hidden, or a width of zero (0, 0px, 0.0em).
bool isNoBorderToken(const std::string_view t) {
  if (t == "none" || t == "hidden") return true;
  size_t digits = 0;
  while (digits < t.size() && (t[digits] == '0' || t[digits] == '.')) ++digits;
  return digits > 0 && (digits == t.size() || std::isalpha(static_cast<unsigned char>(t[digits])));
}

// Whether a normalized border value draws nothing. A shorthand needs one such token (`currentColor none medium`); the
// per-side lists of border-style and border-width need all of them (`0 0 1px` is a line).
bool borderDrawsNothing(const std::string_view v, const bool shorthand) {
  bool any = false;
  bool all = true;
  size_t start = 0;
  while (start <= v.size()) {
    const size_t end = std::min(v.find(' ', start), v.size());
    const bool noBorder = isNoBorderToken(v.substr(start, end - start));
    any = any || noBorder;
    all = all && noBorder;
    start = end + 1;
  }
  return shorthand ? any : all;
}

bool isTransparentColour(const std::string_view v) {
  if (v == "transparent") return true;
  if ((v.rfind("rgba(", 0) == 0 || v.rfind("hsla(", 0) == 0) && v.back() == ')') {
    const size_t lastComma = v.rfind(',');
    if (lastComma == std::string_view::npos) return false;
    return isZeroNumber(v.substr(lastComma + 1, v.size() - lastComma - 2));
  }
  if (!v.empty() && v.front() == '#') {
    if (v.size() == 9) return v[7] == '0' && v[8] == '0';
    if (v.size() == 5) return v[4] == '0';
  }
  return false;
}

// The border and background interpreters below are ported from crosspoint-reader PR #3891 (Justin Mitchell,
// @itsthisjustin): its widths and line styles, and its luminance test for a background, which shades light colours
// only and lets white through. Reworked here for CssBox's longhands and their cascade, for invalid declarations, for a
// border the paper shows as white, and for dark backgrounds, which are shaded too.

// The top-level tokens of a normalized value: split at spaces, but not inside parentheses, so `rgb(0, 0, 0)` and
// `url(a b.png)` stay whole. Stops early when `fn` returns false.
template <typename Fn>
void forEachValueToken(const std::string_view v, Fn&& fn) {
  int depth = 0;
  size_t start = 0;
  for (size_t i = 0; i <= v.size(); ++i) {
    const char c = i < v.size() ? v[i] : ' ';
    if (c == '(') ++depth;
    if (c == ')' && depth > 0) --depth;
    if (c != ' ' || depth > 0) continue;
    if (i > start && !fn(v.substr(start, i - start))) return;
    start = i + 1;
  }
}

// A decimal number at the start of `t` in hundredths (`1.5` is 150, `.25` is 25), and what follows it in `unit`.
// Integers only: the C3 has no FPU, and these values need no more than two decimals. False when no digit starts it.
bool parseHundredths(const std::string_view t, int& hundredths, std::string_view& unit) {
  size_t i = 0;
  int whole = 0;
  int fraction = 0;
  int scale = 100;
  bool digits = false;
  for (; i < t.size() && t[i] >= '0' && t[i] <= '9'; ++i, digits = true)
    whole = std::min(whole * 10 + (t[i] - '0'), 99999);
  if (i < t.size() && t[i] == '.') {
    for (++i; i < t.size() && t[i] >= '0' && t[i] <= '9'; ++i, digits = true) {
      if (scale > 1) fraction += (t[i] - '0') * (scale /= 10);
    }
  }
  if (!digits) return false;
  hundredths = whole * 100 + fraction;
  unit = t.substr(i);
  return true;
}

// The perceived brightness (0-255, the Rec. 601 weights) of a colour token as it shows on white paper: hex, rgb(),
// rgba(), hsl(), hsla(), and the near-white names; another name is a colour of unknown shade (kSomeColour). -1 when
// the token is no colour. An alpha below 1 blends the colour with the white page, as a browser shows it. An hsl()
// colour is taken by its lightness, which is its brightness when it is gray and close to it near white, the one shade
// this has to tell.
constexpr int kSomeColour = 128;
int colourLuminance(const std::string_view t) {
  // r, g, b 0-255; alpha 0-100.
  const auto luminance = [](const int r, const int g, const int b, const int alpha) {
    const int y = (299 * r + 587 * g + 114 * b) / 1000;
    return (alpha * y + (100 - alpha) * 255) / 100;
  };
  if (!t.empty() && t.front() == '#') {
    const std::string_view hex = t.substr(1);
    const auto nibble = [](const char c) {
      if (c >= '0' && c <= '9') return c - '0';
      return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
    };
    int c[4] = {0, 0, 0, 255};
    const size_t channels = hex.size() == 3 || hex.size() == 6 ? 3 : (hex.size() == 4 || hex.size() == 8 ? 4 : 0);
    if (channels == 0) return -1;
    const bool shortForm = hex.size() <= 4;
    for (size_t i = 0; i < channels; ++i) {
      const int hi = nibble(hex[shortForm ? i : 2 * i]);
      const int lo = nibble(hex[shortForm ? i : 2 * i + 1]);
      if (hi < 0 || lo < 0) return -1;
      c[i] = hi * 16 + lo;
    }
    return luminance(c[0], c[1], c[2], c[3] * 100 / 255);
  }
  const size_t open = t.find('(');
  if (open != std::string_view::npos) {
    const std::string_view fn = t.substr(0, open);
    const bool rgb = fn == "rgb" || fn == "rgba";
    if ((!rgb && fn != "hsl" && fn != "hsla") || t.back() != ')') return -1;
    // Commas, spaces and the slash before an alpha all separate components. Each is kept in its own range: a channel
    // 0-255 (or %), hsl's saturation and lightness 0-100, an alpha 0-100 (from 0-1 or %); the hue is not needed.
    int v[4] = {0, 0, 0, 100};
    int count = 0;
    const std::string_view args = t.substr(open + 1, t.size() - open - 2);
    size_t start = 0;
    for (size_t i = 0; i <= args.size() && count < 4; ++i) {
      if (i < args.size() && args[i] != ',' && args[i] != ' ' && args[i] != '/') continue;
      const std::string_view part = args.substr(start, i - start);
      start = i + 1;
      if (part.empty()) continue;
      int hundredths = 0;
      std::string_view unit;
      if (!parseHundredths(part, hundredths, unit)) return -1;
      const bool percent = unit == "%";
      int value = 0;
      int limit = 100;
      if (count == 3) {
        value = percent ? hundredths / 100 : hundredths;  // 50% or 0.5 both 50
      } else if (rgb) {
        value = percent ? hundredths * 255 / 10000 : hundredths / 100;
        limit = 255;
      } else {
        value = hundredths / 100;  // the hue's degrees, or a percent
        limit = count == 0 ? 360 : 100;
      }
      v[count++] = std::max(0, std::min(value, limit));
    }
    if (count < 3) return -1;
    if (rgb) return luminance(v[0], v[1], v[2], v[3]);
    const int lightness = std::min(v[2], 100) * 255 / 100;
    return luminance(lightness, lightness, lightness, v[3]);
  }
  // The names that are white on paper; any other word is some colour (a near-white below them still shows a tint).
  static constexpr const char* const kWhiteNames[] = {"white",     "snow",  "ivory",      "floralwhite",
                                                      "mintcream", "azure", "lightyellow"};
  for (const char* name : kWhiteNames) {
    if (t == name) return 255;
  }
  for (const char c : t) {
    if (c < 'a' || c > 'z') return -1;
  }
  return t.empty() ? -1 : kSomeColour;
}

// A colour that leaves white paper white: no fill, no line. #fafafa and above; a browser shows #f5f5f5 as a tint.
constexpr int kNearWhiteLuminance = 250;
bool isPaperColour(const std::string_view t) {
  if (t == "transparent") return true;
  const int luminance = colourLuminance(t);
  return luminance >= kNearWhiteLuminance;
}

// A border width token: thin, medium, thick, or a length in px, pt or em (taken at CSS's 16 px em; the cache is shared
// by every font size). Whole pixels: a hairline stays one, and CssBox caps the rest. False for anything else.
bool interpretBorderWidth(const std::string_view t, uint8_t& px) {
  if (t == "thin") {
    px = CssBox::kThinPx;
  } else if (t == "medium" || t == "initial" || t == "unset" || t == "revert") {
    px = CssBox::kMediumPx;
  } else if (t == "thick") {
    px = CssBox::kThickPx;
  } else {
    int hundredths = 0;
    std::string_view unit;
    if (!parseHundredths(t, hundredths, unit)) return false;
    if (unit == "pt") {
      hundredths = hundredths * 4 / 3;
    } else if (unit == "em" || unit == "rem") {
      hundredths *= 16;
    } else if (!unit.empty() && unit != "px") {
      return false;  // percentages and viewport units are not border widths
    }
    px = hundredths == 0 ? 0 : static_cast<uint8_t>(std::max(1, std::min((hundredths + 50) / 100, 255)));
  }
  return true;
}

bool interpretBorderStyle(const std::string_view t, CssBorderStyle& out) {
  struct Name {
    const char* name;
    CssBorderStyle style;
  };
  static constexpr Name kNames[] = {
      {"solid", CssBorderStyle::Solid},   {"none", CssBorderStyle::None},     {"dotted", CssBorderStyle::Dotted},
      {"dashed", CssBorderStyle::Dashed}, {"double", CssBorderStyle::Double}, {"hidden", CssBorderStyle::None},
      {"groove", CssBorderStyle::Solid},  {"ridge", CssBorderStyle::Solid},   {"inset", CssBorderStyle::Solid},
      {"outset", CssBorderStyle::Solid},  {"initial", CssBorderStyle::None},  {"unset", CssBorderStyle::None},
      {"revert", CssBorderStyle::None}};
  for (const Name& n : kNames) {
    if (t == n.name) {
      out = n.style;
      return true;
    }
  }
  return false;
}

// A border shorthand (`border`, `border-top`, ...) into the sides it names: width, style and colour in any order, each
// optional, the ones left out taking their initial value (medium, none). Colours draw black, except one the paper
// shows as white -- `1px solid white`, `transparent` -- which draws nothing, as on the page it does. `inherit` is left
// alone: a border is not inherited, and the parent's is not known here.
void interpretBorderShorthand(const std::string_view v, const CssBox::Side* sides, const size_t count, CssBox& box) {
  if (v == "inherit") return;
  uint8_t width = CssBox::kMediumPx;
  auto style = CssBorderStyle::None;
  bool invisible = false;
  bool valid = true;
  forEachValueToken(v, [&](const std::string_view t) {
    uint8_t w = 0;
    CssBorderStyle s = CssBorderStyle::Unset;
    if (interpretBorderStyle(t, s)) {
      style = s;
    } else if (interpretBorderWidth(t, w)) {
      width = w;
    } else if (isPaperColour(t)) {
      invisible = true;
    } else if (colourLuminance(t) < 0) {
      valid = false;  // a declaration with a token that is none of the three is invalid as a whole
    }
    return valid;
  });
  if (!valid) return;
  for (size_t i = 0; i < count; ++i) {
    box.setWidth(sides[i], width);
    box.setStyle(sides[i], invisible ? CssBorderStyle::None : style);
  }
}

// border-width or border-style with one to four values, top, right, bottom and left as margin has them. A value it
// cannot read makes the declaration invalid, as in CSS.
template <typename Value, typename Interpret, typename Set>
void interpretBorderEdges(const std::string_view v, Interpret&& interpret, Set&& set) {
  std::string_view tokens[4];
  size_t count = 0;
  bool valid = true;
  forEachValueToken(v, [&](const std::string_view t) {
    valid = count < 4;
    if (valid) tokens[count++] = t;
    return valid;
  });
  if (!valid || count == 0) return;
  const size_t source[4] = {0, count > 1 ? 1u : 0u, count > 2 ? 2u : 0u, count > 3 ? 3u : (count > 1 ? 1u : 0u)};
  Value values[4] = {};
  for (size_t i = 0; i < count; ++i) {
    if (!interpret(tokens[i], values[i])) return;
  }
  for (uint8_t side = 0; side < 4; ++side) set(static_cast<CssBox::Side>(side), values[source[side]]);
}

// The sides of a border property's name: `border` all four, `border-top` and the like one, with the rest of the
// name (`-width`, `-style`, `-color`, or empty for the shorthand) in `rest`. False for the border properties that are
// not about a side's line: border-radius, -image, -collapse, -spacing, and the logical ones.
bool borderSides(const std::string_view name, CssBox::Side* sides, size_t& count, std::string_view& rest) {
  static constexpr CssBox::Side kAll[] = {CssBox::Top, CssBox::Right, CssBox::Bottom, CssBox::Left};
  static constexpr const char* const kNames[] = {"top", "right", "bottom", "left"};
  if (name.substr(0, 6) != "border") return false;
  std::string_view after = name.substr(6);
  if (after.empty() || after == "-width" || after == "-style" || after == "-color") {
    std::copy(std::begin(kAll), std::end(kAll), sides);
    count = 4;
    rest = after;
    return true;
  }
  if (after.front() != '-') return false;
  after.remove_prefix(1);
  for (uint8_t i = 0; i < 4; ++i) {
    const std::string_view side = kNames[i];
    if (after.substr(0, side.size()) != side) continue;
    rest = after.substr(side.size());
    if (!rest.empty() && rest != "-width" && rest != "-style" && rest != "-color") return false;
    sides[0] = kAll[i];
    count = 1;
    return true;
  }
  return false;
}

// What a background or background-color value leaves the box. A colour the paper shows is Shaded -- dark ones too: the
// reader draws all text black, so a dark fill is drawn as the same light shade, which keeps the text readable and the
// box seen -- and transparent, a near-white, `none` and the cascade keywords (a background is not inherited) are None.
// A shorthand with no colour in it sets the colour to transparent, so it is None as well. Unset for what cannot be
// read: a var(), a background-color that is no colour.
CssBox::Background interpretBackground(const std::string_view v, const bool shorthand) {
  if (v.find("var(") != std::string_view::npos) return CssBox::Background::Unset;
  if (isCascadeKeyword(v) || v == "none" || v == "currentcolor") return CssBox::Background::None;
  // The words a background shorthand holds that are not colours: repeat, attachment, position, size, box keywords.
  static constexpr const char* const kNotColours[] = {
      "none",  "repeat",  "no-repeat",  "repeat-x",    "repeat-y",    "space", "round",  "scroll",
      "fixed", "local",   "top",        "bottom",      "left",        "right", "center", "auto",
      "cover", "contain", "border-box", "padding-box", "content-box", "text",  "/"};
  int luminance = -1;
  forEachValueToken(v, [&](const std::string_view t) {
    if (t == "transparent") {
      luminance = 255;
      return false;
    }
    for (const char* word : kNotColours) {
      if (t == word) return true;
    }
    luminance = colourLuminance(t);
    return luminance < 0;  // keep looking past what is no colour (a url(), a gradient, a length)
  });
  if (luminance < 0) return shorthand ? CssBox::Background::None : CssBox::Background::Unset;
  return luminance >= kNearWhiteLuminance ? CssBox::Background::None : CssBox::Background::Shaded;
}

// A (page-)break-before/after value: 1 forces a page break, 0 asks for none -- auto, avoid,
// avoid-page -- and is kept, so a more specific or later rule can cancel an `always` (a
// `.chapter.first { page-break-before: avoid }` under `.chapter { page-break-before: always }`),
// -1 is neither (column and region breaks, cascade keywords) and leaves the property alone.
int interpretPageBreak(const std::string_view v) {
  if (v == "always" || v == "page" || v == "left" || v == "right" || v == "recto" || v == "verso") return 1;
  if (v == "auto" || v == "avoid" || v == "avoid-page") return 0;
  return -1;
}

// Reads a list-style-type out of `value`, which may be the list-style shorthand: its type among its position and image.
// `none` there is the type's unless another word is. False when it names no type drawn here: the element keeps its own.
bool interpretListStyle(std::string_view value, CssListStyle& out) {
  struct Name {
    std::string_view name;
    CssListStyle style;
  };
  static constexpr Name kNames[] = {
      {"disc", CssListStyle::Disc},
      {"circle", CssListStyle::Disc},
      {"square", CssListStyle::Disc},
      {"decimal", CssListStyle::Decimal},
      {"decimal-leading-zero", CssListStyle::Decimal},
      {"lower-alpha", CssListStyle::LowerAlpha},
      {"lower-latin", CssListStyle::LowerAlpha},
      {"upper-alpha", CssListStyle::UpperAlpha},
      {"upper-latin", CssListStyle::UpperAlpha},
      {"lower-roman", CssListStyle::LowerRoman},
      {"upper-roman", CssListStyle::UpperRoman},
  };
  bool none = false;
  while (!value.empty()) {
    const size_t end = std::min(value.find(' '), value.size());
    const std::string_view word = value.substr(0, end);
    for (const Name& known : kNames) {
      if (word == known.name) {
        out = known.style;
        return true;
      }
    }
    if (word == "none") none = true;
    value.remove_prefix(std::min(end + 1, value.size()));
  }
  if (none) out = CssListStyle::None;
  return none;
}
}  // namespace

void CssParser::parseDeclarationIntoStyle(const std::string_view decl, CssStyle& style, std::string& propNameBuf,
                                          std::string& propValueBuf) {
  const size_t colonPos = decl.find(':');
  if (colonPos == std::string::npos || colonPos == 0) return;

  // substr on a string_view is a view, not a copy: the two halves are normalized straight into
  // the caller's scratchpad, so a declaration costs zero heap blocks once those have grown.
  normalizedInto(decl.substr(0, colonPos), propNameBuf);
  normalizedInto(decl.substr(colonPos + 1), propValueBuf);

  if (propNameBuf.empty() || propValueBuf.empty()) return;

  // Strip `!important` once, here, for every property. It used to be applied per-property at
  // the dozen sites that remembered to, so `margin: 0 !important`, `text-align: center
  // !important`, `text-indent`, `font-style`, `font-weight` and `text-decoration` all parsed
  // the marker as part of the value and silently dropped the declaration.
  // Ported from crosspoint-reader PR #3221 (Phạm Bình An / @brianhuster).
  // stripTrailingImportant only removes suffixes, so the view still starts at propValueBuf's
  // own buffer and resizing to its length is safe.
  propValueBuf.resize(stripTrailingImportant(propValueBuf).size());
  if (propValueBuf.empty()) return;

  if (propNameBuf == "writing-mode" || propNameBuf == "-webkit-writing-mode" || propNameBuf == "-epub-writing-mode" ||
      propNameBuf == "-ms-writing-mode") {
    interpretWritingMode(propValueBuf, style.writingMode);
  } else if (propNameBuf == "text-combine-upright" || propNameBuf == "-webkit-text-combine" ||
             propNameBuf == "-epub-text-combine" || propNameBuf == "-ms-text-combine-horizontal") {
    interpretTextCombine(propValueBuf, style.textCombine);
  } else if (propNameBuf == "direction") {
    interpretDirection(propValueBuf, style.direction);
  } else if (propNameBuf == "unicode-bidi") {
    interpretUnicodeBidi(propValueBuf, style.unicodeBidi);
  } else if (propNameBuf == "white-space") {
    interpretWhiteSpace(propValueBuf, style.whiteSpace);
  } else if (propNameBuf == "text-transform") {
    CssTextTransform transform;
    if (interpretTextTransform(propValueBuf, transform)) style.textTransform = transform;
  } else if (propNameBuf == "initial-letter" || propNameBuf == "-webkit-initial-letter") {
    interpretInitialLetter(propValueBuf, style.initialLetter);
  } else if (propNameBuf == "text-align") {
    style.textAlign = interpretAlignment(propValueBuf);
    style.defined.textAlign = 1;
  } else if (propNameBuf == "font-style") {
    style.fontStyle = interpretFontStyle(propValueBuf);
    style.defined.fontStyle = 1;
  } else if (propNameBuf == "font-weight") {
    style.fontWeight = interpretFontWeight(propValueBuf);
    style.defined.fontWeight = 1;
  } else if (propNameBuf == "font-family") {
    style.fontFamily = firstFontFamily(propValueBuf);
    style.defined.fontFamily = 1;
  } else if (propNameBuf == "text-emphasis-style" || propNameBuf == "text-emphasis" ||
             propNameBuf == "-epub-text-emphasis-style" || propNameBuf == "-epub-text-emphasis" ||
             propNameBuf == "-webkit-text-emphasis-style" || propNameBuf == "-webkit-text-emphasis") {
    if (const auto mark = parseTextEmphasisStyle(propValueBuf)) {
      style.textEmphasis = *mark;
      style.defined.textEmphasis = 1;
    }
  } else if (propNameBuf == "text-decoration" || propNameBuf == "text-decoration-line") {
    // `inherit` names no line, and read as `none` it cancelled an underline the element sits in.
    // It is left unset instead: the element keeps what it inherits.
    if (propValueBuf != "inherit") {
      style.textDecoration = interpretDecoration(propValueBuf);
      style.defined.textDecoration = 1;
    }
  } else if (propNameBuf == "text-indent") {
    style.textIndent = interpretLength(propValueBuf);
    style.defined.textIndent = 1;
  } else if (propNameBuf == "margin-top") {
    style.marginTop = interpretLength(propValueBuf);
    style.defined.marginTop = 1;
  } else if (propNameBuf == "margin-bottom") {
    style.marginBottom = interpretLength(propValueBuf);
    style.defined.marginBottom = 1;
  } else if (propNameBuf == "margin-left") {
    style.marginLeft = interpretLength(propValueBuf);
    style.defined.marginLeft = 1;
  } else if (propNameBuf == "margin-right") {
    style.marginRight = interpretLength(propValueBuf);
    style.defined.marginRight = 1;
  } else if (propNameBuf == "margin") {
    const auto values = splitWhitespace(propValueBuf);
    if (!values.empty()) {
      style.marginTop = interpretLength(values[0]);
      style.marginRight = values.size() >= 2 ? interpretLength(values[1]) : style.marginTop;
      style.marginBottom = values.size() >= 3 ? interpretLength(values[2]) : style.marginTop;
      style.marginLeft = values.size() >= 4 ? interpretLength(values[3]) : style.marginRight;
      style.defined.marginTop = style.defined.marginRight = style.defined.marginBottom = style.defined.marginLeft = 1;
    }
  } else if (propNameBuf == "padding-top") {
    style.paddingTop = interpretLength(propValueBuf);
    style.defined.paddingTop = 1;
  } else if (propNameBuf == "padding-bottom") {
    style.paddingBottom = interpretLength(propValueBuf);
    style.defined.paddingBottom = 1;
  } else if (propNameBuf == "padding-left") {
    style.paddingLeft = interpretLength(propValueBuf);
    style.defined.paddingLeft = 1;
  } else if (propNameBuf == "padding-right") {
    style.paddingRight = interpretLength(propValueBuf);
    style.defined.paddingRight = 1;
  } else if (propNameBuf == "padding") {
    const auto values = splitWhitespace(propValueBuf);
    if (!values.empty()) {
      style.paddingTop = interpretLength(values[0]);
      style.paddingRight = values.size() >= 2 ? interpretLength(values[1]) : style.paddingTop;
      style.paddingBottom = values.size() >= 3 ? interpretLength(values[2]) : style.paddingTop;
      style.paddingLeft = values.size() >= 4 ? interpretLength(values[3]) : style.paddingRight;
      style.defined.paddingTop = style.defined.paddingRight = style.defined.paddingBottom = style.defined.paddingLeft =
          1;
    }
  } else if (propNameBuf == "height") {
    CssLength len;
    if (interpretImageSize(propValueBuf, len)) {
      style.imageHeight = len;
      style.defined.imageHeight = 1;
    }
  } else if (propNameBuf == "width") {
    CssLength len;
    if (interpretImageSize(propValueBuf, len)) {
      style.imageWidth = len;
      style.defined.imageWidth = 1;
    }
  } else if (propNameBuf == "color" || propNameBuf == "-webkit-text-fill-color") {
    // Only the INVISIBLE value defines the property. A visible colour UNDEFINES it instead of
    // defining it false, for two reasons: a rule that only sets `color: red` still counts as
    // "nothing we use" and stays out of the rule cache (on a monochrome panel every book's colour
    // rules would otherwise be retained for nothing); and within one declaration list `color: transparent; color:
    // black` still ends visible, because black clears what transparent set. Across separate rules a later visible
    // colour cannot cancel an earlier transparent one -- accepted: OCR layers do not toggle
    // transparency by class. Cascade keywords (inherit/initial/unset/currentcolor) touch nothing.
    const std::string_view val = propValueBuf;
    if (isTransparentColour(val)) {
      style.colorTransparent = true;
      style.defined.colorTransparent = 1;
    } else if (val != "inherit" && val != "initial" && val != "unset" && val != "currentcolor") {
      style.colorTransparent = false;
      style.defined.colorTransparent = 0;
    }
  } else if (propNameBuf.compare(0, 6, "border") == 0) {
    const std::string_view val = propValueBuf;
    // What the rule an <hr> draws makes of it, as two facts of its own (CssStyle::kRuleBorderNone).
    if (propNameBuf == "border" || propNameBuf == "border-style" || propNameBuf == "border-width") {
      if (!isCascadeKeyword(val)) {
        style.box.addRuleBorder(borderDrawsNothing(val, propNameBuf == "border") ? CssStyle::kRuleBorderNone
                                                                                 : CssStyle::kRulePainted);
      }
    } else if (propNameBuf == "border-top" || propNameBuf == "border-bottom" || propNameBuf == "border-top-style" ||
               propNameBuf == "border-bottom-style" || propNameBuf == "border-top-width" ||
               propNameBuf == "border-bottom-width") {
      if (!isCascadeKeyword(val) && !borderDrawsNothing(val, /*shorthand=*/true)) {
        style.box.addRuleBorder(CssStyle::kRulePainted);
      }
    }
    // And what a block's box makes of it. Colours (border-color, border-top-color) draw black and are not kept.
    CssBox::Side sides[4];
    size_t count = 0;
    std::string_view rest;
    if (!borderSides(propNameBuf, sides, count, rest)) return;
    if (rest.empty()) {
      interpretBorderShorthand(val, sides, count, style.box);
    } else if (rest == "-width") {
      const auto set = [&style](const CssBox::Side side, const uint8_t px) { style.box.setWidth(side, px); };
      if (count == 4) {
        interpretBorderEdges<uint8_t>(val, interpretBorderWidth, set);
      } else if (uint8_t px = 0; interpretBorderWidth(val, px)) {
        set(sides[0], px);
      }
    } else if (rest == "-style") {
      const auto set = [&style](const CssBox::Side side, const CssBorderStyle s) { style.box.setStyle(side, s); };
      if (count == 4) {
        interpretBorderEdges<CssBorderStyle>(val, interpretBorderStyle, set);
      } else if (CssBorderStyle s = CssBorderStyle::Unset; interpretBorderStyle(val, s)) {
        set(sides[0], s);
      }
    }
  } else if (propNameBuf == "background" || propNameBuf == "background-color" || propNameBuf == "background-image") {
    const std::string_view val = propValueBuf;
    if (!isCascadeKeyword(val) && val != "none" && !isTransparentColour(val)) {
      style.box.addRuleBorder(CssStyle::kRulePainted);
    }
    if (propNameBuf != "background-image") {
      const CssBox::Background background = interpretBackground(val, propNameBuf == "background");
      if (background != CssBox::Background::Unset) style.box.setBackground(background);
    }
  } else if (propNameBuf == "visibility") {
    // Same convention as color: hidden/collapse define, visible undefines.
    const std::string_view val = propValueBuf;
    if (val == "hidden" || val == "collapse") {
      style.visibilityHidden = true;
      style.defined.visibilityHidden = 1;
    } else if (val == "visible") {
      style.visibilityHidden = false;
      style.defined.visibilityHidden = 0;
    }
  } else if (propNameBuf == "opacity") {
    // Only fully transparent is invisible; 0.5 is dim and stays -- and, per the convention
    // above, a non-zero number undefines rather than defining false. A value that is not a plain
    // number (calc(), var()) leaves the property alone rather than guessing.
    const std::string_view val = propValueBuf;
    if (isZeroNumber(val)) {
      style.opacityZero = true;
      style.defined.opacityZero = 1;
    } else if (!val.empty() && (val.front() == '.' || (val.front() >= '0' && val.front() <= '9'))) {
      style.opacityZero = false;
      style.defined.opacityZero = 0;
    }
  } else if (propNameBuf == "display") {
    // Block-level values only; inline-block, table-cell, contents and the rest stay Inline, the
    // layout a <span> already gets.
    const std::string_view displayValue = propValueBuf;
    if (displayValue == "none") {
      style.display = CssDisplay::None;
    } else if (displayValue == "block" || displayValue == "list-item" || displayValue == "table" ||
               displayValue == "flex" || displayValue == "grid" || displayValue == "flow-root") {
      style.display = CssDisplay::Block;
    } else {
      style.display = CssDisplay::Inline;
    }
    style.defined.display = 1;
  } else if (propNameBuf == "vertical-align") {
    const std::string_view va = propValueBuf;
    static constexpr struct {
      const char* name;
      CssVerticalAlign value;
    } kKeywords[] = {{"baseline", CssVerticalAlign::Baseline}, {"super", CssVerticalAlign::Super},
                     {"sub", CssVerticalAlign::Sub},           {"middle", CssVerticalAlign::Middle},
                     {"text-top", CssVerticalAlign::TextTop},  {"text-bottom", CssVerticalAlign::TextBottom},
                     {"top", CssVerticalAlign::Top},           {"bottom", CssVerticalAlign::Bottom}};
    int8_t shift = 0;
    bool percent = false;
    bool kept = false;
    for (const auto& keyword : kKeywords) {
      if (va == keyword.name) {
        style.verticalAlign = keyword.value;
        kept = true;
        break;
      }
    }
    if (!kept && interpretVerticalAlignLength(va, shift, percent)) {
      style.verticalAlign = CssVerticalAlign::Baseline;
      kept = true;
    }
    // An unknown value leaves what came before it; a value replaces a length with its own (none for a keyword).
    if (kept) {
      style.verticalAlignShift = shift;
      style.verticalAlignPercent = percent;
      style.defined.verticalAlign = 1;
    }
  } else if (propNameBuf == "font-variant" || propNameBuf == "font-variant-caps") {
    const std::string_view val = propValueBuf;
    if (val == "small-caps" || val == "all-small-caps") {
      style.smallCaps = true;
      style.defined.smallCaps = 1;
    } else if (val == "normal" || val == "none") {
      style.smallCaps = false;
      style.defined.smallCaps = 1;
    }
  } else if (propNameBuf == "float") {
    const std::string_view val = propValueBuf;
    if (val == "left") {
      style.cssFloat = CssFloat::Left;
      style.defined.cssFloat = 1;
    } else if (val == "right") {
      style.cssFloat = CssFloat::Right;
      style.defined.cssFloat = 1;
    } else if (val == "none") {
      style.cssFloat = CssFloat::None;
      style.defined.cssFloat = 1;
    }
  } else if (propNameBuf == "list-style-type" || propNameBuf == "list-style") {
    if (interpretListStyle(propValueBuf, style.listStyle)) style.defined.listStyle = 1;
  } else if (propNameBuf == "page-break-before" || propNameBuf == "break-before") {
    const int forced = interpretPageBreak(propValueBuf);
    if (forced >= 0) {
      style.pageBreakBefore = forced == 1;
      style.defined.pageBreakBefore = 1;
    }
  } else if (propNameBuf == "page-break-after" || propNameBuf == "break-after") {
    const int forced = interpretPageBreak(propValueBuf);
    if (forced >= 0) {
      style.pageBreakAfter = forced == 1;
      style.defined.pageBreakAfter = 1;
    }
  } else if (propNameBuf == "line-height") {
    TextScale em;
    if (interpretLineHeight(propValueBuf, em)) {
      style.lineHeightEm = em;
      style.defined.lineHeight = 1;
    }
  } else if (propNameBuf == "font-size") {
    const std::string_view val = propValueBuf;
    if (val != "inherit" && val != "initial" && val != "unset") {
      TextScale parsed = TextScale::fromRaw(0);
      // em, % and smaller/larger scale the parent's size; everything else is the body's (rem) or a
      // fixed size, normalised against the body's nominal one -- CssStyle::fontSizeRootRelative.
      bool fromRoot = true;
      // The number the value starts with, divided by `per`: 0 when none starts it.
      const auto number = [&val](const int64_t per) {
        CssNumber n;
        return CssNumber::parse(val, n) != 0 ? n.scale(per) : TextScale::fromRaw(0);
      };
      if (!val.empty() && val.back() == '%') {
        fromRoot = false;
        parsed = number(100);
      } else if (val.size() > 3 && val.substr(val.size() - 3) == "rem") {
        parsed = number(1);
      } else if (val.size() > 2 && val.substr(val.size() - 2) == "em") {
        fromRoot = false;
        parsed = number(1);
      } else if (val.size() > 2 && val.substr(val.size() - 2) == "pt") {
        // Absolute points, normalised against a 12 pt nominal body size — the
        // convention print-derived EPUBs assume (CSS medium == 16 px == 12 pt).
        parsed = number(12);
      } else if (val.size() > 2 && val.substr(val.size() - 2) == "px") {
        // Absolute pixels, normalised against the CSS default body size of 16 px.
        parsed = number(16);
      } else {
        // CSS absolute-size keywords on the scale of CSS Fonts Level 4 (section 2.5, the table of
        // absolute-size keywords), as factors of medium; smaller and larger are relative-size
        // keywords, one step of 1.2 down or up from the parent's size.
        if (val == "xx-small") {
          parsed = TextScale::ratio(3, 5);
        } else if (val == "x-small") {
          parsed = TextScale::ratio(3, 4);
        } else if (val == "small") {
          parsed = TextScale::ratio(8, 9);
        } else if (val == "medium") {
          parsed = TextScale();
        } else if (val == "large") {
          parsed = TextScale::ratio(6, 5);
        } else if (val == "x-large") {
          parsed = TextScale::ratio(3, 2);
        } else if (val == "xx-large") {
          parsed = TextScale::ratio(2, 1);
        } else if (val == "xxx-large") {
          parsed = TextScale::ratio(3, 1);
        } else if (val == "smaller") {
          parsed = TextScale::ratio(5, 6);
        } else if (val == "larger") {
          parsed = TextScale::ratio(6, 5);
        }
        fromRoot = val != "smaller" && val != "larger";
      }
      if (parsed.raw() > 0) {
        style.fontSizeMultiplier = parsed;
        style.fontSizeRootRelative = fromRoot;
        style.defined.fontSizeMultiplier = 1;
      }
    }
  }
}

CssStyle CssParser::parseDeclarations(const std::string_view declBlock) {
  // One scratchpad for the whole process, not two fresh std::strings per rule block. This is a
  // static function called from two hot paths — every rule block during a compile, and every
  // inline style="" during a render — so the buffers used to be built and destroyed thousands
  // of times. Function-local statics keep their capacity for the life of the process: after the
  // first few blocks these never allocate again.
  //
  // Safe as statics because the parser is single-threaded (parse runs on the build/render task,
  // never both at once) and neither buffer outlives the call.
  static std::string propNameBuf;
  static std::string propValueBuf;

  CssStyle style;
  size_t start = 0;
  for (size_t i = 0; i <= declBlock.size(); ++i) {
    if (i == declBlock.size() || declBlock[i] == ';') {
      if (i > start) {
        // A view, not a substr copy — parseDeclarationIntoStyle slices it further and
        // normalizes straight into the scratchpad, so the declaration text is never
        // materialised on the heap at all.
        const std::string_view decl = declBlock.substr(start, i - start);
        if (!decl.empty()) {
          parseDeclarationIntoStyle(decl, style, propNameBuf, propValueBuf);
        }
      }
      start = i + 1;
    }
  }

  return style;
}

// Rule processing

void CssParser::mergeIntoRuleBefore(const std::string& selector, const uint32_t hash, const uint16_t order,
                                    CssStyle& style) {
  for (size_t i = stagedRules_.size(); i-- > sheetFirstRule_;) {
    const StagedRule before = stagedRules_[i];
    if (before.order + 1 < order) return;
    if (before.hash != hash) continue;
    // The earlier declaration is read back through a second handle, which sees only what has
    // reached the card. Synced here and only here: a sync writes the data and the directory
    // entry, a few ms on the device, and one before every rule cost seconds a stylesheet.
    compileTempFile_.flush();
    uint16_t length = 0;
    char text[MAX_SELECTOR_LENGTH];
    CssStyle existing;
    FsFile file;
    if (!Storage.openFileForRead("CSS", compileTempPath_, file) || !file.seek(before.offset) ||
        file.read(&length, sizeof(length)) != sizeof(length) || length > sizeof(text) ||
        file.read(text, length) != length) {
      LOG_ERR("CSS", "Failed to read a compiled rule back at offset %u", static_cast<unsigned>(before.offset));
      return;  // two rules of their own then
    }
    if (std::string_view(text, length) != selector) continue;  // another selector of the same hash
    if (!file.seek(before.offset + sizeof(length) + length + CSS_RULE_ORDER_BYTES) ||
        !readCssStylePayload(file, existing)) {
      LOG_ERR("CSS", "Failed to read compiled style for selector '%s' at offset %u", selector.c_str(),
              static_cast<unsigned>(before.offset));
      return;
    }
    existing.applyOver(style);
    style = existing;
    for (; i + 1 < stagedRules_.size(); ++i) stagedRules_[i] = stagedRules_[i + 1];
    stagedRules_.pop_back();
    return;
  }
}

void CssParser::processRuleBlockWithStyle(const std::string_view selectorGroup, const CssStyle& style) {
  // Inspired by crosspoint-reader#2604: a selector with no renderer-supported
  // declarations only consumes scarce rule-map and cache-index capacity.
  if (!style.anyDefined()) {
    return;
  }
  if (compileModeActive_ && (compileModeFailed_ || lateSheetCut_)) return;  // no cache, or nothing more for it

  // Check if we've reached the rule limit before processing
  if (rulesBySelector_.size() >= MAX_RULES) {
    LOG_DBG("CSS", "Reached max rules limit (%zu), stopping CSS parsing", MAX_RULES);
    return;
  }

  // Handle comma-separated selectors.
  //
  // Was splitOnChar(), which materialised a std::vector<std::string> of every selector in the
  // group — one heap string per selector, each of them ALREADY normalized inside the split —
  // and then normalized each one a second time into `key` below. For a 119-candidate sheet that
  // is ~240 short-lived heap blocks whose holes outlive the parse: the heap never compacts, so
  // first-open CSS churn is still fragmenting the address space when a later chapter needs a
  // contiguous block.
  //
  // Now: walk the group in place and normalize each part straight into one reused buffer. Zero
  // allocations per selector after the buffer's first growth.
  //
  // Every selector of the group is the same rule, so they share one source order; the counter
  // moves on once the group stored something.
  const uint16_t order = nextRuleOrder_;
  bool stored = false;
  size_t partStart = 0;
  for (size_t i = 0; i <= selectorGroup.size(); ++i) {
    if (i != selectorGroup.size() && selectorGroup[i] != ',') continue;
    const std::string_view rawPart(selectorGroup.data() + partStart, i - partStart);
    partStart = i + 1;

    normalizedSelectorInto(rawPart, selectorKeyBuf_);
    if (selectorKeyBuf_.empty()) continue;  // splitOnChar dropped empties too

    totalSelectorCandidates_++;
    // Validate selector length before processing
    if (selectorKeyBuf_.size() > MAX_SELECTOR_LENGTH) {
      LOG_DBG("CSS", "Selector too long (%zu > %zu), skipping", selectorKeyBuf_.size(), MAX_SELECTOR_LENGTH);
      unsupportedSelectorSkips_++;
      continue;
    }

    // `*.a` and `*#id` are `.a` and `#id`: the universal selector adds nothing to a compound,
    // not even specificity.
    if (selectorKeyBuf_.size() > 1 && selectorKeyBuf_[0] == '*' &&
        (selectorKeyBuf_[1] == '.' || selectorKeyBuf_[1] == '#')) {
      selectorKeyBuf_.erase(0, 1);
    }

    // Already normalized into selectorKeyBuf_ above — no second pass, no second allocation.
    const std::string& key = selectorKeyBuf_;

    // A ::first-letter rule is kept as resolveFirstLetterStyle looks it up: under its selector with the pseudo-element
    // when the selector before it is one the hashed index keys, else in the complex-rule table, marked. A selector
    // neither takes (a pseudo-class, a sibling combinator) is unsupported: read without its pseudo parts it would
    // style letters it does not match.
    if (const size_t pseudoAt = firstLetterPseudoAt(key); pseudoAt != std::string::npos) {
      const std::string_view subject = std::string_view(key).substr(0, pseudoAt);
      if (!isSelectorUsableByResolver(subject)) {
        if (addComplexRule(subject, style, order, /*firstLetter=*/true)) {
          hasFirstLetterRules_ = true;
          stored = true;
        } else {
          unsupportedSelectorSkips_++;
        }
        continue;
      }
      selectorKeyBuf_.replace(pseudoAt, std::string::npos, kFirstLetterPseudo);
      hasFirstLetterRules_ = true;
    } else if (!isSelectorUsableByResolver(key)) {
      if (addComplexRule(key, style, order)) {
        stored = true;
      } else {
        unsupportedSelectorSkips_++;
      }
      continue;
    }

    // Record whether ANY usable rule matches on an id. resolveStyle does two extra lookups per
    // id-bearing element ("#id" and "tag#id"); in a sheet with no id selectors both are
    // guaranteed to miss, and the caller can ignore the element's id entirely -- which lets one
    // cached style serve every element of the same tag and class instead of one per id. Checked
    // here, on the normalized selector, so it costs one character scan per rule at parse time.
    if (key.find('#') != std::string::npos) hasIdSelectors_ = true;

    // Skip if this would exceed the rule limit
    const size_t ruleCount = compileModeActive_ ? stagedRules_.size() : rulesBySelector_.size();
    if (ruleCount >= MAX_RULES) {
      // The cache keeps the first MAX_RULES rules and is stamped truncated (flags bit 1), so
      // the book is parsed once and every open logs what is missing. The compile used to fail
      // here and write no cache at all, which re-parsed the book -- and hit this same cap --
      // on every open: the styles were lost either way, only slower (audit R4).
      if (!rulesTruncated_) {
        LOG_ERR("CSS", "Reached max rules limit (%zu); the rules past it are dropped and the cache is marked truncated",
                MAX_RULES);
      }
      rulesTruncated_ = true;
      return;
    }

    // A selector declared again merges into its earlier rule only when no other rule was declared
    // in between (the same rule block, or the next one). Otherwise the earlier declarations keep
    // their place: merged, they would take the later position and beat an intervening rule of
    // equal specificity they should lose to (`.a{x} .b{y} .a{z}` on class="a b": y beats x).
    // The adjacency rule is crosspoint-reader PR #3891's (Justin Mitchell, @itsthisjustin).
    // Nor does a rule merge into one of the sheet before (sheetFirstRule_): a record's order says
    // which sheet it came from (sheetRanges), so it must not carry another sheet's declarations. The
    // two records resolve as the merged one did.
    if (compileModeActive_) {
      if (!compileTempFile_) {
        compileModeFailed_ = true;
        continue;
      }

      // Asked before the rule is taken: what is read must be written too, and a plain operator new that is refused
      // restarts the reader. No cache then, rather than one with a part of the rules: the next open tries again. A
      // sheet that is read last ends here instead, and the others keep theirs (cutLateSheet).
      const auto refused = [this] {
        const bool late = lastRuleOrder_ != UINT16_MAX;
        LOG_ERR("CSS", "No memory for more than %zu rules: %s", stagedRules_.size(),
                late ? "the rest of this long stylesheet is left out" : "the stylesheets are not compiled");
        (late ? lateSheetCut_ : compileModeFailed_) = true;
      };
      const size_t indexBytes = (stagedRules_.size() + 1) * sizeof(SelectorEntry);
      if (!heapHasFree(indexBytes + CSS_COMPILE_HEAP_LEFT)) return refused();
      CssStyle merged = style;
      const uint32_t hash = selectorHash(key);
      mergeIntoRuleBefore(key, hash, order, merged);
      const auto offset = static_cast<uint32_t>(compileTempFile_.position());
      // Not refused after a merge: that took a rule off, whose place is free.
      if (!stagedRules_.push_back({hash, offset, order})) return refused();
      writeRuleRecord(compileTempFile_, key, order, merged);
      stored = true;
      continue;
    }

    // Store or merge with existing (non-compile mode), by the same rule as above.
    auto range = rulesBySelector_.equal_range(key);
    auto latest = range.second;
    for (auto it = range.first; it != range.second; ++it) {
      if (latest == range.second || it->second.order > latest->second.order) latest = it;
    }
    if (latest != range.second && latest->second.order + 1 >= order && latest->second.order >= sheetFirstOrder_) {
      latest->second.style.applyOver(style);
      latest->second.order = order;
    } else {
      rulesBySelector_.emplace(key, OrderedStyle{style, order});
    }
    stored = true;
  }
  if (stored && nextRuleOrder_ < lastRuleOrder_) ++nextRuleOrder_;
}

bool CssParser::supportsInitialLetter(std::string_view prelude) {
  prelude = trimCss(prelude);
  constexpr std::string_view kSupports = "supports";
  if (prelude.size() <= kSupports.size() || !equalsIgnoreCase(prelude.substr(0, kSupports.size()), kSupports)) {
    return false;
  }
  // Every innermost parenthesised test is an initial-letter declaration we read, and what is left between them is
  // parentheses, spaces, `and` and `or`: anything else (`not`, selector(), another property) and the block is skipped.
  bool tested = false;
  std::string name;
  std::string value;
  std::string_view rest = prelude.substr(kSupports.size());
  while (!rest.empty()) {
    const char c = rest.front();
    if (c == '(' || c == ')' || isCssWhitespace(c)) {
      rest.remove_prefix(1);
      continue;
    }
    const auto nameChar = [](const char ch) { return std::isalnum(static_cast<unsigned char>(ch)) || ch == '-'; };
    if (nameChar(c)) {
      size_t n = 0;
      while (n < rest.size() && nameChar(rest[n])) ++n;
      const std::string_view word = rest.substr(0, n);
      if (!equalsIgnoreCase(word, "and") && !equalsIgnoreCase(word, "or")) {
        // Not a keyword: the start of a declaration, which only the test below may read.
        const size_t open = prelude.rfind('(', static_cast<size_t>(rest.data() - prelude.data()));
        if (open == std::string_view::npos) return false;
        const size_t close = prelude.find(')', open);
        if (close == std::string_view::npos) return false;
        const std::string_view decl = prelude.substr(open + 1, close - open - 1);
        const size_t colon = decl.find(':');
        if (colon == std::string_view::npos) return false;
        normalizedInto(decl.substr(0, colon), name);
        normalizedInto(decl.substr(colon + 1), value);
        uint8_t letter = 0;
        if ((name != "initial-letter" && name != "-webkit-initial-letter") || !interpretInitialLetter(value, letter)) {
          return false;
        }
        tested = true;
        rest = prelude.substr(close + 1);
        continue;
      }
      rest.remove_prefix(n);
      continue;
    }
    return false;  // a test that does not open with a name
  }
  return tested;
}

// Main parsing entry point

bool CssParser::loadFromStream(FsFile& source) {
  if (!source) {
    LOG_ERR("CSS", "Cannot read from invalid file");
    return false;
  }

  size_t totalRead = 0;

  // Use stack-allocated buffers for parsing to avoid heap reallocations
  StackBuffer selector;
  StackBuffer declBuffer;
  // Keep these as std::string since they're passed by reference to parseDeclarationIntoStyle
  std::string propNameBuf;
  std::string propValueBuf;

  bool inComment = false;
  bool maybeSlash = false;
  bool prevStar = false;

  bool inAtRule = false;
  int atDepth = 0;
  // Whether the at-rule is an @font-face, whose body is collected into declBuffer (as its prelude,
  // "font-face" or "media screen", was before the brace). Ported from crosspoint-reader PR #3934
  // (Justin Mitchell, @itsthisjustin).
  bool inFontFace = false;
  // The @supports blocks open whose rules are read as if the block were not there (supportsInitialLetter); the brace
  // that closes one comes where a selector would start.
  int supportsDepth = 0;
  // An @import counts only at the top of a sheet, before any rule or block (CSS 2.1 §6.3): one further down is
  // ignored, as a browser ignores it.
  bool importsOpen = true;

  int bodyDepth = 0;
  bool skippingRule = false;
  CssStyle currentStyle;
  // The rule's background picture, gathered across its declarations (background-image and
  // background-repeat may be separate) and recorded when the rule closes. See backgroundImageFor.
  BackgroundDeclaration ruleBackground;
  int8_t ruleBackgroundRepeat = -1;  // -1 unset, 0 repeats, 1 no-repeat
  const auto noteBackground = [&](const std::string_view decl) {
    const BackgroundDeclaration d = parseBackground(decl);
    if (d.declared) {
      ruleBackground.declared = true;
      ruleBackground.url = d.url;
    }
    if (d.noRepeat) {
      ruleBackgroundRepeat = 1;
    } else if (decl.find("repeat") != std::string_view::npos) {
      ruleBackgroundRepeat = 0;  // repeat, repeat-x, repeat-y, space, round
    }
  };

  auto handleChar = [&](const char c) {
    if (inAtRule) {
      if (c == '{') {
        if (++atDepth == 1) {
          importsOpen = false;
          if (supportsInitialLetter(declBuffer.view())) {
            declBuffer.clear();
            inAtRule = false;
            atDepth = 0;
            ++supportsDepth;
            return;
          }
          inFontFace = equalsIgnoreCase(trimCss(declBuffer.view()), "font-face");
          declBuffer.clear();
        }
      } else if (c == '}') {
        if (atDepth > 0) --atDepth;
        if (atDepth == 0) {
          if (inFontFace && !declBuffer.overflowed) parseFontFace(declBuffer.view());
          inFontFace = false;
          declBuffer.clear();
          inAtRule = false;
        }
      } else if (c == ';' && atDepth == 0) {
        if (importsOpen && !declBuffer.overflowed) importsOpen = noteImport(declBuffer.view());
        declBuffer.clear();
        inAtRule = false;
      } else if (atDepth == 0 || (inFontFace && atDepth == 1)) {
        declBuffer.push_back(c);
      }
      return;
    }

    if (bodyDepth == 0) {
      if (selector.empty() && isCssWhitespace(c)) {
        return;
      }
      if (c == '@' && selector.empty()) {
        inAtRule = true;
        atDepth = 0;
        declBuffer.clear();  // the prelude gathers here
        return;
      }
      if (c == '}' && selector.empty() && supportsDepth > 0) {
        --supportsDepth;
        return;
      }
      if (c == '{') {
        bodyDepth = 1;
        importsOpen = false;
        currentStyle = CssStyle{};
        ruleBackground = BackgroundDeclaration{};
        ruleBackgroundRepeat = -1;
        declBuffer.clear();
        // A selector group that overflowed the StackBuffer was silently truncated; the
        // truncated tail could otherwise be parsed as a bogus rule (e.g. a cut class name
        // accidentally matching a real one). Skip the entire rule instead.
        if (selector.overflowed) {
          skippingRule = true;
        }
        return;
      }
      selector.push_back(c);
      return;
    }

    // bodyDepth > 0
    if (c == '{') {
      ++bodyDepth;
      return;
    }
    if (c == '}') {
      --bodyDepth;
      if (bodyDepth == 0) {
        // A truncated (overflowed) trailing declaration is dropped rather than parsed as garbage.
        if (!skippingRule && !declBuffer.empty() && !declBuffer.overflowed) {
          parseDeclarationIntoStyle(declBuffer.view(), currentStyle, propNameBuf, propValueBuf);
          noteBackground(declBuffer.view());
        }
        if (!skippingRule) {
          // Before processRuleBlockWithStyle, which drops a rule with no style declaration: a rule
          // that only sets a background picture is exactly such a rule.
          if (ruleBackground.declared) {
            const bool picture = !ruleBackground.url.empty() && ruleBackgroundRepeat == 1;
            recordBackgroundImage(selector.view(), picture ? sheetFolderAddress() + ruleBackground.url : std::string());
          }
          processRuleBlockWithStyle(selector.view(), currentStyle);
        }
        selector.clear();
        declBuffer.clear();
        skippingRule = false;
        return;
      }
      return;
    }
    if (bodyDepth > 1) {
      return;
    }
    if (!skippingRule) {
      if (c == ';') {
        // clear() also resets the overflow flag, so a single oversized declaration
        // is dropped without poisoning the declarations that follow it in the block.
        if (!declBuffer.empty() && !declBuffer.overflowed) {
          parseDeclarationIntoStyle(declBuffer.view(), currentStyle, propNameBuf, propValueBuf);
          noteBackground(declBuffer.view());
        }
        declBuffer.clear();
      } else {
        declBuffer.push_back(c);
      }
    }
  };

  char buffer[READ_BUFFER_SIZE];
  while (source.available()) {
    int bytesRead = source.read(buffer, sizeof(buffer));
    if (bytesRead <= 0) {
      // available() said there was more: a failed read, and what came before it is not the stylesheet.
      LOG_ERR("CSS", "Card error after %zu bytes of a stylesheet", totalRead);
      return false;
    }

    totalRead += static_cast<size_t>(bytesRead);

    for (int i = 0; i < bytesRead; ++i) {
      const char c = buffer[i];

      if (inComment) {
        if (prevStar && c == '/') {
          inComment = false;
          prevStar = false;
          continue;
        }
        prevStar = c == '*';
        continue;
      }

      if (maybeSlash) {
        if (c == '*') {
          inComment = true;
          maybeSlash = false;
          prevStar = false;
          continue;
        }
        handleChar('/');
        maybeSlash = false;
        // fall through to process current char
      }

      if (c == '/') {
        maybeSlash = true;
        continue;
      }

      handleChar(c);
    }
  }

  if (maybeSlash) {
    handleChar('/');
  }
  // The end of the file ends an @import that has no ';', as it does in a browser.
  if (inAtRule && atDepth == 0 && importsOpen && !declBuffer.overflowed) noteImport(declBuffer.view());

  if (compileModeActive_) {
    LOG_DBG("CSS", "Parsed %zu usable selectors from %zu bytes (compile mode)", stagedRules_.size(), totalRead);
  } else {
    LOG_DBG("CSS", "Parsed %zu rules from %zu bytes", rulesBySelector_.size(), totalRead);
  }
  return true;
}

bool CssParser::beginCacheCompile() {
  clear();
  compileTempPath_ = cachePath + compileTempRulesCache;
  Storage.remove(compileTempPath_.c_str());
  if (!Storage.openFileForWrite("CSS", compileTempPath_, compileTempFile_)) {
    return false;
  }
  stagedRules_.clear();
  compileModeActive_ = true;
  compileModeFailed_ = false;
  rulesTruncated_ = false;
  return true;
}

bool CssParser::appendCompiledFromStream(FsFile& source) {
  if (!compileModeActive_) {
    return false;
  }
  const bool read = loadFromStream(source);
  const bool late = lastRuleOrder_ != UINT16_MAX;
  if (late) {  // the sheet had its own place: the next one goes on behind the others
    nextRuleOrder_ = resumeRuleOrder_;
    lastRuleOrder_ = UINT16_MAX;
  }
  if (!read) (late ? lateSheetCut_ : compileModeFailed_) = true;
  return !compileModeFailed_;
}

void CssParser::abortCacheCompile() {
  if (!compileModeActive_) {
    return;
  }
  // Reuse the failed-compile teardown: closes and removes the temp staging file and leaves no
  // rules cache behind (hasCache() stays false, so the next open re-parses the stylesheets).
  compileModeFailed_ = true;
  endCacheCompile();
}

bool CssParser::endCacheCompile(BuildArena* const scratch) {
  if (!compileModeActive_) {
    return false;
  }

  compileModeActive_ = false;
  compileTempFile_.close();
  // The staged rules go before ensureCacheIndexLoaded() asks for the index.
  // The complex-rule table is staged in RAM: dropIndex() releases it (written to the cache by
  // then, or abandoned with the failed compile). So is the sheet table.
  const auto dropStaging = [this] {
    Storage.remove(compileTempPath_.c_str());
    stagedRules_.clear();
    dropIndex();
  };

  if (compileModeFailed_) {
    dropStaging();
    return false;
  }

  FsFile outFile;
  if (!Storage.openFileForWrite("CSS", cachePath + rulesCache, outFile)) {
    dropStaging();
    return false;
  }
  FsFile tempFile;
  if (!Storage.openFileForRead("CSS", compileTempPath_, tempFile)) {
    outFile.close();
    Storage.remove((cachePath + rulesCache).c_str());
    dropStaging();
    return false;
  }

  if (!writeCompiledCache(outFile, tempFile, scratch)) {
    tempFile.close();
    outFile.close();
    Storage.remove((cachePath + rulesCache).c_str());
    dropStaging();
    return false;
  }
  tempFile.close();
  outFile.close();
  saveBackgroundImages();
  backgroundImagesLoaded_ = true;  // what was just compiled is what the file now holds
  saveFontFaces();
  fontFaces_.clear();  // read back from the side file by whoever needs them
  fontFaces_.shrink_to_fit();
  fontFaceCount_ = 0;
  dropStaging();

  rulesBySelector_.clear();
  hotRuleCache_.clear();
  hotRuleLru_.clear();
  negativeRuleCache_.clear();
  dropIndex();
  cacheMissing_ = false;

  return ensureCacheIndexLoaded();
}

bool CssParser::writeCompiledCache(FsFile& outFile, FsFile& tempFile, BuildArena* const scratch) {
  // The cache is written, and the staging file read, through small windows: a rule copied field by
  // field was ~10 card calls -- a seek, three reads, four writes, and its index entry written
  // twice. In a block of `scratch` when it has room (the lent framebuffer of a first open),
  // released when this returns; else on the heap, pass-through if it refuses them.
  struct Windows {
    BuildArena* region = nullptr;
    BuildArena::Block block;
    uint8_t* data = nullptr;
    Windows(BuildArena* const r, const size_t bytes) {
      if (r == nullptr || !r->valid() || r->capacity() - r->used() < bytes + alignof(std::max_align_t)) return;
      block = r->reserveBlock();
      data = static_cast<uint8_t*>(r->alloc(bytes));
      if (data != nullptr) {
        region = r;
      } else {
        r->release(block);
      }
    }
    ~Windows() {
      if (region != nullptr) region->release(block);
    }
  } windows(scratch, 2 * CSS_FINALIZE_WINDOW_BYTES);
  // The index goes the same way, except that nothing is written without it: one block, 12 KB for MAX_RULES. The rules
  // of the sheets read last give way when there is none that long.
  size_t ruleCount = stagedRules_.size();
  const size_t ownRules = lateSheets_ != 0 ? std::min<size_t>(firstLateRule_, ruleCount) : ruleCount;
  std::unique_ptr<SelectorEntry[]> indexOnHeap;
  SelectorEntry* index = nullptr;
  const auto takeIndex = [&] {
    index = windows.region != nullptr ? windows.region->allocArray<SelectorEntry>(ruleCount) : nullptr;
    if (index != nullptr) return;
    indexOnHeap = makeUniqueNoThrow<SelectorEntry[]>(ruleCount);
    index = indexOnHeap.get();
  };
  takeIndex();
  if (index == nullptr && ownRules < ruleCount) {
    LOG_ERR("CSS", "No %zu bytes for the index of %zu rules: %zu of a long stylesheet are left out",
            ruleCount * sizeof(SelectorEntry), ruleCount, ruleCount - ownRules);
    lateSheetCut_ = true;
    ruleCount = ownRules;
    takeIndex();
  }
  if (index == nullptr) {
    LOG_ERR("CSS", "No %zu bytes for the index of %zu rules: the stylesheets are not compiled",
            ruleCount * sizeof(SelectorEntry), ruleCount);
    return false;
  }
  std::optional<serialization::BufferedFileWriter> writer;
  std::optional<serialization::BufferedFileReader> reader;
  if (windows.data != nullptr) {
    writer.emplace(outFile, windows.data, CSS_FINALIZE_WINDOW_BYTES);
    reader.emplace(tempFile, windows.data + CSS_FINALIZE_WINDOW_BYTES, CSS_FINALIZE_WINDOW_BYTES);
  } else {
    writer.emplace(outFile, CSS_FINALIZE_WINDOW_BYTES);
    reader.emplace(tempFile, CSS_FINALIZE_WINDOW_BYTES);
  }
  serialization::BufferedFileWriter& out = *writer;
  serialization::BufferedFileReader& in = *reader;

  out.writePod(CssParser::CSS_CACHE_VERSION);
  out.writePod(static_cast<uint16_t>(ruleCount));
  out.writePod(totalSelectorCandidates_);
  out.writePod(unsupportedSelectorSkips_);
  out.writePod(static_cast<uint8_t>((hasIdSelectors_ ? 1 : 0) | (rulesTruncated_ ? 2 : 0) |
                                    (hasFirstLetterRules_ ? 4 : 0) | (lateSheetCut_ ? 8 : 0) |
                                    (lateSheetCut_ && lateSheetRetried_ ? 16 : 0)));  // v17 flags byte
  out.writePod(complexBytes_);
  out.writePod(static_cast<uint16_t>(ruleCount - ownRules));
  out.writePod(lateSheets_);
  out.writePod(uint32_t{0});  // lateRecords, patched below
  if (complexBytes_ > 0) out.write(complexTable(), complexBytes_);
  // v10: index immediately after the header — write zeroed placeholder, patch below.
  {
    constexpr SelectorEntry kZero{};
    for (size_t i = 0; i < ruleCount; ++i) out.writePod(kZero);
  }

  // The staging file is read once, front to back, with superseded records skipped inside the window.
  // The staging records are already in the cache's record format; copy each live one across.
  char selectorBuf[MAX_SELECTOR_LENGTH];
  std::array<uint8_t, CSS_RULE_ORDER_BYTES + CSS_FIXED_STYLE_BYTES> tail{};
  for (size_t i = 0; i < ruleCount; ++i) {
    const StagedRule& rule = stagedRules_[i];
    uint16_t selectorLen = 0;
    in.seek(rule.offset);
    if (!in.readPod(selectorLen) || selectorLen > MAX_SELECTOR_LENGTH || !in.read(selectorBuf, selectorLen) ||
        !in.read(tail.data(), tail.size())) {
      return false;
    }
    index[i] = {rule.hash, out.position()};
    out.writePod(selectorLen);
    out.write(selectorBuf, selectorLen);
    out.write(tail.data(), tail.size());
  }
  if (!out.flush()) return false;
  const uint32_t recordsEnd = out.position();

  // Sort and patch the index placeholder, in one write. Two runs, for a load that leaves the second one out.
  const uint32_t lateRecords = ownRules < ruleCount ? index[ownRules].offset : 0;
  sortByHash(index, ownRules);
  sortByHash(index + ownRules, ruleCount - ownRules);
  if (lateRecords != 0 &&
      (!outFile.seek(CSS_CACHE_HEADER_BYTES - sizeof(lateRecords)) ||
       outFile.write(reinterpret_cast<const uint8_t*>(&lateRecords), sizeof(lateRecords)) != sizeof(lateRecords))) {
    return false;
  }
  const size_t indexBytes = ruleCount * sizeof(SelectorEntry);
  if (!outFile.seek(CssParser::CSS_CACHE_HEADER_BYTES + complexBytes_) ||
      (indexBytes != 0 && outFile.write(reinterpret_cast<const uint8_t*>(index), indexBytes) != indexBytes)) {
    return false;
  }
  // The sheet table last, so that a file that ends in a valid one is complete (ensureCacheIndexLoaded). The writer
  // goes on where the records end.
  return outFile.seek(recordsEnd) && writeSheetTable(out) && out.flush();
}

bool CssParser::empty() const { return ruleCount() == 0; }

size_t CssParser::ownRuleCount() const { return rulesBySelector_.empty() ? own_.count : rulesBySelector_.size(); }

size_t CssParser::ruleCount() const {
  if (!rulesBySelector_.empty()) {
    return rulesBySelector_.size();
  }
  return own_.count + late_.count;
}

void CssParser::clearCaches(const bool evictEverything) {
  rulesBySelector_.clear();
  hotRuleCache_.clear();
  hotRuleLru_.clear();
  negativeRuleCache_.clear();
  // Arena-backed ruleset (resident or index): the memory belongs to the build arena, which is
  // reset per build, so never try to retain it across sections — drop the view and reload from
  // disk on the next resolve (the arena is re-filled fresh). The 10 KB heap-retain heuristic
  // below is meaningless here (nothing is on the heap).
  if (indexArena_) {
    dropIndex();
    return;
  }
  if (evictEverything) {
    // Defragmentation eviction: swap the unordered containers down so their bucket
    // arrays are freed too (clear() keeps them), and drop the retained disk index.
    // Everything here reloads lazily from SD on the next resolve.
    std::unordered_multimap<std::string, OrderedStyle>().swap(rulesBySelector_);
    std::unordered_map<std::string, std::pair<OrderedStyle, std::list<std::string>::iterator>>().swap(hotRuleCache_);
    std::unordered_set<std::string>().swap(negativeRuleCache_);
    dropIndex();
    return;
  }
  // Retain the sorted disk index if it fits in 10 KB — avoids a cold SD re-read
  // (~240 ms) at the start of each section build. Evict if larger to protect heap. One that lacks a
  // rule the card did not give goes too: who resolves next is to ask for the rule again, or to be
  // told that it was missed.
  if (own_.unread || late_.unread || ruleCount() * CSS_INDEX_BYTES_PER_RULE > 10 * 1024) {
    dropIndex();
  }
}

void CssParser::clear() {
  if (compileTempFile_) {
    compileTempFile_.flush();
    compileTempFile_.close();
  }
  if (!compileTempPath_.empty()) {
    Storage.remove(compileTempPath_.c_str());
    compileTempPath_.clear();
  }
  rulesBySelector_.clear();
  dropIndex();
  hotRuleCache_.clear();
  hotRuleLru_.clear();
  negativeRuleCache_.clear();
  resolveStats_ = {};
  std::vector<BackgroundImageRule>().swap(backgroundImages_);
  backgroundImagesLoaded_ = false;  // reread from the side file on the next query
  fontFaces_.clear();
  fontFaces_.shrink_to_fit();
  fontFaceCount_ = 0;
  stylesheetDir_.clear();
  compileModeActive_ = false;
  compileModeFailed_ = false;
  rulesTruncated_ = false;
  stagedRules_.clear();
  nextRuleOrder_ = 0;
  lastRuleOrder_ = UINT16_MAX;
  sheetTableDropped_ = false;  // the table itself went with the index
  sheetTableLostToHeap_ = false;
  sheetFirstOrder_ = 0;
  sheetFirstRule_ = 0;
  currentSheet_ = 0;
  scopedSheets_ = 0;
  placesToRead_ = 0;
  firstLateRule_ = 0;
  fileRuleCount_ = 0;
  lateRuleCount_ = 0;
  lateSheets_ = 0;
  lateRecords_ = 0;
  lateRulesWanted_ = true;
  lateSheetCut_ = false;  // lateSheetRetried_ stays: it is told before the compile, which starts with this
  totalSelectorCandidates_ = 0;
  unsupportedSelectorSkips_ = 0;
  // Cleared to FALSE, unlike its conservative default: what follows is either a parse, which
  // sets it from the selectors it sees, or a cache load, which restores it from the header.
  hasIdSelectors_ = false;
  hasFirstLetterRules_ = false;
  // Reset Phase-2 arena config: clear() ends a build, so the shared per-epub parser must not
  // carry the lean flag or a now-dangling arena pointer into the next (possibly heap-backed) one.
  indexArena_ = nullptr;
  arenaLoadAttempted_ = false;
  rulesRefused_ = false;
  cacheMissing_ = false;
  leanResolve_ = false;
}

void CssParser::resetResolveStats() const { resolveStats_ = {}; }

CssParser::ResolveStats CssParser::getResolveStats() const { return resolveStats_; }

void CssParser::logResolveStats(const char* context) const {
  const auto s = getResolveStats();
  LOG_DBG("CSS",
          "resolve stats[%s]: calls=%lu lowHeapSkips=%lu lowHeapRescuedHits=%lu lowHeapDiskBypasses=%lu "
          "mapHits=%lu hotHits=%lu diskHits=%lu misses=%lu negativeHits=%lu "
          "unsupportedSelectorsSkipped=%lu totalSelectorCandidates=%lu hotSize=%u indexSize=%u",
          context ? context : "n/a", s.resolveCalls, s.lowHeapSkips, s.lowHeapRescuedHits, s.lowHeapDiskBypasses,
          s.mapHits, s.hotHits, s.diskHits, s.misses, s.negativeHits,
          static_cast<unsigned long>(unsupportedSelectorSkips_), static_cast<unsigned long>(totalSelectorCandidates_),
          static_cast<unsigned>(hotRuleCache_.size()), static_cast<unsigned>(ruleCount()));
  (void)context;
  (void)s;
}

namespace {
// The flow properties (CssStyle's writingMode, direction, textCombine, unicodeBidi) and whiteSpace, packed the same way
// in the rule cache's payload and in the arena's records: bits 0-1, 2-3, 4-6, 9-11 and 12-14, each 0 when unset. Bits
// 7-8 are free: they held text-orientation, which nothing read.
uint16_t packFlow(const CssStyle& s) {
  return static_cast<uint16_t>(
      (static_cast<unsigned>(s.writingMode) & 3u) | ((static_cast<unsigned>(s.direction) & 3u) << 2) |
      ((static_cast<unsigned>(s.textCombine) & 7u) << 4) | ((static_cast<unsigned>(s.unicodeBidi) & 7u) << 9) |
      ((static_cast<unsigned>(s.whiteSpace) & 7u) << 12));
}

// The rule pool's vertical-align byte (compressStyle, extra bit 7): vertical-align's third bit, whether its length is
// a percentage, whether the length's byte follows, text-transform and part of list-style-type. The flow word has
// two bits left (packFlow; bit 15 is initial-letter's). The rule cache's payload stores vertical-align in bytes of its
// own.
constexpr uint8_t kPoolVerticalAlignBit = 0x01;
constexpr uint8_t kPoolVerticalAlignPercent = 0x02;
constexpr uint8_t kPoolVerticalAlignShift = 0x04;
// And text-transform, three bits from this one up; then the upper two of list-style-type.
constexpr unsigned kPoolTextTransformShift = 3;
constexpr unsigned kPoolListStyleShift = 6;

void unpackFlow(const uint16_t flow, CssStyle& s) {
  s.writingMode = static_cast<CssWritingMode>(flow & 3u);
  s.direction = static_cast<CssDirection>((flow >> 2) & 3u);
  s.textCombine = static_cast<CssTextCombine>((flow >> 4) & 7u);
  s.unicodeBidi = static_cast<CssUnicodeBidi>((flow >> 9) & 7u);
  s.whiteSpace = static_cast<CssWhiteSpace>((flow >> 12) & 7u);
}
}  // namespace

bool CssParser::readCssStylePayload(FsFile& file, CssStyle& style) {
  // Read in one call and taken apart in RAM: a field at a time was ~30 SdFat calls a rule, paid for
  // every rule each time a section build loads the ruleset into its arena.
  std::array<uint8_t, CSS_FIXED_STYLE_BYTES> payload;
  if (file.read(payload.data(), payload.size()) != static_cast<int>(payload.size())) return false;
  return decodeCssStylePayload(payload.data(), style);
}

bool CssParser::readCssStylePayload(serialization::BufferedFileReader& in, CssStyle& style) {
  std::array<uint8_t, CSS_FIXED_STYLE_BYTES> payload;
  if (!in.read(payload.data(), payload.size())) return false;
  return decodeCssStylePayload(payload.data(), style);
}

bool CssParser::decodeCssStylePayload(const uint8_t* const bytes, CssStyle& style) {
  // The payload sets only what its rule declares, and lookupRules reads every record of a selector into
  // one style: without the reset, a record with no font-size kept the previous record's, under its own
  // later order (as decompressStyle resets for the arena path). Found by syfq91, witchling-reader f3e3e1b98.
  style.reset();
  std::array<uint8_t, CSS_FIXED_STYLE_BYTES> payload;
  memcpy(payload.data(), bytes, payload.size());
  size_t at = 0;
  const auto get = [&payload, &at](void* out, const size_t n) {
    if (at + n > payload.size()) return false;  // a field past CSS_FIXED_STYLE_BYTES: see its static_assert
    memcpy(out, payload.data() + at, n);
    at += n;
    return true;
  };
  uint8_t enumVal;
  if (!get(&enumVal, 1)) {
    return false;
  }
  style.textAlign = static_cast<CssTextAlign>(enumVal);

  if (!get(&enumVal, 1)) {
    return false;
  }
  style.fontStyle = static_cast<CssFontStyle>(enumVal);

  if (!get(&enumVal, 1)) {
    return false;
  }
  style.fontWeight = static_cast<CssFontWeight>(enumVal);

  if (!get(&enumVal, 1)) {
    return false;
  }
  style.textDecoration = static_cast<CssTextDecoration>(enumVal);

  auto readLength = [&get](CssLength& len) -> bool {
    if (!get(&len.value, sizeof(len.value))) {
      return false;
    }
    uint8_t unitVal;
    if (!get(&unitVal, 1)) {
      return false;
    }
    len.unit = static_cast<CssUnit>(unitVal);
    return true;
  };

  if (!readLength(style.textIndent) || !readLength(style.marginTop) || !readLength(style.marginBottom) ||
      !readLength(style.marginLeft) || !readLength(style.marginRight) || !readLength(style.paddingTop) ||
      !readLength(style.paddingBottom) || !readLength(style.paddingLeft) || !readLength(style.paddingRight) ||
      !readLength(style.imageHeight) || !readLength(style.imageWidth)) {
    return false;
  }

  uint8_t displayVal;
  if (!get(&displayVal, 1)) {
    return false;
  }
  style.display = static_cast<CssDisplay>(displayVal);

  uint16_t definedBits = 0;
  if (!get(&definedBits, sizeof(definedBits))) {
    return false;
  }
  style.defined.textAlign = (definedBits & 1 << 0) != 0;
  style.defined.fontStyle = (definedBits & 1 << 1) != 0;
  style.defined.fontWeight = (definedBits & 1 << 2) != 0;
  style.defined.textDecoration = (definedBits & 1 << 3) != 0;
  style.defined.textIndent = (definedBits & 1 << 4) != 0;
  style.defined.marginTop = (definedBits & 1 << 5) != 0;
  style.defined.marginBottom = (definedBits & 1 << 6) != 0;
  style.defined.marginLeft = (definedBits & 1 << 7) != 0;
  style.defined.marginRight = (definedBits & 1 << 8) != 0;
  style.defined.paddingTop = (definedBits & 1 << 9) != 0;
  style.defined.paddingBottom = (definedBits & 1 << 10) != 0;
  style.defined.paddingLeft = (definedBits & 1 << 11) != 0;
  style.defined.paddingRight = (definedBits & 1 << 12) != 0;
  style.defined.imageHeight = (definedBits & 1 << 13) != 0;
  style.defined.imageWidth = (definedBits & 1 << 14) != 0;
  style.defined.display = (definedBits & 1 << 15) != 0;
  uint8_t vertAlignVal = 0;
  uint8_t vertAlignDefined = 0;
  uint8_t vertAlignShift = 0;
  if (!get(&vertAlignVal, 1) || !get(&vertAlignDefined, 1) || !get(&vertAlignShift, 1)) {
    return false;
  }
  style.verticalAlign = static_cast<CssVerticalAlign>(vertAlignVal);
  style.defined.verticalAlign = (vertAlignDefined & 0x1) != 0 ? 1 : 0;
  style.verticalAlignPercent = (vertAlignDefined & 0x2) != 0;
  style.verticalAlignShift = static_cast<int8_t>(vertAlignShift);
  uint8_t cssFloatVal = 0;
  if (!get(&cssFloatVal, 1)) {
    return false;
  }
  style.cssFloat = static_cast<CssFloat>(cssFloatVal & 0x3);
  style.defined.cssFloat = (cssFloatVal & 0x4) != 0 ? 1 : 0;
  uint8_t smallCapsVal = 0;
  if (!get(&smallCapsVal, 1)) {
    return false;
  }
  // bit 0 = value, bit 1 = defined (distinguishes explicit "normal" from unset), bit 2 = text-emphasis
  // defined, bits 3-6 = its mark (v31)
  style.smallCaps = (smallCapsVal & 0x1) != 0;
  style.defined.smallCaps = (smallCapsVal & 0x2) != 0 ? 1 : 0;
  style.defined.textEmphasis = (smallCapsVal & 0x4) != 0 ? 1 : 0;
  style.textEmphasis = style.defined.textEmphasis ? static_cast<uint8_t>((smallCapsVal >> 3) & 0xF) : 0;
  uint32_t fontSizeMul = TextScale::kOne;
  uint8_t fontSizeFlags = 0;
  if (!get(&fontSizeMul, sizeof(fontSizeMul)) || !get(&fontSizeFlags, 1)) {
    return false;
  }
  if ((fontSizeFlags & 0x1) != 0) {
    style.fontSizeMultiplier = TextScale::fromRaw(fontSizeMul);
    style.fontSizeRootRelative = (fontSizeFlags & 0x2) != 0;
    style.defined.fontSizeMultiplier = 1;
  }
  style.defined.fontFamily = (fontSizeFlags & 0x4) != 0 ? 1 : 0;
  const bool lineHeightDefined = (fontSizeFlags & 0x8) != 0;
  style.textTransform = static_cast<CssTextTransform>((fontSizeFlags >> 4) & 7u);
  uint8_t blockFlags = 0;
  if (!get(&blockFlags, 1)) {
    return false;
  }
  style.listStyle = static_cast<CssListStyle>((blockFlags & 0x01) | ((blockFlags >> 5) & 0x06));
  style.defined.listStyle = (blockFlags & 0x02) != 0 ? 1 : 0;
  style.pageBreakBefore = (blockFlags & 0x04) != 0;
  style.defined.pageBreakBefore = (blockFlags & 0x08) != 0 ? 1 : 0;
  style.pageBreakAfter = (blockFlags & 0x10) != 0;
  style.defined.pageBreakAfter = (blockFlags & 0x20) != 0 ? 1 : 0;
  uint8_t visibilityFlags = 0;
  if (!get(&visibilityFlags, 1)) {
    return false;
  }
  style.colorTransparent = (visibilityFlags & 0x01) != 0;
  style.defined.colorTransparent = (visibilityFlags & 0x02) != 0 ? 1 : 0;
  style.opacityZero = (visibilityFlags & 0x04) != 0;
  style.defined.opacityZero = (visibilityFlags & 0x08) != 0 ? 1 : 0;
  style.visibilityHidden = (visibilityFlags & 0x10) != 0;
  style.defined.visibilityHidden = (visibilityFlags & 0x20) != 0 ? 1 : 0;
  uint32_t lineHeightEm = 0;
  uint16_t flow = 0;
  uint8_t box[CssBox::kBytes];
  if (!get(&style.fontFamily, sizeof(style.fontFamily)) || !get(&lineHeightEm, sizeof(lineHeightEm)) ||
      !get(&flow, sizeof(flow)) || !get(&style.initialLetter, sizeof(style.initialLetter)) || !get(box, sizeof(box))) {
    return false;
  }
  unpackFlow(flow, style);
  style.box.setBytes(box);
  if (lineHeightDefined) {
    style.lineHeightEm = TextScale::fromRaw(lineHeightEm);
    style.defined.lineHeight = 1;
  }
  return true;
}

void CssParser::writeCssStylePayload(FsFile& file, const CssStyle& style) {
  // Composed in one buffer and written once: a field at a time was ~30 SdFat calls a rule, the
  // bulk of a stylesheet's compile on the device.
  std::array<uint8_t, CSS_FIXED_STYLE_BYTES> payload;
  file.write(payload.data(), encodeCssStylePayload(style, payload.data()));
}

size_t CssParser::encodeCssStylePayload(const CssStyle& style, uint8_t* const payload) {
  size_t at = 0;
  const auto put = [payload, &at](const void* data, const size_t n) {
    if (at + n > CSS_FIXED_STYLE_BYTES) return;  // a field past CSS_FIXED_STYLE_BYTES: see its static_assert
    memcpy(payload + at, data, n);
    at += n;
  };
  const auto put8 = [&put](const uint8_t v) { put(&v, 1); };
  put8(static_cast<uint8_t>(style.textAlign));
  put8(static_cast<uint8_t>(style.fontStyle));
  put8(static_cast<uint8_t>(style.fontWeight));
  put8(static_cast<uint8_t>(style.textDecoration));

  auto writeLength = [&put, &put8](const CssLength& len) {
    put(&len.value, sizeof(len.value));
    put8(static_cast<uint8_t>(len.unit));
  };

  writeLength(style.textIndent);
  writeLength(style.marginTop);
  writeLength(style.marginBottom);
  writeLength(style.marginLeft);
  writeLength(style.marginRight);
  writeLength(style.paddingTop);
  writeLength(style.paddingBottom);
  writeLength(style.paddingLeft);
  writeLength(style.paddingRight);
  writeLength(style.imageHeight);
  writeLength(style.imageWidth);
  put8(static_cast<uint8_t>(style.display));

  uint16_t definedBits = 0;
  if (style.defined.textAlign) definedBits |= 1 << 0;
  if (style.defined.fontStyle) definedBits |= 1 << 1;
  if (style.defined.fontWeight) definedBits |= 1 << 2;
  if (style.defined.textDecoration) definedBits |= 1 << 3;
  if (style.defined.textIndent) definedBits |= 1 << 4;
  if (style.defined.marginTop) definedBits |= 1 << 5;
  if (style.defined.marginBottom) definedBits |= 1 << 6;
  if (style.defined.marginLeft) definedBits |= 1 << 7;
  if (style.defined.marginRight) definedBits |= 1 << 8;
  if (style.defined.paddingTop) definedBits |= 1 << 9;
  if (style.defined.paddingBottom) definedBits |= 1 << 10;
  if (style.defined.paddingLeft) definedBits |= 1 << 11;
  if (style.defined.paddingRight) definedBits |= 1 << 12;
  if (style.defined.imageHeight) definedBits |= 1 << 13;
  if (style.defined.imageWidth) definedBits |= 1 << 14;
  if (style.defined.display) definedBits |= 1 << 15;
  put(&definedBits, sizeof(definedBits));
  put8(static_cast<uint8_t>(style.verticalAlign));
  // bit 0 = defined, bit 1 = its length is a percentage; the length's byte follows (v35)
  put8(static_cast<uint8_t>((style.defined.verticalAlign ? 0x1 : 0x0) | (style.verticalAlignPercent ? 0x2 : 0x0)));
  put8(static_cast<uint8_t>(style.verticalAlignShift));
  // bits 0-1 = value, bit 2 = defined: an explicit "none" takes a lower rule's float off (v42)
  put8(static_cast<uint8_t>(static_cast<uint8_t>(style.cssFloat) | (style.defined.cssFloat ? 0x4 : 0x0)));
  // bit 0 = value, bit 1 = defined (distinguishes explicit "normal" from unset), bit 2 = text-emphasis
  // defined, bits 3-6 = its mark (v31)
  uint8_t smallCapsVal = (style.smallCaps ? 0x1 : 0x0) | (style.defined.smallCaps ? 0x2 : 0x0);
  if (style.defined.textEmphasis) smallCapsVal |= static_cast<uint8_t>(0x4 | ((style.textEmphasis & 0xF) << 3));
  put8(smallCapsVal);
  // font-size multiplier: TextScale's u32 (v37; a float before) + flags byte (bit 0 = defined, bit 1 = relative to
  // the body, v27; bit 2 = font-family defined, v28; bit 3 = line-height defined, v30; bits 4-6 = text-transform, v39)
  const uint32_t fontSizeMul = style.fontSizeMultiplier.raw();
  put(&fontSizeMul, sizeof(fontSizeMul));
  const uint8_t fontSizeFlags = (style.defined.fontSizeMultiplier ? 0x1 : 0x0) |
                                (style.fontSizeRootRelative ? 0x2 : 0x0) | (style.defined.fontFamily ? 0x4 : 0x0) |
                                (style.defined.lineHeight ? 0x8 : 0x0) |
                                static_cast<uint8_t>(static_cast<unsigned>(style.textTransform) << 4);
  put8(fontSizeFlags);
  // Block flags byte: value/defined pairs, same convention as smallCaps above; the list-style-type's upper two bits
  // take the last two.
  const auto listStyle = static_cast<uint8_t>(style.listStyle);
  const uint8_t blockFlags = (listStyle & 0x01) | ((listStyle & 0x06) << 5) | (style.defined.listStyle ? 0x02 : 0x00) |
                             (style.pageBreakBefore ? 0x04 : 0x00) | (style.defined.pageBreakBefore ? 0x08 : 0x00) |
                             (style.pageBreakAfter ? 0x10 : 0x00) | (style.defined.pageBreakAfter ? 0x20 : 0x00);
  put8(blockFlags);
  // Visibility flags byte (v19): value/defined pairs, same convention.
  const uint8_t visibilityFlags = (style.colorTransparent ? 0x01 : 0x00) |
                                  (style.defined.colorTransparent ? 0x02 : 0x00) | (style.opacityZero ? 0x04 : 0x00) |
                                  (style.defined.opacityZero ? 0x08 : 0x00) | (style.visibilityHidden ? 0x10 : 0x00) |
                                  (style.defined.visibilityHidden ? 0x20 : 0x00);
  put8(visibilityFlags);
  put(&style.fontFamily, sizeof(style.fontFamily));
  const uint32_t lineHeightEm = style.lineHeightEm.raw();
  put(&lineHeightEm, sizeof(lineHeightEm));
  const uint16_t flow = packFlow(style);
  put(&flow, sizeof(flow));
  put8(style.initialLetter);
  put(style.box.bytes(), CssBox::kBytes);
  return at;
}

void CssParser::writeComplexTable(FsFile& file) const {
  file.write(reinterpret_cast<const uint8_t*>(&complexBytes_), sizeof(complexBytes_));
  // No late rules, of no sheet: only a compile reads a sheet after the others.
  constexpr std::array<uint8_t, sizeof(lateRuleCount_) + sizeof(lateSheets_) + sizeof(lateRecords_)> kNoLateRules{};
  file.write(kNoLateRules.data(), kNoLateRules.size());
  if (complexBytes_ > 0) file.write(complexTable(), complexBytes_);
}

void CssParser::writeRuleRecord(FsFile& file, const std::string& selector, const uint16_t order,
                                const CssStyle& style) {
  const auto selectorLen = static_cast<uint16_t>(selector.size());
  // The record in one write: its four fields were a card call each for every rule a compile stages.
  if (selectorLen <= MAX_SELECTOR_LENGTH) {
    std::array<uint8_t, sizeof(selectorLen) + MAX_SELECTOR_LENGTH + CSS_RULE_ORDER_BYTES + CSS_FIXED_STYLE_BYTES> rec;
    size_t at = 0;
    memcpy(rec.data() + at, &selectorLen, sizeof(selectorLen));
    at += sizeof(selectorLen);
    memcpy(rec.data() + at, selector.data(), selectorLen);
    at += selectorLen;
    memcpy(rec.data() + at, &order, sizeof(order));
    at += sizeof(order);
    at += encodeCssStylePayload(style, rec.data() + at);
    file.write(rec.data(), at);
    return;
  }
  file.write(reinterpret_cast<const uint8_t*>(&selectorLen), sizeof(selectorLen));
  file.write(reinterpret_cast<const uint8_t*>(selector.data()), selectorLen);
  file.write(reinterpret_cast<const uint8_t*>(&order), sizeof(order));
  writeCssStylePayload(file, style);
}

void CssParser::touchHotRule(const std::string& selector) const {
  auto it = hotRuleCache_.find(selector);
  if (it == hotRuleCache_.end()) {
    return;
  }
  hotRuleLru_.erase(it->second.second);
  hotRuleLru_.push_front(selector);
  it->second.second = hotRuleLru_.begin();
}

void CssParser::cacheHotRule(const std::string& selector, const OrderedStyle& rule) const {
  // Lean/arena builds skip the hot LRU entirely: its ~100 B/entry heap growth is exactly what
  // the CSS floor guarded against, and arena builds resolve from the resident/index store
  // instead (FreeInkBook keeps no such cache). This is a no-op call from the arena index-only
  // path; it is never reached in RESIDENT mode.
  if (leanResolve_) {
    return;
  }
  auto it = hotRuleCache_.find(selector);
  if (it != hotRuleCache_.end()) {
    it->second.first = rule;
    touchHotRule(selector);
    return;
  }

  hotRuleLru_.push_front(selector);
  hotRuleCache_.emplace(selector, std::make_pair(rule, hotRuleLru_.begin()));
  if (hotRuleCache_.size() > HOT_RULE_CACHE_SIZE) {
    const std::string& evictKey = hotRuleLru_.back();
    hotRuleCache_.erase(evictKey);
    hotRuleLru_.pop_back();
  }
}

// Reads the rule record at ruleOffset and returns its style only if the stored
// selector matches `selector` exactly. A mismatch is not an error — it means the
// 32-bit index hash collided and the caller should try the next candidate. A read
// that fails says nothing about the rule: it is the caller's to tell the two apart.
CssParser::RuleRead CssParser::readRuleFromDiskAtOffset(const uint32_t ruleOffset, const std::string& selector,
                                                        CssStyle& outStyle, uint16_t& outOrder) const {
  FsFile file;
  if (!Storage.openFileForRead("CSS", cachePath + rulesCache, file)) return RuleRead::CardFailed;
  const auto read = [&file](void* const out, const size_t bytes) {
    return file.read(out, bytes) == static_cast<int>(bytes);
  };

  // 256 B stack buffer (bounded by MAX_SELECTOR_LENGTH): render-path code, so no
  // heap; not live at the same time as the index-load buffer — both are reached
  // sequentially from lookupRules, so peak stack on this chain stays ~256 B.
  char selectorBuf[MAX_SELECTOR_LENGTH];
  uint16_t selectorLen = 0;
  if (!file.seek(ruleOffset) || !read(&selectorLen, sizeof(selectorLen))) return RuleRead::CardFailed;
  if (selectorLen != selector.size() || selectorLen > MAX_SELECTOR_LENGTH) return RuleRead::OtherSelector;
  if (!read(selectorBuf, selectorLen)) return RuleRead::CardFailed;
  if (std::string_view(selectorBuf, selectorLen) != selector) return RuleRead::OtherSelector;
  return read(&outOrder, sizeof(outOrder)) && readCssStylePayload(file, outStyle) ? RuleRead::Rule
                                                                                  : RuleRead::CardFailed;
}

struct CssParser::Cascade {
  explicit Cascade(const CssParser& owner) : parser(owner) {}
  const CssParser& parser;
  CssStyle result;
  uint32_t ranks[CssStyle::kCascadeProperties] = {};
  void apply(const CssStyle& style, const uint32_t specificity, const uint16_t order) {
    // Every store's rules reach the result here, so the chapter's scope is one test (scopeToSheets).
    if (parser.scopedSheets_ != 0 && !parser.sheetApplies(order)) return;
    result.applyOver(style, specificity << 16 | order, ranks);
  }
};

bool CssParser::lookupRules(const std::string& selector, const uint32_t specificity, Cascade& cascade,
                            const bool allowDiskLookup) const {
  // Rules held in RAM from a parse (rather than loaded from the cache).
  if (!rulesBySelector_.empty()) {
    const auto range = rulesBySelector_.equal_range(selector);
    for (auto it = range.first; it != range.second; ++it) {
      cascade.apply(it->second.style, specificity, it->second.order);
      resolveStats_.mapHits++;
    }
    if (range.first != range.second) return true;
  }

  auto hotIt = hotRuleCache_.find(selector);
  if (hotIt != hotRuleCache_.end()) {
    cascade.apply(hotIt->second.first.style, specificity, hotIt->second.first.order);
    touchHotRule(selector);
    resolveStats_.hotHits++;
    return true;
  }

  if (negativeRuleCache_.find(selector) != negativeRuleCache_.end()) {
    resolveStats_.negativeHits++;
    return false;
  }

  // On the heap (the disk index, with the hot cache) nothing is loaded when memory is short. In arena mode (Phase 2)
  // the ruleset lives in arena memory (a heap-free fill), so load it even under heap pressure.
  if (indexArena_ == nullptr && !allowDiskLookup) {
    resolveStats_.lowHeapDiskBypasses++;
    return false;
  }
  if (!ensureCacheIndexLoaded()) {
    if (!cacheMissing_) resolveStats_.lowHeapSkips++;
    return false;
  }

  // Every record of the selector: a selector redeclared further down has one per declaration
  // (see processRuleBlockWithStyle). Equal hashes are adjacent after the sort.
  const uint32_t h = selectorHash(selector);
  const auto byHash = [](const auto& e, const uint32_t key) { return e.hash < key; };
  OrderedStyle rule;
  int matched = 0;
  bool bypassed = false;
  bool unread = false;  // now or at an element before
  for (RuleRun* const run : {&own_, &late_}) {
    if (run->resident != nullptr) {
      // RESIDENT: the rules are in RAM — resolve by hash with no disk read and no caching
      // (FreeInkBook's model). A hash collision between two distinct selectors is astronomically
      // unlikely at these rule counts and costs at most one wrong style; upstream accepts that
      // rather than paying a disk read to verify the selector string, and so do we. No low-heap
      // guard applies — nothing here touches SD or grows the heap.
      const ResidentEntry* const end = run->resident + run->count;
      for (auto it = std::lower_bound(run->resident, end, h, byHash); it != end && it->hash == h; ++it) {
        CssStyle style;
        decompressStyle(run->stylePool + it->styleOff + 1, style);  // +1 skips the length prefix
        cascade.apply(style, specificity, it->order);
        resolveStats_.diskHits++;  // resolved from the (in-RAM) ruleset
        ++matched;
      }
    } else if (run->index != nullptr) {
      // Payloads are on disk, so honor the low-heap bypass. Each candidate's stored selector is
      // compared, so a 32-bit collision costs a read, not a wrong style.
      if (!allowDiskLookup) {
        resolveStats_.lowHeapDiskBypasses++;
        bypassed = true;
        continue;
      }
      SelectorEntry* const end = run->index + run->count;
      for (auto it = std::lower_bound(run->index, end, h, byHash); it != end && it->hash == h; ++it) {
        if (it->offset == UNREAD_RECORD) {
          unread = true;
          continue;
        }
        const auto read = [&] { return readRuleFromDiskAtOffset(it->offset, selector, rule.style, rule.order); };
        RuleRead result = read();
        if (result == RuleRead::CardFailed) result = read();  // a card fails one now and then
        if (result == RuleRead::Rule) {
          cascade.apply(rule.style, specificity, rule.order);
          resolveStats_.diskHits++;
          ++matched;
        } else if (result == RuleRead::CardFailed) {
          // Missed, and not asked for again in this build: a place that never reads would cost its time at
          // every element of the chapter.
          LOG_ERR("CSS", "The card did not give a rule for %s", selector.c_str());
          it->offset = UNREAD_RECORD;
          run->unread = unread = true;
          resolveStats_.lowHeapSkips++;
        }
      }
    }
  }
  if (matched == 1 && !unread && indexArena_ == nullptr) cacheHotRule(selector, rule);
  if (matched > 0) return true;
  // A miss in RAM is a cheap re-scan next time, and one that did not look everywhere is none.
  if (bypassed || isArenaResident()) return false;
  if (negativeRuleCache_.size() >= NEGATIVE_CACHE_SIZE) {
    negativeRuleCache_.clear();
  }
  negativeRuleCache_.insert(selector);
  return false;
}

bool CssParser::ensureCacheIndexLoaded() const {
  if (cacheIndexLoaded_) {
    return true;
  }
  if (cacheMissing_) return false;
  if (indexArena_ != nullptr) {
    if (arenaLoadAttempted_) return false;  // see the member: one load per build, at setup
    arenaLoadAttempted_ = true;
  }
  rulesRefused_ = false;

  if (cachePath.empty()) {
    cacheMissing_ = true;
    return false;
  }

  FsFile file;
  if (!Storage.openFileForRead("CSS", cachePath + rulesCache, file)) {
    cacheMissing_ = !hasCache();
    return false;
  }
  // A cache of another version, or one that ends in no valid sheet table, goes: the open compiles the CSS again.
  const auto discard = [&] {
    file.close();
    Storage.remove((cachePath + rulesCache).c_str());
    return false;
  };

  uint8_t version = 0;
  if (file.read(&version, 1) != 1) {  // the card, not the cache: it stays
    file.close();
    return false;
  }
  if (version != CssParser::CSS_CACHE_VERSION) {
    return discard();
  }

  uint16_t ruleCount = 0;
  if (file.read(&ruleCount, sizeof(ruleCount)) != sizeof(ruleCount) || ruleCount > MAX_RULES) {
    file.close();
    return false;
  }

  uint32_t totalCandidates = 0;
  uint32_t unsupportedSkips = 0;
  uint8_t flags = 0;
  uint16_t complexBytes = 0;
  uint16_t lateRules = 0;
  uint64_t lateSheets = 0;
  uint32_t lateRecords = 0;
  if (file.read(reinterpret_cast<uint8_t*>(&totalCandidates), sizeof(totalCandidates)) != sizeof(totalCandidates) ||
      file.read(reinterpret_cast<uint8_t*>(&unsupportedSkips), sizeof(unsupportedSkips)) != sizeof(unsupportedSkips) ||
      file.read(&flags, 1) != 1 || file.read(&complexBytes, sizeof(complexBytes)) != sizeof(complexBytes) ||
      complexBytes > MAX_COMPLEX_BYTES || file.read(&lateRules, sizeof(lateRules)) != sizeof(lateRules) ||
      lateRules > ruleCount || file.read(&lateSheets, sizeof(lateSheets)) != sizeof(lateSheets) ||
      file.read(&lateRecords, sizeof(lateRecords)) != sizeof(lateRecords)) {
    file.close();
    return false;
  }
  hasIdSelectors_ = (flags & 0x01) != 0;
  rulesTruncated_ = (flags & 0x02) != 0;
  hasFirstLetterRules_ = (flags & 0x04) != 0;
  lateSheetCut_ = (flags & 0x08) != 0;
  lateSheetRetried_ = (flags & 0x10) != 0;
  fileRuleCount_ = ruleCount;
  lateRuleCount_ = lateRules;
  lateSheets_ = lateSheets;
  lateRecords_ = lateRecords;
  if (rulesTruncated_) {
    LOG_ERR("CSS", "This book's stylesheets exceed %zu rules; the rules past the cap are not applied", MAX_RULES);
  }

  // v10: index is immediately after the header (v23: and the complex-rule table); read after the
  // sheet table at the file's end (v36).
  dropIndex();  // clears both runs, on the heap or in an arena
  hotRuleCache_.clear();
  hotRuleLru_.clear();
  negativeRuleCache_.clear();

  // The complex rules are always in RAM (see complexTable): in the arena next to the index, or on
  // the heap. Placed before the index so a failed RESIDENT attempt rewinds only past itself.
  if (complexBytes > 0) {
    uint8_t* table = nullptr;
    if (indexArena_) {
      table = static_cast<uint8_t*>(indexArena_->alloc(complexBytes, 1));
    } else {
      complexHeap_ = makeUniqueNoThrow<uint8_t[]>(complexBytes);
      table = complexHeap_.get();
    }
    if (table == nullptr || file.read(table, complexBytes) != complexBytes || !complexTableValid(table, complexBytes)) {
      LOG_ERR("CSS", "Could not load %u bytes of complex CSS rules", static_cast<unsigned>(complexBytes));
      rulesRefused_ = table == nullptr;
      file.close();
      dropIndex();
      return false;
    }
    if (indexArena_) complexArena_ = table;
    complexBytes_ = complexBytes;
  }

  // The sheet table, from the file's end, on the heap. A v36 file always ends in one, written last: one that does not
  // is damaged (a write cut off), not old, and goes, so that the open compiles the stylesheets again (Epub::load)
  // rather than resolve every chapter against every sheet. No memory for it: every sheet applies, and
  // sheetTableRefused() says so, for the build to be cached CSS-degraded and asked again (loadFromCache).
  const size_t indexEnd =
      CSS_CACHE_HEADER_BYTES + complexBytes + static_cast<size_t>(ruleCount) * sizeof(SelectorEntry);
  const SheetTableLoad sheetTable = loadSheetTable(file, indexEnd);
  if (sheetTable == SheetTableLoad::Damaged) {
    LOG_ERR("CSS", "Damaged sheet table: compiling the CSS again");
    dropIndex();
    return discard();
  }
  if (sheetTable == SheetTableLoad::Unread) {
    LOG_ERR("CSS", "The sheet table did not read");
    file.close();
    dropIndex();
    return false;
  }
  totalSelectorCandidates_ = totalCandidates;
  unsupportedSelectorSkips_ = unsupportedSkips;
  bool loaded = loadRun(file, own_);
  if (loaded && lateRulesWanted_ && !loadRun(file, late_)) {
    // The memory that is not there for these costs the chapter no other style.
    LOG_ERR("CSS", "Without the %u rules of a long stylesheet", static_cast<unsigned>(lateRules));
    loaded = rulesRefused_;
    rulesRefused_ = false;
  }
  file.close();
  if (!loaded) {
    own_ = RuleRun{};
    if (indexArena_ == nullptr) dropIndex();
    return false;  // from a lent region the caller falls back to a released build
  }
  cacheIndexLoaded_ = true;
  // Counted, as the next lookup that reads the index again may find the memory (missedRules).
  if (indexArena_ == nullptr && lateRulesMissing()) resolveStats_.lowHeapSkips++;
  return true;
}

bool CssParser::loadRun(FsFile& file, RuleRun& run) const {
  rulesRefused_ = false;
  run = RuleRun{};
  const bool late = &run == &late_;
  const auto ownRules = static_cast<uint16_t>(fileRuleCount_ - lateRuleCount_);
  const uint16_t count = late ? lateRuleCount_ : ownRules;
  if (count == 0) return true;
  const uint32_t indexStart = CSS_CACHE_HEADER_BYTES + complexBytes_;
  // Arena mode (Phase 2): prefer the resident {hash, CssStyle} ruleset (in-RAM resolve, no
  // disk reads — see loadArenaResident); fall back to an arena-backed offset index when the
  // resident array won't fit. Payloads stay on disk then (readRuleFromDiskAtOffset).
  if (indexArena_ != nullptr &&
      loadArenaResident(file, run, count, late ? lateRecords_ : indexStart + fileRuleCount_ * sizeof(SelectorEntry))) {
    return true;
  }
  const size_t bytes = count * sizeof(SelectorEntry);
  BuildArena::Block block;
  std::unique_ptr<SelectorEntry[]> onHeap;
  SelectorEntry* index = nullptr;
  if (indexArena_ != nullptr) {
    block = indexArena_->reserveBlock();
    index = indexArena_->allocArray<SelectorEntry>(count);
  } else if (heapHasBlockFor(bytes)) {
    onHeap = makeUniqueNoThrow<SelectorEntry[]>(count);
    index = onHeap.get();
  }
  rulesRefused_ = index == nullptr;
  if (index == nullptr) {
    LOG_ERR("CSS", "No %zu bytes for the index of %u rules", bytes, static_cast<unsigned>(count));
  }
  if (index == nullptr || !file.seek(indexStart + (late ? ownRules * sizeof(SelectorEntry) : 0)) ||
      file.read(reinterpret_cast<uint8_t*>(index), bytes) != static_cast<int>(bytes)) {
    if (block.valid()) indexArena_->release(block);
    return false;
  }
  if (block.valid()) indexArena_->commit(block);
  run.count = count;
  run.index = index;
  run.onHeap = std::move(onHeap);
  LOG_DBG("CSS", "Loaded CSS index (%s, disk payloads): %u selectors (unsupported=%lu/%lu)",
          indexArena_ != nullptr ? "arena" : "heap", static_cast<unsigned>(count),
          static_cast<unsigned long>(unsupportedSelectorSkips_), static_cast<unsigned long>(totalSelectorCandidates_));
  return true;
}

bool CssParser::loadLateRules() {
  lateRulesWanted_ = true;
  if (late_.count == lateRuleCount_) return true;
  FsFile file;
  if (!Storage.openFileForRead("CSS", cachePath + rulesCache, file)) return false;
  const bool loaded = loadRun(file, late_);
  file.close();
  rulesRefused_ = false;  // the others are loaded
  if (!loaded) return false;
  hotRuleCache_.clear();
  hotRuleLru_.clear();
  negativeRuleCache_.clear();
  return true;
}

void CssBox::cascadeFrom(const CssBox& base, const uint32_t rank, uint32_t* const ranks) {
  // The same test as CssStyle::applyOver's.
  const auto take = [rank, ranks](const bool alreadySet, const int longhand) {
    if (ranks == nullptr) return true;
    if (alreadySet && rank < ranks[longhand]) return false;
    ranks[longhand] = rank;
    return true;
  };
  uint32_t v = value();
  const uint32_t b = base.value();
  for (unsigned i = 0; i < 4; ++i) {
    const unsigned shift = i * kSideBits;
    const unsigned mine = (v >> shift) & 31u;
    const unsigned theirs = (b >> shift) & 31u;
    unsigned width = mine % kWidthCodes;
    unsigned style = mine / kWidthCodes;
    if (theirs % kWidthCodes != 0 && take(width != 0, 2 * i)) width = theirs % kWidthCodes;
    if (theirs / kWidthCodes != 0 && take(style != 0, 2 * i + 1)) style = theirs / kWidthCodes;
    v = (v & ~(31u << shift)) | (style * kWidthCodes + width) << shift;
  }
  const uint32_t backgroundMask = 3u << kBackgroundShift;
  if ((b & backgroundMask) != 0 && take((v & backgroundMask) != 0, 8)) v = (v & ~backgroundMask) | (b & backgroundMask);
  v |= b & (3u << kRuleShift);  // the <hr> facts only add up
  store(v);
}

// --- Sparse CssStyle compression for the resident pool ---
// A style is serialized to a canonical, SPARSE record: only the fields the 'defined' mask
// flags are written (a real rule sets a handful of the 34 properties). Because the encoding is
// canonical, two equivalent styles produce identical bytes, so dedup is a memcmp — and lookup
// decompresses back to a full CssStyle. Values are copied with memcpy so the byte-packed
// (unaligned) records are safe to read on the C3.

// Worst case: 4 (mask) + 2 (packed enums) + 1 (extra values) + 2 (the flow word) + the initial-letter (1) + the box
// (3) + the vertical-align byte and its length (2) + 11 lengths * 5 + 2 multipliers * 4 + the font-family hash (4)
// + the text-emphasis mark (1) = 83 bytes.
constexpr size_t kMaxCompressedStyle = 4 + 2 + 1 + 2 + 1 + CssBox::kBytes + 2 + 11 * 5 + 2 * 4 + 4 + 1;

// Canonical "which properties are set" mask: the defined bits of the first 27 properties (0-26; the extra byte below
// flags font-family, text-emphasis and the flow properties, which have no defined bit), then the high bit of
// `display` in bit 30 -- the uint16 of enum values below is full. Bits 27-29 are free. The invisibility properties
// (bits 24-26) have no value bit: by the CssStyle invariant a defined one is always true. Bit
// order is the pool's dedup key and must stay stable within a build (the pool is rebuilt each
// load, so it never persists to disk).
static uint32_t packDefinedMask(const CssPropertyFlags& d) {
  return (d.textAlign << 0) | (d.fontStyle << 1) | (d.fontWeight << 2) | (d.textDecoration << 3) | (d.textIndent << 4) |
         (d.marginTop << 5) | (d.marginBottom << 6) | (d.marginLeft << 7) | (d.marginRight << 8) | (d.paddingTop << 9) |
         (d.paddingBottom << 10) | (d.paddingLeft << 11) | (d.paddingRight << 12) | (d.imageHeight << 13) |
         (d.imageWidth << 14) | (d.display << 15) | (d.verticalAlign << 16) | (d.listStyle << 17) |
         (d.pageBreakBefore << 18) | (d.pageBreakAfter << 19) | (d.lineHeight << 20) | (d.fontSizeMultiplier << 21) |
         (d.cssFloat << 22) | (d.smallCaps << 23) | (d.colorTransparent << 24) | (d.opacityZero << 25) |
         (d.visibilityHidden << 26);
}

// Serialize `s` into `out` (>= kMaxCompressedStyle bytes); returns the record length.
static size_t compressStyle(const CssStyle& s, uint8_t* out) {
  uint8_t* p = out;
  uint32_t mask = packDefinedMask(s.defined);
  if (s.defined.display && (static_cast<unsigned>(s.display) & 2u)) mask |= 1u << 30;
  // Bit 31 announces a byte of values the uint16 below has no room for, written after it: an
  // explicit `inherit` of font-weight (bit 0) and of font-style (bit 1), a font-size relative to
  // the body (bit 2), a font-family (bit 3: its hash follows the multipliers), a flow property or white-space (bit 4:
  // the flow word, packFlow, follows this byte), a text-emphasis (bit 5: its mark byte follows the hash), and a box
  // (bit 6: its three bytes follow the flow word and the initial-letter byte), and the vertical-align byte (bit 7: it
  // and its length's byte follow the box). An initial-letter is bit 15 of the flow word, which packFlow leaves free:
  // its byte follows the word.
  uint8_t extra = 0;
  if (s.defined.fontWeight && s.fontWeight == CssFontWeight::Inherit) extra |= 0x01;
  if (s.defined.fontStyle && s.fontStyle == CssFontStyle::Inherit) extra |= 0x02;
  if (s.defined.fontSizeMultiplier && s.fontSizeRootRelative) extra |= 0x04;
  if (s.defined.fontFamily) extra |= 0x08;
  constexpr uint16_t kInitialLetterFollows = 0x8000;
  const uint16_t flow = static_cast<uint16_t>(packFlow(s) | (s.hasInitialLetter() ? kInitialLetterFollows : 0));
  // Bit 7 announces the vertical-align byte (kPoolVerticalAlign*): what the two bits of the uint16 below leave out.
  uint8_t verticalAlignByte = 0;
  if (s.defined.verticalAlign) {
    if (static_cast<unsigned>(s.verticalAlign) & 4u) verticalAlignByte |= kPoolVerticalAlignBit;
    if (s.verticalAlignPercent) verticalAlignByte |= kPoolVerticalAlignPercent;
    if (s.verticalAlignShift != 0) verticalAlignByte |= kPoolVerticalAlignShift;
  }
  verticalAlignByte |= static_cast<uint8_t>(static_cast<unsigned>(s.textTransform) << kPoolTextTransformShift);
  if (s.defined.listStyle) {
    verticalAlignByte |= static_cast<uint8_t>((static_cast<unsigned>(s.listStyle) >> 1) << kPoolListStyleShift);
  }
  if (flow != 0) extra |= 0x10;
  if (s.defined.textEmphasis) extra |= 0x20;
  if (s.box.any()) extra |= 0x40;
  if (verticalAlignByte != 0) extra |= 0x80;
  if (extra != 0) mask |= 1u << 31;
  std::memcpy(p, &mask, 4);
  p += 4;
  uint16_t enums = 0;
  const CssPropertyFlags& d = s.defined;
  if (d.textAlign) enums |= static_cast<uint16_t>((static_cast<unsigned>(s.textAlign) & 7u) << 0);
  if (d.fontStyle) enums |= static_cast<uint16_t>((static_cast<unsigned>(s.fontStyle) & 1u) << 3);
  if (d.fontWeight) enums |= static_cast<uint16_t>((static_cast<unsigned>(s.fontWeight) & 1u) << 4);
  if (d.textDecoration) enums |= static_cast<uint16_t>((static_cast<unsigned>(s.textDecoration) & 3u) << 5);
  if (d.display) enums |= static_cast<uint16_t>((static_cast<unsigned>(s.display) & 1u) << 7);
  if (d.verticalAlign) enums |= static_cast<uint16_t>((static_cast<unsigned>(s.verticalAlign) & 3u) << 8);
  if (d.listStyle) enums |= static_cast<uint16_t>((static_cast<unsigned>(s.listStyle) & 1u) << 10);
  if (d.pageBreakBefore) enums |= static_cast<uint16_t>((s.pageBreakBefore ? 1u : 0u) << 11);
  if (d.pageBreakAfter) enums |= static_cast<uint16_t>((s.pageBreakAfter ? 1u : 0u) << 12);
  if (d.cssFloat) enums |= static_cast<uint16_t>((static_cast<unsigned>(s.cssFloat) & 3u) << 13);
  if (d.smallCaps) enums |= static_cast<uint16_t>((s.smallCaps ? 1u : 0u) << 15);
  std::memcpy(p, &enums, 2);
  p += 2;
  if (extra != 0) *p++ = extra;
  if (flow != 0) {
    std::memcpy(p, &flow, 2);
    p += 2;
    if ((flow & kInitialLetterFollows) != 0) *p++ = s.initialLetter;
  }
  if (s.box.any()) {
    std::memcpy(p, s.box.bytes(), CssBox::kBytes);
    p += CssBox::kBytes;
  }
  if (verticalAlignByte != 0) {
    *p++ = verticalAlignByte;
    if ((verticalAlignByte & kPoolVerticalAlignShift) != 0) *p++ = static_cast<uint8_t>(s.verticalAlignShift);
  }
  const auto putLen = [&](bool def, const CssLength& l) {
    if (def) {
      std::memcpy(p, &l.value, 4);
      p += 4;
      *p++ = static_cast<uint8_t>(l.unit);
    }
  };
  putLen(d.textIndent, s.textIndent);
  putLen(d.marginTop, s.marginTop);
  putLen(d.marginBottom, s.marginBottom);
  putLen(d.marginLeft, s.marginLeft);
  putLen(d.marginRight, s.marginRight);
  putLen(d.paddingTop, s.paddingTop);
  putLen(d.paddingBottom, s.paddingBottom);
  putLen(d.paddingLeft, s.paddingLeft);
  putLen(d.paddingRight, s.paddingRight);
  putLen(d.imageHeight, s.imageHeight);
  putLen(d.imageWidth, s.imageWidth);
  if (d.lineHeight) {
    std::memcpy(p, &s.lineHeightEm, 4);
    p += 4;
  }
  if (d.fontSizeMultiplier) {
    std::memcpy(p, &s.fontSizeMultiplier, 4);
    p += 4;
  }
  if (d.fontFamily) {
    std::memcpy(p, &s.fontFamily, 4);
    p += 4;
  }
  if (d.textEmphasis) *p++ = s.textEmphasis;
  return static_cast<size_t>(p - out);
}

// Inverse of compressStyle: rebuild a full CssStyle from a compressed record.
static void decompressStyle(const uint8_t* in, CssStyle& out) {
  out.reset();
  const uint8_t* p = in;
  uint32_t mask = 0;
  std::memcpy(&mask, p, 4);
  p += 4;
  uint16_t enums = 0;
  std::memcpy(&enums, p, 2);
  p += 2;
  const uint8_t extra = ((mask >> 31) & 1u) ? *p++ : 0;
  if ((extra & 0x10) != 0) {
    uint16_t flow = 0;
    std::memcpy(&flow, p, 2);
    p += 2;
    unpackFlow(flow, out);
    if ((flow & 0x8000) != 0) out.initialLetter = *p++;  // compressStyle's kInitialLetterFollows
  }
  if ((extra & 0x40) != 0) {
    out.box.setBytes(p);
    p += CssBox::kBytes;
  }
  uint8_t verticalAlignByte = 0;
  int8_t verticalAlignShift = 0;
  if ((extra & 0x80) != 0) {
    verticalAlignByte = *p++;
    if ((verticalAlignByte & kPoolVerticalAlignShift) != 0) verticalAlignShift = static_cast<int8_t>(*p++);
    out.textTransform = static_cast<CssTextTransform>((verticalAlignByte >> kPoolTextTransformShift) & 7u);
  }
  const auto isDefined = [&](int index) { return (mask >> index) & 1u; };
  CssPropertyFlags& d = out.defined;
  d.textAlign = isDefined(0);
  d.fontStyle = isDefined(1);
  d.fontWeight = isDefined(2);
  d.textDecoration = isDefined(3);
  d.textIndent = isDefined(4);
  d.marginTop = isDefined(5);
  d.marginBottom = isDefined(6);
  d.marginLeft = isDefined(7);
  d.marginRight = isDefined(8);
  d.paddingTop = isDefined(9);
  d.paddingBottom = isDefined(10);
  d.paddingLeft = isDefined(11);
  d.paddingRight = isDefined(12);
  d.imageHeight = isDefined(13);
  d.imageWidth = isDefined(14);
  d.display = isDefined(15);
  d.verticalAlign = isDefined(16);
  d.listStyle = isDefined(17);
  d.pageBreakBefore = isDefined(18);
  d.pageBreakAfter = isDefined(19);
  d.lineHeight = isDefined(20);
  d.fontSizeMultiplier = isDefined(21);
  d.cssFloat = isDefined(22);
  d.smallCaps = isDefined(23);
  d.colorTransparent = isDefined(24);
  d.opacityZero = isDefined(25);
  d.visibilityHidden = isDefined(26);
  d.fontFamily = (extra & 0x08) != 0 ? 1 : 0;
  d.textEmphasis = (extra & 0x20) != 0 ? 1 : 0;
  out.colorTransparent = d.colorTransparent;  // defined is true (packDefinedMask)
  out.opacityZero = d.opacityZero;
  out.visibilityHidden = d.visibilityHidden;
  if (d.textAlign) out.textAlign = static_cast<CssTextAlign>(enums & 7u);
  if (d.fontStyle) {
    out.fontStyle = (extra & 0x02) ? CssFontStyle::Inherit : static_cast<CssFontStyle>((enums >> 3) & 1u);
  }
  if (d.fontWeight) {
    out.fontWeight = (extra & 0x01) ? CssFontWeight::Inherit : static_cast<CssFontWeight>((enums >> 4) & 1u);
  }
  if (d.textDecoration) out.textDecoration = static_cast<CssTextDecoration>((enums >> 5) & 3u);
  if (d.display) out.display = static_cast<CssDisplay>(((enums >> 7) & 1u) | (((mask >> 30) & 1u) << 1));
  if (d.verticalAlign) {
    out.verticalAlign = static_cast<CssVerticalAlign>(((enums >> 8) & 3u) |
                                                      ((verticalAlignByte & kPoolVerticalAlignBit) != 0 ? 4u : 0u));
    out.verticalAlignShift = verticalAlignShift;
    out.verticalAlignPercent = (verticalAlignByte & kPoolVerticalAlignPercent) != 0;
  }
  if (d.listStyle) {
    out.listStyle =
        static_cast<CssListStyle>(((enums >> 10) & 1u) | (((verticalAlignByte >> kPoolListStyleShift) & 3u) << 1));
  }
  if (d.pageBreakBefore) out.pageBreakBefore = ((enums >> 11) & 1u) != 0;
  if (d.pageBreakAfter) out.pageBreakAfter = ((enums >> 12) & 1u) != 0;
  if (d.cssFloat) out.cssFloat = static_cast<CssFloat>((enums >> 13) & 3u);
  if (d.smallCaps) out.smallCaps = ((enums >> 15) & 1u) != 0;
  const auto getLen = [&](bool def, CssLength& l) {
    if (def) {
      std::memcpy(&l.value, p, 4);
      p += 4;
      l.unit = static_cast<CssUnit>(*p++);
    }
  };
  getLen(d.textIndent, out.textIndent);
  getLen(d.marginTop, out.marginTop);
  getLen(d.marginBottom, out.marginBottom);
  getLen(d.marginLeft, out.marginLeft);
  getLen(d.marginRight, out.marginRight);
  getLen(d.paddingTop, out.paddingTop);
  getLen(d.paddingBottom, out.paddingBottom);
  getLen(d.paddingLeft, out.paddingLeft);
  getLen(d.paddingRight, out.paddingRight);
  getLen(d.imageHeight, out.imageHeight);
  getLen(d.imageWidth, out.imageWidth);
  if (d.lineHeight) {
    std::memcpy(&out.lineHeightEm, p, 4);
    p += 4;
  }
  if (d.fontSizeMultiplier) {
    std::memcpy(&out.fontSizeMultiplier, p, 4);
    p += 4;
    out.fontSizeRootRelative = (extra & 0x04) != 0;
  }
  if (d.fontFamily) {
    std::memcpy(&out.fontFamily, p, 4);
    p += 4;
  }
  if (d.textEmphasis) out.textEmphasis = *p;
}

// Stream the whole ruleset into the arena as a sorted {hash, styleOff} index plus a pool of
// DISTINCT, sparse-COMPRESSED styles so resolveStyle runs entirely in RAM (FreeInkBook's model,
// adapted, with dedup + compression). One sequential pass over the payload block; each style is
// compressed (compressStyle) and, being canonical, deduplicated by a memcmp against the existing
// length-prefixed pool records. Identical styles (Calibre) collapse to one record, and each is
// far smaller than a flat CssStyle, so a large/repetitive sheet that a flat array couldn't hold
// still fits. Returns false without disturbing arena state when even this won't fit; the caller
// then tries the smaller offset index.
bool CssParser::loadArenaResident(FsFile& file, RuleRun& run, const uint16_t count, const uint32_t records) const {
  // Reserve a block so a failed attempt (won't fit, or a stream error) leaves the arena
  // cursor exactly where it was — the caller then reuses that space for the smaller offset
  // index. The file stays open; the caller (ensureCacheIndexLoaded) owns closing it.
  auto block = indexArena_->reserveBlock();
  auto* const index = indexArena_->allocArray<ResidentEntry>(count);
  if (index == nullptr) {
    indexArena_->release(block);
    return false;  // even the index won't fit — caller falls back to the offset index
  }

  // Compressed distinct-style pool: contiguous [u8 len][len bytes] records bump-allocated right
  // after the index (only these allocations happen during the loop, so the pool stays contiguous
  // and self-delimiting for the dedup scan). styleOff addresses each record's length prefix.
  uint8_t* poolBase = nullptr;
  size_t poolBytes = 0;
  uint16_t poolCount = 0;

  // The records are streamed in one sequential pass (fixed-size payloads → no per-record seeking).
  if (!file.seek(records)) {
    indexArena_->release(block);
    return false;
  }
  char selectorBuf[MAX_SELECTOR_LENGTH];
  uint8_t rec[kMaxCompressedStyle];
  // The records through a window on the stack: a rule is four reads (its selector's length, the selector, its order
  // and its payload), some 1,800 SdFat calls for a book's stylesheet at every section build (X3, 2026-11-13).
  uint8_t window[512];
  serialization::BufferedFileReader in(file, window, sizeof(window));
  for (uint16_t i = 0; i < count; ++i) {
    uint16_t selectorLen = 0;
    uint16_t order = 0;
    if (!in.readPod(selectorLen) || selectorLen > MAX_SELECTOR_LENGTH || !in.read(selectorBuf, selectorLen) ||
        !in.readPod(order)) {
      indexArena_->release(block);
      return false;
    }
    CssStyle style;
    if (!readCssStylePayload(in, style)) {
      indexArena_->release(block);
      return false;
    }
    const size_t recLen = compressStyle(style, rec);

    // Intern: reuse an identical record if we've already stored one (memcmp over the canonical
    // compressed bytes), else append a new [len][bytes] record to the pool.
    uint32_t off = 0;
    bool found = false;
    for (size_t scan = 0; scan < poolBytes;) {
      const size_t existingLen = poolBase[scan];
      if (existingLen == recLen && std::memcmp(poolBase + scan + 1, rec, recLen) == 0) {
        off = static_cast<uint32_t>(scan);
        found = true;
        break;
      }
      scan += 1 + existingLen;
    }
    if (!found) {
      auto* slot = static_cast<uint8_t*>(indexArena_->alloc(1 + recLen, 1));
      // The pool grew past the arena even after dedup, or past what a 16-bit styleOff addresses
      // (no arena is that large today) — fall back to the index.
      if (slot == nullptr || (poolBase != nullptr && slot - poolBase > UINT16_MAX)) {
        indexArena_->release(block);
        return false;
      }
      if (poolBase == nullptr) poolBase = slot;  // first record anchors the pool
      off = static_cast<uint32_t>(slot - poolBase);
      slot[0] = static_cast<uint8_t>(recLen);
      std::memcpy(slot + 1, rec, recLen);
      poolBytes = static_cast<size_t>(off) + 1 + recLen;
      ++poolCount;
    }
    index[i] =
        ResidentEntry{selectorHash(std::string_view(selectorBuf, selectorLen)), static_cast<uint16_t>(off), order};
  }
  // Sort by hash so lookupRules can binary-search, matching the on-disk index ordering.
  sortByHash(index, count);
  indexArena_->commit(block);
  run.count = count;
  run.styleCount = poolCount;
  run.poolBytes = static_cast<uint32_t>(poolBytes);
  run.resident = index;
  run.stylePool = poolBase;
  LOG_DBG("CSS", "Loaded CSS RESIDENT in arena: %u selectors -> %u distinct styles, %u index + %u pool bytes",
          static_cast<unsigned>(count), static_cast<unsigned>(poolCount),
          static_cast<unsigned>(static_cast<size_t>(count) * sizeof(ResidentEntry)), static_cast<unsigned>(poolBytes));
  return true;
}

// Forget the current ruleset view — on the heap or either arena layout — and reset the
// loaded flag so ensureCacheIndexLoaded() reloads. Arena memory is owned by the arena
// (reset per build), so we only drop the non-owning pointers here.
void CssParser::dropIndex() const {
  own_ = RuleRun{};
  late_ = RuleRun{};
  complexHeap_.reset();
  complexArena_ = nullptr;
  complexBytes_ = 0;
  complexCapacity_ = 0;
  freeSheetTable();
  cacheIndexLoaded_ = false;
}

CssParser::ResidentFootprint CssParser::getResidentFootprint() const {
  ResidentFootprint f;
  if (!isArenaResident()) return f;  // only the RESIDENT layout has a pooled footprint
  f.ruleCount = static_cast<uint16_t>(own_.count + late_.count);
  f.distinctStyles = static_cast<uint16_t>(own_.styleCount + late_.styleCount);
  f.indexBytes = static_cast<uint32_t>(f.ruleCount) * sizeof(ResidentEntry);
  f.poolBytes = own_.poolBytes + late_.poolBytes;
  return f;
}

// --- Complex rules (see CssParser.h, complexTable) ---

bool CssParser::growComplexTable(const size_t needed) {
  if (needed <= complexCapacity_) return true;
  if (needed > MAX_COMPLEX_BYTES) return false;
  const size_t capacity =
      std::min(MAX_COMPLEX_BYTES, std::max<size_t>(needed, complexCapacity_ ? complexCapacity_ * 2u : 256u));
  auto grown = makeUniqueNoThrow<uint8_t[]>(capacity);
  if (!grown) {
    LOG_ERR("CSS", "No heap for %u bytes of complex CSS rules", static_cast<unsigned>(capacity));
    return false;
  }
  if (complexHeap_) std::memcpy(grown.get(), complexHeap_.get(), complexBytes_);
  complexHeap_ = std::move(grown);
  complexCapacity_ = static_cast<uint16_t>(capacity);
  return true;
}

bool CssParser::addComplexRule(const std::string_view selector, const CssStyle& style, const uint16_t order,
                               const bool firstLetter) {
  // The compounds right to left, the subject first, each step marked when it must be the parent
  // of the step before it (`div > p`) rather than any ancestor (`div p`).
  Compound compounds[MAX_COMPLEX_STEPS];
  uint8_t steps[MAX_COMPLEX_STEPS] = {};
  size_t count = 0;
  uint32_t specificity = 0;
  for (std::string_view rest = selector;;) {
    size_t start = rest.size();
    while (start > 0 && rest[start - 1] != ' ' && rest[start - 1] != '>') --start;
    if (count == MAX_COMPLEX_STEPS || !parseCompound(rest.substr(start), compounds[count])) return false;
    specificity = addSpecificity(specificity, compounds[count].specificity());
    rest = rest.substr(0, start);
    ++count;
    if (rest.empty()) break;
    int children = 0;
    while (!rest.empty() && (rest.back() == ' ' || rest.back() == '>')) {
      children += rest.back() == '>' ? 1 : 0;
      rest.remove_suffix(1);
    }
    if (rest.empty() || children > 1 || count == MAX_COMPLEX_STEPS) return false;
    if (children == 1) steps[count] = STEP_CHILD;
  }
  uint8_t styleBytes[kMaxCompressedStyle];
  const size_t styleLen = compressStyle(style, styleBytes);

  if (complexBytes_ == 0) {
    if (!growComplexTable(COMPLEX_HEADER_BYTES)) return false;
    std::memset(complexHeap_.get(), 0, COMPLEX_HEADER_BYTES);
    complexBytes_ = COMPLEX_HEADER_BYTES;
  }
  if (complexHeap_.get()[1] >= MAX_COMPLEX_RULES) return false;

  // Each compound's index, interning it when the table does not have it yet. A cap reached part
  // way leaves the compounds interned so far unreferenced, which costs their bytes and nothing else.
  const auto intern = [this](const Compound& compound) -> int {
    uint8_t bytes[MAX_COMPOUND_BYTES];
    const size_t len = compound.serialize(bytes);
    const size_t compoundsEnd = COMPLEX_HEADER_BYTES + readU16(complexHeap_.get() + 2);
    for (size_t pos = COMPLEX_HEADER_BYTES, i = 0; i < complexHeap_.get()[0]; ++i) {
      const size_t existing = compoundSize(complexHeap_.get()[pos]);
      if (existing == len && std::memcmp(complexHeap_.get() + pos, bytes, len) == 0) return static_cast<int>(i);
      pos += existing;
    }
    if (complexHeap_.get()[0] >= MAX_COMPLEX_COMPOUNDS || !growComplexTable(complexBytes_ + len)) return -1;
    uint8_t* table = complexHeap_.get();
    std::memmove(table + compoundsEnd + len, table + compoundsEnd, complexBytes_ - compoundsEnd);
    std::memcpy(table + compoundsEnd, bytes, len);
    const auto compoundBytes = static_cast<uint16_t>(compoundsEnd + len - COMPLEX_HEADER_BYTES);
    std::memcpy(table + 2, &compoundBytes, sizeof(compoundBytes));
    complexBytes_ = static_cast<uint16_t>(complexBytes_ + len);
    return table[0]++;
  };
  for (size_t i = 0; i < count; ++i) {
    const int index = intern(compounds[i]);
    if (index < 0) return false;
    steps[i] = static_cast<uint8_t>(steps[i] | index);
  }

  const size_t ruleLen = COMPLEX_RULE_HEADER_BYTES + count + styleLen;
  if (!growComplexTable(complexBytes_ + ruleLen)) return false;
  uint8_t* table = complexHeap_.get();
  uint8_t* rule = table + complexBytes_;
  const auto packed = static_cast<uint16_t>(specificity);
  std::memcpy(rule, &order, sizeof(order));
  std::memcpy(rule + 2, &packed, sizeof(packed));
  rule[4] = static_cast<uint8_t>(count | (firstLetter ? RULE_FIRST_LETTER : 0));
  rule[5] = static_cast<uint8_t>(styleLen);
  std::memcpy(rule + COMPLEX_RULE_HEADER_BYTES, steps, count);
  std::memcpy(rule + COMPLEX_RULE_HEADER_BYTES + count, styleBytes, styleLen);
  complexBytes_ = static_cast<uint16_t>(complexBytes_ + ruleLen);
  ++table[1];
  // A compound with an id anywhere in the selector: the element's own id may matter, or an
  // ancestor's -- either way the caller must not share one style between elements by tag|class.
  for (size_t i = 0; i < count; ++i) {
    if (compounds[i].flags & COMPOUND_HAS_ID) hasIdSelectors_ = true;
  }
  return true;
}

uint64_t CssParser::matchCompounds(const uint32_t tagHash, const uint32_t* idHash, const uint32_t* classHashes,
                                   const size_t classCount) const {
  const uint8_t* table = complexTable();
  if (table == nullptr) return 0;
  // Which compounds the element matches: every part a compound names must be the element's.
  uint64_t matched = 0;
  const uint8_t* p = table + COMPLEX_HEADER_BYTES;
  for (uint8_t i = 0; i < table[0]; ++i) {
    const uint8_t flags = *p++;
    bool match = true;
    uint32_t name = 0;
    if (flags & COMPOUND_HAS_TAG) {
      std::memcpy(&name, p, 4);
      p += 4;
      match = name == tagHash;
    }
    if (flags & COMPOUND_HAS_ID) {
      std::memcpy(&name, p, 4);
      p += 4;
      match = match && idHash != nullptr && name == *idHash;
    }
    for (uint8_t c = 0; c < (flags & COMPOUND_CLASS_COUNT); ++c) {
      std::memcpy(&name, p, 4);
      p += 4;
      match = match && std::find(classHashes, classHashes + classCount, name) != classHashes + classCount;
    }
    if (match) matched |= uint64_t{1} << i;
  }
  return matched;
}

uint64_t CssParser::compoundMask(const std::string& tagName, const std::string& classAttr,
                                 const std::string& idAttr) const {
  if (complexBytes_ == 0) return 0;
  uint32_t classHashes[MAX_ELEMENT_CLASSES];
  size_t classCount = 0;
  std::string token;
  forEachClassToken(classAttr, token, [&](const std::string& cls) {
    if (classCount < MAX_ELEMENT_CLASSES) classHashes[classCount++] = selectorHash(cls);
  });
  const uint32_t idHash = fnv1a32(idAttr);
  return matchCompounds(fnv1a32Lower(tagName), idAttr.empty() ? nullptr : &idHash, classHashes, classCount);
}

void CssParser::applyComplexRules(const uint64_t self, const Ancestry* ancestry, Cascade& cascade,
                                  bool* dependsOnAncestors, const bool firstLetter) const {
  const uint8_t* table = complexTable();
  if (table == nullptr || self == 0) return;
  const uint8_t* p = table + COMPLEX_HEADER_BYTES + readU16(table + 2);
  for (uint8_t r = 0; r < table[1]; ++r) {
    const uint8_t steps = p[4] & RULE_STEP_COUNT;
    const uint8_t styleLen = p[5];
    const uint8_t* chain = p + COMPLEX_RULE_HEADER_BYTES;
    if (((p[4] & RULE_FIRST_LETTER) != 0) == firstLetter && ((self >> (chain[0] & STEP_COMPOUND)) & 1u)) {
      // A rule with ancestor steps makes the result depend on where the element stands, matched
      // or not: the caller must not reuse it for another element with the same tag and class.
      if (steps > 1 && dependsOnAncestors != nullptr) *dependsOnAncestors = true;
      if (steps == 1 || (ancestry != nullptr && ancestry->masks != nullptr &&
                         chainMatches(chain, steps, ancestry->masks, ancestry->depth))) {
        CssStyle style;
        decompressStyle(chain + steps, style);
        cascade.apply(style, readU16(p + 2), readU16(p));
      }
    }
    p += COMPLEX_RULE_HEADER_BYTES + steps + styleLen;
  }
}

// Style resolution

size_t CssParser::resolveHeapFloor() const { return leanResolve_ ? LEAN_MIN_FREE_HEAP_FOR_CSS : MIN_FREE_HEAP_FOR_CSS; }

CssStyle CssParser::resolveStyle(const std::string& tagName, const std::string& classAttr, const std::string& idAttr,
                                 const Ancestry* ancestry, bool* dependsOnAncestors) const {
  return resolve(tagName, classAttr, idAttr, ancestry, dependsOnAncestors, {});
}

CssStyle CssParser::resolveFirstLetterStyle(const std::string& tagName, const std::string& classAttr,
                                            const std::string& idAttr, const Ancestry* ancestry) const {
  if (!hasFirstLetterRules_) return CssStyle{};
  return resolve(tagName, classAttr, idAttr, ancestry, nullptr, kFirstLetterPseudo);
}

CssStyle CssParser::resolve(const std::string& tagName, const std::string& classAttr, const std::string& idAttr,
                            const Ancestry* ancestry, bool* dependsOnAncestors, const std::string_view pseudo) const {
  if (dependsOnAncestors != nullptr) *dependsOnAncestors = false;
  static bool lowHeapWarningLogged = false;
  resolveStats_.resolveCalls++;
  const uint32_t freeHeap = ESP.getFreeHeap();
  // Lean/arena builds keep the resolver's footprint off the heap (index in arena, hot cache
  // disabled), so they stay correct at the lower LEAN_MIN_FREE_HEAP_FOR_CSS floor. RESIDENT
  // lookups ignore lowHeapMode entirely inside lookupRules — they touch no SD.
  const bool lowHeapMode = freeHeap < resolveHeapFloor();
  if (lowHeapMode) {
    if (!lowHeapWarningLogged) {
      lowHeapWarningLogged = true;
      // Report the floor that ACTUALLY applied, and whether the skip can cost anything. The
      // old message hardcoded MIN_FREE_HEAP_FOR_CSS even in lean mode, so a 960-byte dip under
      // the 24 KB lean floor read as "17 KB below 40960" — which misdiagnosed this exact bug
      // once already. Resident rulesets serve every lookup from the arena, so a skip there is
      // harmless: say so rather than warning about missing styles that cannot happen.
      LOG_DBG("CSS", "Low heap (%u bytes) below %s floor (%u), skipping disk CSS lookups (%s)", freeHeap,
              leanResolve_ ? "LEAN" : "full", static_cast<unsigned>(resolveHeapFloor()),
              isArenaResident() ? "harmless: ruleset is arena-resident" : "styles may be missing");
    }
    // Nothing is missed where there is nothing to look up: no rules cache, or one of a book without rules (every text
    // file). Counted, it had the reader lay such a chapter out again. Rules that are only not loaded are missed.
    const bool noRules = cacheMissing_ || (cacheIndexLoaded_ && own_.count + late_.count == 0);
    if (!noRules) resolveStats_.lowHeapSkips++;
  }
  // Every matching rule is merged in ranked by specificity, then stylesheet order, so the
  // lookups below may run in any order (Cascade, CssStyle::applyOver). The fixed sequence they
  // used to be applied in interleaved .a and p.a per class, which let a plain `.b` beat `p.a`
  // and made the class attribute's order, not the stylesheet's, settle ties between classes.
  // Based on crosspoint-reader PR #3891 (Justin Mitchell, @itsthisjustin), which sorts the matches
  // by specificity and source order; reworked to rank each property instead, so no match list
  // (and no style per match) has to be held while the index is read from disk.
  Cascade cascade(*this);
  std::string pseudoKey;  // the key with the pseudo-element, only for a ::first-letter lookup
  const auto lookup = [&](const std::string& selector, const uint32_t specificity) {
    const std::string* key = &selector;
    if (!pseudo.empty()) {
      pseudoKey.assign(selector);
      pseudoKey.append(pseudo);
      key = &pseudoKey;
    }
    if (lookupRules(*key, specificity, cascade, !lowHeapMode) && lowHeapMode) {
      resolveStats_.lowHeapRescuedHits++;
    }
  };
  const std::string tag = normalized(tagName);

  lookup(tag, SPECIFICITY_TAG);

  // The element's class names, hashed for the complex rules when the sheet has any and the caller
  // has not matched the element against them already (Ancestry::self).
  const bool complexRules = complexBytes_ > 0;
  const bool hashClasses = complexRules && ancestry == nullptr;
  uint32_t classHashes[MAX_ELEMENT_CLASSES];
  size_t classCount = 0;

  if (!classAttr.empty()) {
    std::string classToken;
    std::string classKey;
    classKey.reserve(32);
    std::string combinedKey;
    combinedKey.reserve(tag.size() + 1 + 32);

    forEachClassToken(classAttr, classToken, [&](const std::string& cls) {
      classKey.clear();
      classKey.push_back('.');
      classKey.append(cls);
      lookup(classKey, SPECIFICITY_CLASS);

      combinedKey.clear();
      combinedKey.append(tag);
      combinedKey.push_back('.');
      combinedKey.append(cls);
      lookup(combinedKey, SPECIFICITY_CLASS + SPECIFICITY_TAG);

      if (hashClasses && classCount < MAX_ELEMENT_CLASSES) classHashes[classCount++] = selectorHash(cls);
    });
  }

  // Skipped outright when the sheet has no id selector at all, which is the common case: both
  // lookups below would build a key, hash it, probe the index and come back empty, twice per
  // id-bearing element. On a converted endnotes chapter with one generated id per note that was
  // ~700 guaranteed misses per chapter.
  if (!idAttr.empty() && hasIdSelectors_) {
    std::string idKey;
    idKey.reserve(1 + idAttr.size());
    idKey.push_back('#');
    idKey.append(idAttr);
    lookup(idKey, SPECIFICITY_ID);

    std::string tagIdKey;
    tagIdKey.reserve(tag.size() + idKey.size());
    tagIdKey.append(tag);
    tagIdKey.append(idKey);
    lookup(tagIdKey, SPECIFICITY_ID + SPECIFICITY_TAG);
  }

  if (complexRules) {
    const uint32_t idHash = fnv1a32(idAttr);
    const uint64_t self = ancestry != nullptr ? ancestry->self
                                              : matchCompounds(selectorHash(tag), idAttr.empty() ? nullptr : &idHash,
                                                               classHashes, classCount);
    applyComplexRules(self, ancestry, cascade, dependsOnAncestors, /*firstLetter=*/!pseudo.empty());
  }

  if (!cascade.result.anyDefined()) {
    resolveStats_.misses++;
  }

  return cascade.result;
}

// Inline style parsing (static - doesn't need rule database)

CssStyle CssParser::parseInlineStyle(const std::string& styleValue) { return parseDeclarations(styleValue); }

// Cache serialization

bool CssParser::hasCache() const { return Storage.exists((cachePath + rulesCache).c_str()); }

bool CssParser::cacheIsCurrent() const {
  return !cachePath.empty() && cache_version::isCurrent(cachePath + rulesCache, CSS_CACHE_VERSION);
}

void CssParser::deleteCache() const {
  if (hasCache()) Storage.remove((cachePath + rulesCache).c_str());
  const std::string backgrounds = cachePath + backgroundImagesFile;
  if (Storage.exists(backgrounds.c_str())) Storage.remove(backgrounds.c_str());
  const std::string fonts = cachePath + fontFacesFile;
  if (Storage.exists(fonts.c_str())) Storage.remove(fonts.c_str());
}

CssParser::BackgroundDeclaration CssParser::parseBackground(const std::string_view declarations) {
  BackgroundDeclaration result;

  std::string_view name;
  std::string_view value;
  for (std::string_view rest = declarations; nextDeclaration(rest, name, value);) {
    const bool image = equalsIgnoreCase(name, "background-image");
    const bool shorthand = equalsIgnoreCase(name, "background");
    if (equalsIgnoreCase(name, "background-repeat") || shorthand) {
      if (findIgnoreCase(value, "no-repeat") != std::string_view::npos) result.noRepeat = true;
    }
    if (!image && !shorthand) continue;
    // A colour, `none` or a gradient replaces the picture as much as a new url does.
    result.declared = true;
    result.url.clear();
    const size_t open = findIgnoreCase(value, "url(");
    if (open == std::string_view::npos) continue;
    const size_t close = value.find(')', open + 4);
    if (close == std::string_view::npos) continue;
    std::string_view url = trimCss(value.substr(open + 4, close - open - 4));
    if (url.size() >= 2 && (url.front() == '"' || url.front() == '\'') && url.back() == url.front()) {
      url = url.substr(1, url.size() - 2);
    }
    // Inline data and remote pictures are not in the book.
    if (url.empty() || findIgnoreCase(url, "data:") == 0 || url.find("://") != std::string_view::npos) continue;
    while (!url.empty() && url.front() == '/') url.remove_prefix(1);
    result.url.assign(url);
  }
  return result;
}

// --- @font-face ---
// Based on crosspoint-reader PR #3934 (Justin Mitchell, @itsthisjustin): parseFontFace and the
// face list's side file. Reworked for this parser: the name and weight are kept for the book font
// extraction, and the src entry is ranked rather than taken first-usable.

uint32_t CssParser::fontFamilyHash(const std::string_view name) {
  // FNV-1a over the name lowercased, quotes and outer whitespace gone and inner runs of whitespace
  // as one space: what normalizedInto() leaves of a font-family value.
  const std::string_view v = unquoteCss(name);
  uint32_t h = 2166136261u;
  bool space = false;
  for (const char c : v) {
    if (isCssWhitespace(c)) {
      space = true;
      continue;
    }
    if (space) {
      h = (h ^ static_cast<uint8_t>(' ')) * 16777619u;
      space = false;
    }
    h = (h ^ static_cast<uint8_t>(std::tolower(static_cast<unsigned char>(c)))) * 16777619u;
  }
  h = CssFontFamily::identity(h);  // the low bits carry a generic family (CssFontFamily)
  return h != 0 ? h : CssFontFamily::kGenericMask + 1;
}

void CssParser::parseFontFace(const std::string_view declarations) {
  std::string_view family;
  std::string_view src;
  uint16_t weight = 400;
  bool italic = false;
  std::string_view prop;
  std::string_view value;
  for (std::string_view rest = declarations; nextDeclaration(rest, prop, value);) {
    value = stripTrailingImportant(value);
    if (equalsIgnoreCase(prop, "font-family")) {
      family = unquoteCss(value);
    } else if (equalsIgnoreCase(prop, "src")) {
      src = value;
    } else if (equalsIgnoreCase(prop, "font-style")) {
      italic = !equalsIgnoreCase(value, "normal");
    } else if (equalsIgnoreCase(prop, "font-weight")) {
      uint16_t number = 0;  // a number up to 999, else 0
      for (const char c : value.substr(0, 3)) number = c >= '0' && c <= '9' ? number * 10 + (c - '0') : 0;
      weight = findIgnoreCase(value, "bold") != std::string_view::npos ? 700 : number != 0 ? number : 400;
    }
  }
  if (family.empty() || family.size() > MAX_FONT_FACE_TEXT || fontFaceCount_ >= MAX_FONT_FACES) return;

  // src: a comma-separated list of url(...) [format(...)] and local(...). Rank each url by what
  // the reader can draw: 0 TrueType, 1 OpenType (TrueType or CFF outlines), 2 anything else; WOFF2,
  // SVG and EOT never, nor fonts that are not in the book. The first kind whose extension or
  // format() matches decides, the refused kinds first.
  struct Kind {
    const char* ext;
    const char* format;
    int rank;  // -1: refused
  };
  static constexpr Kind KINDS[] = {
      {"woff2", "woff2", -1}, {"svg", "svg", -1},     {"eot", "embedded-opentype", -1},
      {"ttf", "truetype", 0}, {"otf", "opentype", 1},
  };
  int bestRank = 3;
  std::string_view best;
  for (size_t at = 0; (at = findIgnoreCase(src, "url(")) != std::string_view::npos;) {
    const size_t close = src.find(')', at);
    if (close == std::string_view::npos) break;
    std::string_view url = unquoteCss(src.substr(at + 4, close - at - 4));
    url = url.substr(0, url.find_first_of("?#"));  // `font.eot?#iefix`: not part of the path
    src.remove_prefix(close);
    const std::string_view format = src.substr(0, src.find(','));  // ") format('woff2')"
    const size_t dot = url.find_last_of('.');
    if (dot == std::string_view::npos || dot + 1 == url.size() || findIgnoreCase(url, "data:") == 0 ||
        url.find("://") != std::string_view::npos) {
      continue;
    }
    const std::string_view ext = url.substr(dot + 1);
    int rank = 2;
    for (const Kind& kind : KINDS) {
      if (equalsIgnoreCase(ext, kind.ext) || findIgnoreCase(format, kind.format) != std::string_view::npos) {
        rank = kind.rank;
        break;
      }
    }
    if (rank >= 0 && rank < bestRank) {
      bestRank = rank;
      best = url;
    }
  }
  const std::string folder = sheetFolderAddress();
  const size_t hrefLen = folder.size() + best.size();
  if (best.empty() || hrefLen > MAX_FONT_FACE_TEXT) return;
  const char head[] = {static_cast<char>(weight), static_cast<char>(weight >> 8), static_cast<char>(italic),
                       static_cast<char>(family.size())};
  fontFaces_.append(head, sizeof(head));
  fontFaces_.append(family.data(), family.size());
  fontFaces_ += static_cast<char>(hrefLen);
  fontFaces_ += folder;
  fontFaces_.append(best.data(), best.size());
  ++fontFaceCount_;
}

void CssParser::saveFontFaces() const {
  const std::string file = cachePath + fontFacesFile;
  if (fontFaces_.empty()) {
    if (Storage.exists(file.c_str())) Storage.remove(file.c_str());
    return;
  }
  FsFile out;
  if (!Storage.openFileForWrite("CSS", file, out)) return;
  out.write(CSS_CACHE_VERSION);
  out.write(reinterpret_cast<const uint8_t*>(fontFaces_.data()), fontFaces_.size());
  out.close();
}

bool CssParser::loadFontFaces(const std::string& cachePath, std::string& records, bool* stale) {
  const std::string file = cachePath + fontFacesFile;
  constexpr size_t MAX_FILE = 1 + MAX_FONT_FACES * (5 + 2 * MAX_FONT_FACE_TEXT);
  if (stale) *stale = false;
  // Checked first: the file is absent for almost every book, and a failed open logs.
  if (!Storage.exists(file.c_str()) || !Storage.readFileToString("CSS", file, MAX_FILE, records) || records.empty()) {
    records.clear();
    return false;
  }
  if (records[0] != static_cast<char>(CSS_CACHE_VERSION)) {
    records.clear();
    if (stale) *stale = true;
    return false;
  }
  records.erase(0, 1);
  return !records.empty();
}

bool CssParser::nextFontFace(std::string_view& records, FontFace& face) {
  const auto* p = reinterpret_cast<const uint8_t*>(records.data());
  // weight(2) italic(1) nameLen(1) name hrefLen(1) href
  const size_t hrefAt = records.size() >= 5 ? 5 + p[3] : records.size() + 1;
  if (records.size() < hrefAt || records.size() < hrefAt + p[hrefAt - 1]) return false;
  face.weight = static_cast<uint16_t>(p[0] | p[1] << 8);
  face.italic = p[2] != 0;
  face.name = std::string_view(records.data() + 4, p[3]);
  face.href = std::string_view(records.data() + hrefAt, p[hrefAt - 1]);
  face.family = fontFamilyHash(face.name);
  records.remove_prefix(hrefAt + face.href.size());
  return true;
}

std::string CssParser::sheetFolderAddress() const {
  std::string address;
  address.reserve(stylesheetDir_.size());
  for (const char c : stylesheetDir_) {
    if (c == '%') {
      address += "%25";
    } else {
      address += c;
    }
  }
  return address;
}

void CssParser::setStylesheetPath(const std::string& sheetPathInEpub, const SheetPlace* const place) {
  const size_t slash = sheetPathInEpub.rfind('/');
  stylesheetDir_ = slash == std::string::npos ? std::string() : sheetPathInEpub.substr(0, slash + 1);
  if (place != nullptr) {
    resumeRuleOrder_ = nextRuleOrder_;
    nextRuleOrder_ = place->firstOrder;
    lastRuleOrder_ = place->endOrder - 1;
    currentSheet_ = place->sheet;
    if (lateSheets_ == 0) firstLateRule_ = static_cast<uint16_t>(stagedRules_.size());
    lateSheets_ |= uint64_t{1} << place->sheet;
    --placesToRead_;
  } else {
    beginSheetRange(sheetPathHash(sheetPathInEpub));
  }
  sheetFirstOrder_ = nextRuleOrder_;
  sheetFirstRule_ = static_cast<uint16_t>(stagedRules_.size());
}

CssParser::SheetPlace CssParser::keepPlaceForStylesheet(const std::string& sheetPathInEpub) {
  beginSheetRange(sheetPathHash(sheetPathInEpub));
  ++placesToRead_;
  SheetPlace place;
  // The last orders tie, as nextRuleOrder_ says, and then there is no table of the sheets either (writeSheetTable).
  place.firstOrder = std::min<uint16_t>(nextRuleOrder_, UINT16_MAX - KEPT_ORDERS);
  nextRuleOrder_ = place.firstOrder + KEPT_ORDERS;
  place.endOrder = nextRuleOrder_;
  place.sheet = currentSheet_;
  return place;
}

// --- The sheet table (see CssParser.h, sheetRanges) ---

namespace {

// Makes room in a sheet-table array for one more entry, doubling it up to `max`; false when the heap has no block.
template <typename T>
bool growSheetArray(std::unique_ptr<T[]>& array, uint8_t& capacity, const uint8_t count, const size_t max) {
  if (count < capacity) return true;
  const size_t grown = std::min<size_t>(max, capacity > 0 ? capacity * 2u : 4u);
#ifdef CSS_SHEET_TABLE_FAULT_INJECTION
  std::unique_ptr<T[]> bigger = cssSheetTableFaults().refuseCompile ? nullptr : makeUniqueNoThrow<T[]>(grown);
#else
  auto bigger = makeUniqueNoThrow<T[]>(grown);
#endif
  if (!bigger) {
    LOG_ERR("CSS", "No heap for %u bytes of the sheet table", static_cast<unsigned>(grown * sizeof(T)));
    return false;
  }
  std::copy(array.get(), array.get() + count, bigger.get());
  array = std::move(bigger);
  capacity = static_cast<uint8_t>(grown);
  return true;
}

}  // namespace

uint32_t CssParser::sheetPathHash(const std::string_view pathInEpub) {
  const uint32_t h = fnv1a32(pathInEpub);
  return h != kFoldedSheets ? h : kFoldedSheets + 1;
}

bool CssParser::resolveStylesheetHref(const std::string_view baseDir, std::string_view href, std::string& out) {
  out.clear();
  href = trimCss(href);
  href = href.substr(0, href.find_first_of("?#"));
  if (href.empty() || findIgnoreCase(href, "data:") == 0 || href.find("://") != std::string_view::npos ||
      href.substr(0, 2) == "//") {
    return false;
  }
  const bool fromRoot = href.front() == '/';
  while (!href.empty() && href.front() == '/') href.remove_prefix(1);
  out = FsHelpers::bookPathOf(fromRoot ? std::string_view{} : baseDir, href);
  return !out.empty();
}

void CssParser::beginSheetRange(const uint32_t pathHash) {
  if (sheetTableDropped_) return;
  if (sheetCount_ > 0) sheetRanges_[sheetCount_ - 1].endOrder = nextRuleOrder_;
  if (sheetCount_ == MAX_SHEETS) {
    // The 65th sheet: the last range takes it in, and every sheet after it, and with no one path it becomes a range
    // for every chapter. Its end is where the compile ends.
    if (sheetRanges_[MAX_SHEETS - 1].pathHash != kFoldedSheets) {
      LOG_INF("CSS", "More than %zu stylesheets: those from the %zuth on apply to every chapter", MAX_SHEETS,
              MAX_SHEETS);
      sheetRanges_[MAX_SHEETS - 1].pathHash = kFoldedSheets;
    }
    currentSheet_ = MAX_SHEETS - 1;
    return;
  }
  if (!growSheetArray(sheetRanges_, sheetCapacity_, sheetCount_, MAX_SHEETS)) {
    loseSheetTableToHeap();
    return;
  }
  currentSheet_ = sheetCount_;
  sheetRanges_[sheetCount_++] = SheetRange{pathHash, nextRuleOrder_, nextRuleOrder_};
}

bool CssParser::noteImport(const std::string_view prelude) {
  if (sheetTableDropped_ || sheetCount_ == 0) return true;  // no sheet named (setStylesheetPath): nothing imports it
  constexpr std::string_view kImport = "import";
  std::string_view rest = trimCss(prelude);
  if (equalsIgnoreCase(rest.substr(0, 9), "namespace")) return false;
  if (rest.size() <= kImport.size() || !equalsIgnoreCase(rest.substr(0, kImport.size()), kImport)) return true;
  rest.remove_prefix(kImport.size());
  if (!isCssWhitespace(rest.front()) && rest.front() != '"' && rest.front() != '\'')
    return true;  // @imports, @import-x
  rest = trimCss(rest);
  // `url(x.css)`, `url("x.css")` or a string; a media list after it is not read (every @media block is skipped, but
  // a sheet imported for print applied before v36 too).
  std::string_view href;
  if (rest.size() > 4 && equalsIgnoreCase(rest.substr(0, 4), "url(")) {
    const size_t close = rest.find(')');
    if (close == std::string_view::npos) return true;
    href = unquoteCss(rest.substr(4, close - 4));
  } else if (!rest.empty() && (rest.front() == '"' || rest.front() == '\'')) {
    const size_t close = rest.find(rest.front(), 1);
    if (close == std::string_view::npos) return true;
    href = rest.substr(1, close - 1);
  } else {
    return true;
  }
  std::string path;
  if (!resolveStylesheetHref(stylesheetDir_, href, path)) return true;
  const SheetImport edge{sheetPathHash(path), currentSheet_};
  for (uint8_t i = 0; i < importCount_; ++i) {
    if (sheetImports_[i].importer == edge.importer && sheetImports_[i].importedHash == edge.importedHash) return true;
  }
  if (importCount_ == MAX_SHEET_IMPORTS) {
    dropSheetTable("too many @import rules");
    return true;
  }
  if (!growSheetArray(sheetImports_, importCapacity_, importCount_, MAX_SHEET_IMPORTS)) {
    loseSheetTableToHeap();
    return true;
  }
  sheetImports_[importCount_++] = edge;
  return true;
}

void CssParser::dropSheetTable([[maybe_unused]] const char* const why) {
  LOG_ERR("CSS", "No sheet table for this book (%s): every stylesheet will apply to every chapter", why);
  freeSheetTable();
  sheetTableDropped_ = true;
}

void CssParser::loseSheetTableToHeap() {
  // Not written empty: an empty table loads as valid, and the book would resolve every chapter against every sheet
  // for as long as its cache lasts. Epub::parseCssFiles keeps no cache instead (sheetTableLostToHeap).
  sheetTableLostToHeap_ = true;
  dropSheetTable("no heap");
}

void CssParser::freeSheetTable() const {
  sheetRanges_.reset();
  sheetImports_.reset();
  sheetCount_ = 0;
  sheetCapacity_ = 0;
  importCount_ = 0;
  importCapacity_ = 0;
  sheetTableRefused_ = false;  // a load sets it again
}

bool CssParser::writeSheetTable(serialization::BufferedFileWriter& out) const {
  // Orders that ran out tie from the last one on, across sheets: no range can tell those rules apart.
  const bool saturated = nextRuleOrder_ == UINT16_MAX && sheetCount_ > 0;
  if (saturated) {
    LOG_ERR("CSS", "Rule orders ran out: no sheet table, every stylesheet will apply to every chapter");
  }
  const uint8_t sheets = saturated ? 0 : sheetCount_;
  const uint8_t imports = saturated ? 0 : importCount_;
  bool ok = out.writePod(sheets) && out.writePod(imports);
  for (uint8_t i = 0; i < sheets; ++i) {
    const SheetRange& range = sheetRanges_[i];
    const uint16_t end = i + 1 < sheets ? sheetRanges_[i + 1].firstOrder : nextRuleOrder_;
    uint8_t record[SHEET_RANGE_BYTES];
    std::memcpy(record, &range.pathHash, 4);
    std::memcpy(record + 4, &range.firstOrder, 2);
    std::memcpy(record + 6, &end, 2);
    ok = ok && out.write(record, sizeof(record));
  }
  for (uint8_t i = 0; i < imports; ++i) {
    uint8_t record[SHEET_IMPORT_BYTES];
    record[0] = sheetImports_[i].importer;
    std::memcpy(record + 1, &sheetImports_[i].importedHash, 4);
    ok = ok && out.write(record, sizeof(record));
  }
  const auto tableBytes =
      static_cast<uint16_t>(SHEET_TABLE_HEADER_BYTES + sheets * SHEET_RANGE_BYTES + imports * SHEET_IMPORT_BYTES);
  return ok && out.writePod(tableBytes);
}

CssParser::SheetTableLoad CssParser::loadSheetTable(FsFile& file, const size_t floor) const {
  const size_t size = file.size();
  uint16_t tableBytes = 0;
  uint8_t counts[SHEET_TABLE_HEADER_BYTES] = {};
  // Every read below is inside the file, so one that comes back short is the card's doing.
  if (size < floor + SHEET_TABLE_HEADER_BYTES + sizeof(tableBytes)) return SheetTableLoad::Damaged;
  if (!file.seek(size - sizeof(tableBytes)) || file.read(&tableBytes, sizeof(tableBytes)) != sizeof(tableBytes)) {
    return SheetTableLoad::Unread;
  }
  if (tableBytes < SHEET_TABLE_HEADER_BYTES || tableBytes > size - sizeof(tableBytes) - floor) {
    return SheetTableLoad::Damaged;
  }
  if (!file.seek(size - sizeof(tableBytes) - tableBytes) || file.read(counts, sizeof(counts)) != sizeof(counts)) {
    return SheetTableLoad::Unread;
  }
  if (counts[0] > MAX_SHEETS || counts[1] > MAX_SHEET_IMPORTS ||
      tableBytes != SHEET_TABLE_HEADER_BYTES + counts[0] * SHEET_RANGE_BYTES + counts[1] * SHEET_IMPORT_BYTES) {
    return SheetTableLoad::Damaged;
  }
  // 8 B a sheet and an import, 16 B to 1.5 KB, on the heap: a build's lent region has no room to spare for a block that
  // lives the whole build (see sheetRanges_).
  bool refused = false;
#ifdef CSS_SHEET_TABLE_FAULT_INJECTION
  if (CssSheetTableFaults& faults = cssSheetTableFaults();
      faults.refuseLoads != 0 && (counts[0] > 0 || counts[1] > 0)) {
    if (faults.refuseLoads > 0) --faults.refuseLoads;
    refused = true;
  }
#endif
  if (!refused && counts[0] > 0) sheetRanges_ = makeUniqueNoThrow<SheetRange[]>(counts[0]);
  if (!refused && counts[1] > 0) sheetImports_ = makeUniqueNoThrow<SheetImport[]>(counts[1]);
  SheetRange* const ranges = sheetRanges_.get();
  SheetImport* const imports = sheetImports_.get();
  if (refused || (counts[0] > 0 && ranges == nullptr) || (counts[1] > 0 && imports == nullptr)) {
    LOG_ERR("CSS", "No heap for %u bytes of the sheet table", static_cast<unsigned>(tableBytes));
    freeSheetTable();
    // With one sheet or none every chapter resolves alike (Section::scopeStylesheets): nothing is lost then.
    sheetTableRefused_ = counts[0] >= 2;
    return SheetTableLoad::NoMemory;
  }
  // The ranges in one read, as they are stored (writeSheetTable: the struct's own layout); the imports, which a book
  // has a few of, a record at a time.
  static_assert(sizeof(SheetRange) == SHEET_RANGE_BYTES && offsetof(SheetRange, firstOrder) == 4 &&
                    offsetof(SheetRange, endOrder) == 6,
                "a sheet range is read as it is stored");
  const size_t rangeBytes = counts[0] * SHEET_RANGE_BYTES;
  bool read = rangeBytes == 0 || file.read(ranges, rangeBytes) == static_cast<int>(rangeBytes);
  bool sound = true;
  for (uint8_t i = 0; read && sound && i < counts[0]; ++i) {
    // The ranges follow one another without a gap, as the orders ran.
    sound = ranges[i].firstOrder <= ranges[i].endOrder && (i == 0 || ranges[i].firstOrder == ranges[i - 1].endOrder);
  }
  for (uint8_t i = 0; read && sound && i < counts[1]; ++i) {
    uint8_t record[SHEET_IMPORT_BYTES] = {};
    read = file.read(record, sizeof(record)) == static_cast<int>(sizeof(record));
    sound = record[0] < counts[0];
    imports[i].importer = record[0];
    std::memcpy(&imports[i].importedHash, record + 1, 4);
  }
  if (!read || !sound) {
    freeSheetTable();
    return read ? SheetTableLoad::Damaged : SheetTableLoad::Unread;
  }
  sheetCount_ = sheetCapacity_ = counts[0];
  importCount_ = importCapacity_ = counts[1];
  sheetTableRefused_ = false;  // loaded on a retry (retrySheetTable)
  return SheetTableLoad::Loaded;
}

bool CssParser::sheetApplies(const uint16_t order) const {
  const std::span<const SheetRange> ranges = sheetRanges();
  // The rule's sheet is the last whose range starts at or before its order: an empty range starts where the next one
  // does. With no table (it went with the index, and has not come back) nothing is scoped.
  const auto after = std::upper_bound(ranges.begin(), ranges.end(), order,
                                      [](const uint16_t o, const SheetRange& range) { return o < range.firstOrder; });
  if (after == ranges.begin()) return true;
  return ((scopedSheets_ >> (after - ranges.begin() - 1)) & 1u) != 0;
}

uint64_t CssParser::sheetsOf(const uint32_t pathHash) const {
  const std::span<const SheetRange> ranges = sheetRanges();
  uint64_t sheets = 0;
  for (size_t i = 0; i < ranges.size(); ++i) {
    if (ranges[i].pathHash == pathHash) sheets |= uint64_t{1} << i;
  }
  return sheets;
}

void CssParser::addLink(void* const context, const std::string_view rel, const std::string_view href,
                        const bool whole) {
  SheetLinks& links = *static_cast<SheetLinks*>(context);
  if (!whole) {
    links.unknown = true;
    return;
  }
  std::string path;
  if (findIgnoreCase(rel, "stylesheet") == std::string_view::npos ||
      !resolveStylesheetHref(links.baseDir, href, path)) {
    return;  // no stylesheet, or nothing in the book
  }
  const uint64_t sheets = links.css->sheetsOf(sheetPathHash(path));
  links.unknown = links.unknown || sheets == 0;
  links.sheets |= sheets;
}

uint8_t CssParser::scopeToSheets(const SheetLinks& links) {
  scopedSheets_ = 0;
  const std::span<const SheetRange> ranges = sheetRanges();
  if (links.unknown || links.sheets == 0 || ranges.empty()) return 0;
  uint64_t scope = links.sheets;
  // What the sheets in scope import, and what those import, until an import adds none.
  for (bool grew = true; grew;) {
    grew = false;
    for (const SheetImport& edge : sheetImports()) {
      if (((scope >> edge.importer) & 1u) == 0) continue;
      const uint64_t imported = sheetsOf(edge.importedHash);
      if (imported == 0) return 0;  // an import the book does not have
      grew = grew || (scope & imported) != imported;
      scope |= imported;
    }
  }
  if (ranges.back().pathHash == kFoldedSheets) scope |= uint64_t{1} << (ranges.size() - 1);
  const uint64_t every = ranges.size() == 64 ? ~uint64_t{0} : (uint64_t{1} << ranges.size()) - 1;
  if (scope == every) return 0;  // resolves as an unscoped chapter does, without the test per rule
  scopedSheets_ = scope;
  uint8_t count = 0;
  for (; scope != 0; scope &= scope - 1) ++count;
  return count;
}

void CssParser::recordBackgroundImage(const std::string_view selectorGroup, const std::string& path) {
  std::string key;
  size_t partStart = 0;
  for (size_t i = 0; i <= selectorGroup.size(); ++i) {
    if (i != selectorGroup.size() && selectorGroup[i] != ',') continue;
    normalizedSelectorInto(selectorGroup.substr(partStart, i - partStart), key);
    partStart = i + 1;
    if (key.empty() || key.size() > MAX_SELECTOR_LENGTH || !isSelectorUsableByResolver(key)) continue;
    auto existing = std::find_if(backgroundImages_.begin(), backgroundImages_.end(),
                                 [&](const BackgroundImageRule& r) { return r.selector == key; });
    // The later rule wins, a `none` included, and takes the later place: the list is kept in
    // stylesheet order, which settles ties between selectors in backgroundImageFor. The later is not
    // always the one read later (SheetPlace).
    if (existing != backgroundImages_.end()) {
      if (existing->order > nextRuleOrder_) continue;
      backgroundImages_.erase(existing);
    } else if (path.empty() && placesToRead_ == 0) {
      continue;  // no rule before it has a picture, and none will come
    } else if (std::count_if(backgroundImages_.begin(), backgroundImages_.end(), [&](const BackgroundImageRule& r) {
                 return r.path.empty() == path.empty();
               }) >= static_cast<std::ptrdiff_t>(MAX_BACKGROUND_IMAGE_RULES)) {
      continue;
    }
    const auto behind = std::find_if(backgroundImages_.begin(), backgroundImages_.end(),
                                     [&](const BackgroundImageRule& r) { return r.order > nextRuleOrder_; });
    backgroundImages_.insert(behind, {key, path, nextRuleOrder_});
  }
}

void CssParser::saveBackgroundImages() const {
  const std::string file = cachePath + backgroundImagesFile;
  uint16_t count = 0;
  for (const auto& r : backgroundImages_) count += r.path.empty() ? 0 : 1;
  if (count == 0) {
    if (Storage.exists(file.c_str())) Storage.remove(file.c_str());
    return;
  }
  FsFile out;
  if (!Storage.openFileForWrite("CSS", file, out)) return;
  out.write(BACKGROUND_IMAGES_FILE_VERSION);
  out.write(reinterpret_cast<const uint8_t*>(&count), sizeof(count));
  for (const auto& r : backgroundImages_) {
    if (r.path.empty()) continue;
    for (const std::string* field : {&r.selector, &r.path}) {
      const auto len = static_cast<uint16_t>(field->size());
      out.write(reinterpret_cast<const uint8_t*>(&len), sizeof(len));
      out.write(reinterpret_cast<const uint8_t*>(field->data()), len);
    }
  }
  out.close();
  LOG_DBG("CSS", "Recorded %u background picture rule(s)", count);
}

void CssParser::loadBackgroundImages() const {
  backgroundImagesLoaded_ = true;
  backgroundImages_.clear();
  const std::string file = cachePath + backgroundImagesFile;
  // Checked first: the file is absent for almost every book, and a failed open logs.
  if (cachePath.empty() || !Storage.exists(file.c_str())) return;
  FsFile in;
  if (!Storage.openFileForRead("CSS", file, in)) return;
  uint8_t version = 0;
  uint16_t count = 0;
  if (in.read(&version, 1) != 1 || version != BACKGROUND_IMAGES_FILE_VERSION ||
      in.read(reinterpret_cast<uint8_t*>(&count), sizeof(count)) != sizeof(count)) {
    return;
  }
  count = std::min<uint16_t>(count, MAX_BACKGROUND_IMAGE_RULES);
  backgroundImages_.reserve(count);
  for (uint16_t i = 0; i < count; ++i) {
    BackgroundImageRule rule;
    for (std::string* field : {&rule.selector, &rule.path}) {
      uint16_t len = 0;
      if (in.read(reinterpret_cast<uint8_t*>(&len), sizeof(len)) != sizeof(len) || len > 512) {
        backgroundImages_.clear();
        return;
      }
      field->resize(len);
      if (len > 0 && in.read(reinterpret_cast<uint8_t*>(&(*field)[0]), len) != len) {
        backgroundImages_.clear();
        return;
      }
    }
    backgroundImages_.push_back(std::move(rule));
  }
}

const std::string* CssParser::backgroundImageFor(const std::string& tagName, const std::string& classAttr,
                                                 const std::string& idAttr) const {
  if (!backgroundImagesLoaded_) loadBackgroundImages();
  if (backgroundImages_.empty()) return nullptr;
  // resolveStyle's cascade: the most specific matching rule wins, and between equally specific
  // ones the later in the stylesheets (the list is in that order, see recordBackgroundImage).
  const BackgroundImageRule* result = nullptr;
  uint32_t resultSpecificity = 0;
  const auto consider = [&](const std::string& key, const uint32_t specificity) {
    for (const auto& r : backgroundImages_) {
      if (r.selector != key) continue;
      if (!result || specificity > resultSpecificity || (specificity == resultSpecificity && &r > result)) {
        result = &r;
        resultSpecificity = specificity;
      }
      return;
    }
  };
  const std::string tag = normalized(tagName);
  consider(tag, SPECIFICITY_TAG);
  if (!classAttr.empty()) {
    std::string token;
    std::string key;
    forEachClassToken(classAttr, token, [&](const std::string& cls) {
      key = "." + cls;
      consider(key, SPECIFICITY_CLASS);
      key = tag + "." + cls;
      consider(key, SPECIFICITY_CLASS + SPECIFICITY_TAG);
    });
  }
  if (!idAttr.empty()) {
    const std::string id = "#" + idAttr;
    consider(id, SPECIFICITY_ID);
    consider(tag + id, SPECIFICITY_ID + SPECIFICITY_TAG);
  }
  return (result && !result->path.empty()) ? &result->path : nullptr;
}

bool CssParser::saveToCache() const {
  if (cachePath.empty()) {
    return false;
  }

  FsFile file;
  if (!Storage.openFileForWrite("CSS", cachePath + rulesCache, file)) {
    return false;
  }

  file.write(CssParser::CSS_CACHE_VERSION);
  const auto ruleCount = static_cast<uint16_t>(rulesBySelector_.size());
  file.write(reinterpret_cast<const uint8_t*>(&ruleCount), sizeof(ruleCount));
  file.write(reinterpret_cast<const uint8_t*>(&totalSelectorCandidates_), sizeof(totalSelectorCandidates_));
  file.write(reinterpret_cast<const uint8_t*>(&unsupportedSelectorSkips_), sizeof(unsupportedSelectorSkips_));
  file.write(static_cast<uint8_t>((hasIdSelectors_ ? 1 : 0) | (rulesTruncated_ ? 2 : 0) |
                                  (hasFirstLetterRules_ ? 4 : 0)));  // v17 flags byte
  writeComplexTable(file);
  // v10: index lives immediately after the header (before rule payloads).
  // Write zeroed placeholder entries now; patch with sorted data below.
  // ensureCacheIndexLoaded() reads header + index sequentially — no seek over payloads.
  std::vector<SelectorEntry> indexEntries;
  indexEntries.reserve(ruleCount);
  {
    constexpr SelectorEntry kZero{};
    for (uint16_t i = 0; i < ruleCount; ++i) {
      file.write(reinterpret_cast<const uint8_t*>(&kZero), sizeof(kZero));
    }
  }

  // Write each rule: selector string (length-prefixed) + style payload.
  // Record {hash, ruleOffset} pairs as we go so we can build the sorted index.
  for (const auto& pair : rulesBySelector_) {
    const uint32_t ruleOffset = file.position();
    writeRuleRecord(file, pair.first, pair.second.order, pair.second.style);
    indexEntries.push_back({selectorHash(pair.first), ruleOffset});
  }
  const uint32_t recordsEnd = file.position();

  // Sort and patch the index placeholder at position 11.
  sortByHash(indexEntries.data(), indexEntries.size());
  file.seek(CssParser::CSS_CACHE_HEADER_BYTES + complexBytes_);
  for (const auto& entry : indexEntries) {
    file.write(reinterpret_cast<const uint8_t*>(&entry), sizeof(entry));
  }
  // The sheet table last, as writeCompiledCache writes it.
  file.seek(recordsEnd);
  {
    uint8_t window[64];
    serialization::BufferedFileWriter tail(file, window, sizeof(window));
    writeSheetTable(tail);
    tail.flush();
  }

  LOG_DBG("CSS", "Saved %u rules to cache", ruleCount);
  file.close();
  saveBackgroundImages();
  saveFontFaces();
  return true;
}

bool CssParser::loadFromCache(const LateRules late) {
  if (cachePath.empty()) {
    return false;
  }
  lateRulesWanted_ = late == LateRules::All;

  // A build starts here: it resolves against every sheet until it is scoped (scopeToSheets).
  scopedSheets_ = 0;
  cacheMissing_ = false;
  // Drop parse-time in-memory rules and LRU caches.
  rulesBySelector_.clear();
  hotRuleCache_.clear();
  hotRuleLru_.clear();
  negativeRuleCache_.clear();
  // Arena mode: any view from a previous build points into an arena that has since been reset,
  // so force a fresh load into the current arena. Heap mode: if clearCaches() retained the disk
  // index, ensureCacheIndexLoaded() short-circuits — don't evict it here.
  // One kept without the late rules is not what a load of All asks for.
  if (indexArena_ != nullptr || (lateRulesWanted_ && late_.count < lateRuleCount_)) dropIndex();
  const bool indexKept = cacheIndexLoaded_;

  if (!ensureCacheIndexLoaded()) {
    return false;
  }
  // The kept index keeps a sheet table the heap refused with it: asked for again, so the build is scoped once the heap
  // has room. A fresh load has just asked.
  if (indexKept && sheetTableRefused_) retrySheetTable();

  LOG_DBG("CSS", "Loaded %zu rules from cache index", ruleCount());
  return true;
}

void CssParser::retrySheetTable() const {
  FsFile file;
  if (!Storage.openFileForRead("CSS", cachePath + rulesCache, file)) return;
  // Where the index loaded with it ends (ensureCacheIndexLoaded), which the table must not reach below.
  const size_t indexEnd = CSS_CACHE_HEADER_BYTES + complexBytes_ + fileRuleCount_ * sizeof(SelectorEntry);
  const SheetTableLoad load = loadSheetTable(file, indexEnd);
  file.close();
  if (load == SheetTableLoad::Loaded) {
    LOG_INF("CSS", "Sheet table loaded on a retry: chapters are scoped again");
  } else if (load != SheetTableLoad::NoMemory) {
    // It read as whole a moment ago. Unscoped, the build is not to be cached as if it were scoped.
    LOG_ERR("CSS", "Sheet table %s on a retry", load == SheetTableLoad::Damaged ? "damaged" : "not read");
    sheetTableRefused_ = true;
  }
}
