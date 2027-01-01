#pragma once

#include <cstdint>

#include "hyphenation/HyphenationCommon.h"

// Ported from crosspoint-reader PR #2892 ("fix: hyphenate focus-split words and break after visible
// hyphens", Uri Tauber), commit 25cf99b2: the two predicates below are theirs, verbatim; Boundary and the
// predicates over it, at the end, are ours.
// Upstream ParsedText stores each boundary in two bit-packed vectors. Together the bits distinguish
// ordinary word gaps, CJK-style stretchable zero-width gaps, unbreakable attachment, and
// breakable attachment after visible hyphens/dashes.
namespace TokenBoundary {

// A continuation normally forbids a line break. noSpaceBefore marks the fourth state where the
// text stays attached when unbroken but the line breaker may still stop at the boundary.
constexpr bool allowsBreak(const bool continues, const bool noSpaceBefore) { return !continues || noSpaceBefore; }

// Soft hyphens become visible only when their conditional break is taken. U+2011 exists to forbid
// a break. Every other character classified by isExplicitHyphen is a visible break opportunity.
inline bool allowsBreakAfterExplicitHyphen(const uint32_t cp) {
  constexpr uint32_t NON_BREAKING_HYPHEN_CP = 0x2011;
  return isExplicitHyphen(cp) && !isSoftHyphen(cp) && cp != NON_BREAKING_HYPHEN_CP;
}

// The dashes a line may end after. Narrower than allowsBreakAfterExplicitHyphen, which also answers for the ellipsis
// and the underscore: this is what ends a word in running Latin text. Soft hyphen is invisible (a hyphenation hint),
// non-breaking hyphen forbids breaks by definition, and minus sign is mathematical.
inline bool isBreakableDash(const uint32_t cp) {
  switch (cp) {
    case '-':
    case 0x2010:  // HYPHEN
    case 0x2012:  // FIGURE DASH
    case 0x2013:  // EN DASH
    case 0x2014:  // EM DASH
    case 0x2015:  // HORIZONTAL BAR
    case 0x2E3A:  // TWO-EM DASH
    case 0x2E3B:  // THREE-EM DASH
      return true;
    default:
      return false;
  }
}

// Closing punctuation: where no space stands before it, justification inserts none (ParsedText::stretchesGapBefore).
// Includes common closing brackets/quotes and sentence-ending marks. En/em dashes
// are also treated as inline separators here to avoid justification stretch
// immediately before them.
inline bool isClosingPunctuation(const uint32_t cp) {
  switch (cp) {
    case '.':
    case ',':
    case '!':
    case '?':
    case ':':
    case ';':
    case ')':
    case ']':
    case '}':
    case 0x00BB:  // »
    case 0x203A:  // ›
    case 0x2019:  // '  right single quotation mark
    case 0x201D:  // "  right double quotation mark
    case 0x2026:  // … ellipsis
    case 0x2013:  // – en dash
    case 0x2014:  // — em dash
      return true;
    default:
      return false;
  }
}

// A quotation mark of any shape. Which of them opens and which closes is the language's: „…“, “…”, »…«, «…», ”…”.
inline bool isQuoteMark(const uint32_t cp) {
  switch (cp) {
    case '"':
    case '\'':
    case 0x00AB:  // «
    case 0x00BB:  // »
    case 0x2018:  // ‘
    case 0x2019:  // ’
    case 0x201A:  // ‚
    case 0x201B:  // ‛
    case 0x201C:  // “
    case 0x201D:  // ”
    case 0x201E:  // „
    case 0x201F:  // ‟
    case 0x2039:  // ‹
    case 0x203A:  // ›
      return true;
    default:
      return false;
  }
}

// May a line end between a dash and what follows it? Not inside a run of dashes, not before punctuation that closes
// the word, and not where a hyphen introduces a number (a phone number, a sign). A quotation mark is taken for one that
// closes: whether it opens the next word shows in what follows it, which ParsedText reads.
inline bool mayBreakAfterDash(const uint32_t dash, const uint32_t next) {
  if (!isBreakableDash(dash) || isBreakableDash(next)) return false;
  if (isClosingPunctuation(next) || isQuoteMark(next)) return false;
  const bool digitFollows = next >= '0' && next <= '9';
  return !(digitFollows && (dash == '-' || dash == 0x2010));
}

// Ours: ParsedText keeps one of these per token instead of upstream's two bit vectors, so the two
// halves of a boundary travel together through every insert, erase and copy of the word lists.
// The part a token plays in a ruby group (a base with its ruby text above it): the first token of the group leads,
// the rest follow. The ruby text itself is kept by ParsedText, one per leader, in token order.
enum class RubyRole : uint8_t { None = 0, Leader = 1, Follower = 2 };

// The part a token plays in a run of inline code, the words of one <code> (ParsedText::addWord): its first token starts
// the run, which sets it apart from a run that ends right before it, and the others go on in it.
enum class CodeRun : uint8_t { None = 0, Start = 1, Inside = 2 };

// A token that starts a line however much room the line before it has (ParsedText::breakLine): the next line of the
// paragraph, as after a <br>, or a paragraph of its own.
enum class LineStart : uint8_t { None = 0, Line = 1, Paragraph = 2 };

struct Boundary {
  bool continues = false;  // glued to the previous token: no space, and no break
  // No space either; with continues=false, a breakable CJK gap.
  bool noSpaceBefore : 1 = false;
  // Text whose spaces the book keeps (CSS white-space; keepsSpaces), in the byte noSpaceBefore leaves spare: annotation
  // is full.
  bool keptSpaces : 1 = false;
  // A piece layout cut from the token before it (hyphenation's remainder, a Bionic Reading span after the word's
  // first), in the same byte: not a token of the parser's, so it counts none (parserTokens).
  bool splitPart : 1 = false;
  uint8_t codeRun : 2 = 0;    // a CodeRun, in the same byte
  uint8_t lineStart : 2 = 0;  // a LineStart, in the same byte; the boundary is an ordinary word gap then
  // Bits 0-1 RubyRole; bits 2-5 the emphasis mark (TextEmphasis); bit 6 the combine request (text-combine-upright);
  // bit 7 an inline object (isObject).
  uint8_t annotation = 0;
  // The tokens ParsedText merged into this one (deviation 7). A line counts them, so its token count is the parser's,
  // by which a footnote finds the line that holds its anchor. Kept here, so it travels with the token.
  uint8_t merged = 0;
};

constexpr bool allowsBreak(const Boundary b) { return allowsBreak(b.continues, b.noSpaceBefore); }

// The parser's tokens this one stands for: itself and those merged into it, or none for a piece split from one. A link
// is placed by the parser's count of the tokens before it, and a line by these, so a word layout splits must count
// once: counted per piece, every split before a link moved the count past it, and the link was listed a page early
// (#1006).
constexpr uint32_t parserTokens(const Boundary b) { return b.splitPart ? 0u : 1u + b.merged; }

// True for an ordinary word gap, the only kind measured as a space.
constexpr bool hasSpace(const Boundary b) { return !b.continues && !b.noSpaceBefore; }

constexpr RubyRole rubyRole(const Boundary b) { return static_cast<RubyRole>(b.annotation & 0x03); }

constexpr Boundary withRubyRole(Boundary b, const RubyRole role) {
  b.annotation = static_cast<uint8_t>((b.annotation & ~0x03) | static_cast<uint8_t>(role));
  return b;
}

// The CSS text-emphasis mark of the token (a TextEmphasis shape, or-ed with kOpen): 4 bits, 0 for none.
constexpr uint8_t emphasisOf(const Boundary b) { return static_cast<uint8_t>((b.annotation >> 2) & 0x0F); }

constexpr Boundary withEmphasis(Boundary b, const uint8_t mark) {
  b.annotation = static_cast<uint8_t>((b.annotation & ~0x3C) | ((mark & 0x0F) << 2));
  return b;
}

// Whether the book asks for the token to be set upright as one block down a column (CSS text-combine-upright). A
// request only: ParsedText decides on a vertical line whether the token combines.
constexpr bool combineRequested(const Boundary b) { return (b.annotation & 0x40) != 0; }

constexpr Boundary withCombineRequested(Boundary b, const bool requested) {
  b.annotation = static_cast<uint8_t>((b.annotation & ~0x40) | (requested ? 0x40 : 0));
  return b;
}

// Whether the token is text whose spaces the book keeps (CSS white-space pre, pre-wrap, break-spaces): it is never
// hyphenated. A token of nothing but spaces with it is a run of kept spaces (ParsedText::addWord).
constexpr bool keepsSpaces(const Boundary b) { return b.keptSpaces; }

constexpr Boundary withKeptSpaces(Boundary b, const bool kept) {
  b.keptSpaces = kept;
  return b;
}

constexpr CodeRun codeRun(const Boundary b) { return static_cast<CodeRun>(b.codeRun); }

constexpr Boundary withCodeRun(Boundary b, const CodeRun run) {
  b.codeRun = static_cast<uint8_t>(run);
  return b;
}

constexpr LineStart lineStart(const Boundary b) { return static_cast<LineStart>(b.lineStart); }

// b as the boundary before a line's first token: nothing joins the two, so a gap no line shows.
constexpr Boundary withLineStart(Boundary b, const LineStart start) {
  b.continues = false;
  b.noSpaceBefore = false;
  b.lineStart = static_cast<uint8_t>(start);
  return b;
}

constexpr bool startsLine(const Boundary b) { return lineStart(b) != LineStart::None; }
constexpr bool startsParagraph(const Boundary b) { return lineStart(b) == LineStart::Paragraph; }

// b with what every token of a word carries from it, `word`'s emphasis mark, combine request, kept white space and run
// of inline code, which b goes on in; b keeps its ruby role, and its object bit: a piece of a word is no object.
constexpr Boundary withWordMarks(Boundary b, const Boundary word) {
  b.annotation = static_cast<uint8_t>((b.annotation & ~0x7C) | (word.annotation & 0x7C));
  b.keptSpaces = word.keptSpaces;
  return withCodeRun(b, codeRun(word) == CodeRun::None ? CodeRun::None : CodeRun::Inside);
}

// Whether the token stands for an object set in the line (an inline image, ParsedText::addInlineObject) rather than
// text. Its text is U+FFFC, so the line pass orders it as the neutral it is; its width is the object's.
constexpr bool isObject(const Boundary b) { return (b.annotation & 0x80) != 0; }

constexpr Boundary withObject(Boundary b) {
  b.annotation = static_cast<uint8_t>(b.annotation | 0x80);
  return b;
}

}  // namespace TokenBoundary
