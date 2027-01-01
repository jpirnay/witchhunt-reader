#pragma once

#include <Utf8.h>

#include <cstddef>
#include <cstdint>

// Matching a page word against the display text of an internal link, so the reader can put a tap
// target on the marker a reader can see.
//
// The problem this solves: the parser records an internal link's DISPLAY TEXT
// (FootnoteEntry::number) and its href, but not where on the page the text ended up -- footnotes
// are attached to a page by word count, not geometry. The reader therefore has to find the text
// again among the words it is about to draw. Two things make that less trivial than strcmp:
//
//   1. The parser NORMALISES a noteref on the way in: "[12]" is stored as "12", but the word
//      actually painted is still "[12]". So the page word has to be normalised the same way
//      before comparing, or every bracketed footnote marker in the corpus misses.
//   2. Link text is not always one word. Every internal <a href> is collected, cross-references
//      included, so the stored text can be "turn to 256" -- three page words that together make
//      one tappable run.
//
// Hence a token walk rather than an equality test: the caller feeds page words in reading order
// and this consumes the marker one token at a time, so the caller can union the boxes of the
// words that matched.
namespace LinkMarkerMatch {

inline bool isSpace(const char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

// The wrapper characters the parser strips from a noteref, plus whitespace. Kept in one place so
// the page-word side normalises by exactly the rule the stored side was normalised by.
inline bool isWrapper(const char c) { return isSpace(c) || c == '[' || c == ']'; }

// The bidi controls a paragraph that needs bidi keeps in its word text: U+200E, U+200F, U+061C, U+202A-202E and
// U+2066-2069 (BidiLine::isControl, which this header-only component cannot include). They are not part of what a
// reader sees as the marker, so both ends of a word and of a marker token skip them, as they skip a bracket. Each is a
// multi-byte UTF-8 sequence: these return its length at `at` (or ending at `end`), else 0.
inline size_t bidiControlLenAt(const char* text, const size_t at, const size_t end) {
  const auto b = [&](const size_t i) { return static_cast<unsigned char>(text[i]); };
  if (at + 2 <= end && b(at) == 0xD8 && b(at + 1) == 0x9C) return 2;  // U+061C
  if (at + 3 > end || b(at) != 0xE2) return 0;
  if (b(at + 1) == 0x80 && (b(at + 2) == 0x8E || b(at + 2) == 0x8F || (b(at + 2) >= 0xAA && b(at + 2) <= 0xAE))) {
    return 3;  // U+200E, U+200F, U+202A-202E
  }
  if (b(at + 1) == 0x81 && b(at + 2) >= 0xA6 && b(at + 2) <= 0xA9) return 3;  // U+2066-2069
  return 0;
}

inline size_t bidiControlLenBefore(const char* text, const size_t start, const size_t end) {
  for (size_t len = 2; len <= 3; ++len) {
    if (end >= start + len && bidiControlLenAt(text, end - len, end) == len) return len;
  }
  return 0;
}

// The interior of a page word: the span left after the wrappers (and bidi controls) come off both ends. Returns false
// when nothing is left, which is the right answer for a lone bracket or a run of spaces -- those
// are not a marker and must not match an empty tail of one.
inline bool core(const char* text, const size_t len, size_t& start, size_t& end) {
  if (text == nullptr) return false;
  size_t s = 0;
  size_t e = len;
  while (s < e) {
    if (isWrapper(text[s])) {
      ++s;
    } else if (const size_t n = bidiControlLenAt(text, s, e)) {
      s += n;
    } else {
      break;
    }
  }
  while (e > s) {
    if (isWrapper(text[e - 1])) {
      --e;
    } else if (const size_t n = bidiControlLenBefore(text, s, e)) {
      e -= n;
    } else {
      break;
    }
  }
  if (s >= e) return false;
  start = s;
  end = e;
  return true;
}

// The code point that starts at text[at] (at < end), from bytes the view holds; U+FFFD for a sequence it cuts short
// or a byte that starts none.
inline uint32_t codepointAt(const char* text, const size_t at, const size_t end) {
  const auto b = [&](const size_t i) { return static_cast<unsigned char>(text[i]); };
  const unsigned char lead = b(at);
  const size_t n = lead < 0x80 ? 1 : (lead >> 5) == 0x6 ? 2 : (lead >> 4) == 0xE ? 3 : (lead >> 3) == 0x1E ? 4 : 0;
  if (n == 0 || at + n > end) return 0xFFFD;
  if (n == 1) return lead;
  uint32_t cp = lead & (0x7F >> n);
  for (size_t i = 1; i < n; ++i) cp = (cp << 6) | (b(at + i) & 0x3F);
  return cp;
}

// The code point that ends at text[end - 1] (start < end).
inline uint32_t codepointBefore(const char* text, const size_t start, const size_t end) {
  size_t at = end - 1;
  while (at > start && (static_cast<unsigned char>(text[at]) & 0xC0) == 0x80) --at;
  return codepointAt(text, at, end);
}

// Whether the parser may have stored one marker token as two page words split between these code points: CJK text
// written without spaces (utf8IsUnspacedCjk), which gives a token per character. Hangul is kept whole between spaces
// (keep-all), so a boundary touching it is no such place.
inline bool cjkSplit(const uint32_t before, const uint32_t after) {
  return utf8IsUnspacedCjk(before) || utf8IsUnspacedCjk(after);
}

// Where a page word stands on its line: the layout splits a word at the end of one.
enum class LineEnd : uint8_t {
  No,    // another word follows it there
  Yes,   // it is the last word
  Alone  // and the first
};

// A dash a line may end after inside a word: "Jean-" and "Luc". No hyphen is added there.
inline bool isDash(const uint32_t cp) { return cp == '-' || (cp >= 0x2010 && cp <= 0x2015); }

// `markerRoom` of a marker that is the whole text of its link.
inline constexpr size_t kNeverCut = SIZE_MAX;

// Consume one token of `marker` with one page word.
//
// `markerPos` is how much of the marker earlier words already accounted for; it advances past the
// matched token and any spaces after it when the word matches. Returns false and leaves
// `markerPos` alone otherwise, so a caller matching a multi-word marker can abandon a partial run
// and start again at the next word.
//
// A word may also match the front of the token, and `markerPos` then stops inside it for the next word: CJK text is
// stored one page word per character, so a link "第一章" is three words, while its text is one token between
// spaces. That is allowed only where the parser could have split the token: at a CJK break (cjkSplit), or where the
// caller says the next page word is glued to this one with no space (`nextGlued`: a styled run that changes
// mid-word). So a "1" and a separate "2" never make a link "12".
//
// `lineEnd`: nor does the end of a line give the token away unless the layout can have split it there: with a hyphen
// the link does not have ("Chap-" and "ter"), after a dash of its own, or, in a column too narrow for the word,
// anywhere, the front then being alone on its line. Two digits are not taken for such a cut: they are two numbers.
//
// `markerRoom`: the marker may be the front of a longer link text (the parser keeps the whole characters that fit in
// FOOTNOTE_NUMBER_LEN - 1 bytes), and its last token then the front of the word: "The Adventure of the Speckled B" for
// "... Speckled Band". Such a link is complete at the word the text was cut in. This is how many bytes the marker left
// unused: it was cut in this word only if the character the word goes on with needs more. One that had room for the "2"
// is not taken for the front of "Note 12". A full one always may be.
inline bool consumeToken(const char* marker, const size_t markerLen, size_t& markerPos, const char* word,
                         const size_t wordLen, const bool nextGlued = false, const size_t markerRoom = kNeverCut,
                         const LineEnd lineEnd = LineEnd::No) {
  if (marker == nullptr) return false;

  size_t wordStart = 0;
  size_t wordEnd = 0;
  if (!core(word, wordLen, wordStart, wordEnd)) return false;

  size_t pos = markerPos;
  while (pos < markerLen && isSpace(marker[pos])) ++pos;
  if (pos >= markerLen) return false;

  const size_t tokenStart = pos;
  while (pos < markerLen && !isSpace(marker[pos])) ++pos;

  // The marker token is compared as stored, minus its own wrappers: "12" was already stripped on
  // the way in, but the multi-word case never was, so a bracketed token inside a longer link text
  // still has to come off here.
  size_t tokenCoreStart = 0;
  size_t tokenCoreEnd = 0;
  if (!core(marker + tokenStart, pos - tokenStart, tokenCoreStart, tokenCoreEnd)) return false;
  tokenCoreStart += tokenStart;
  tokenCoreEnd += tokenStart;

  const size_t tokenLen = tokenCoreEnd - tokenCoreStart;
  size_t coreLen = wordEnd - wordStart;
  const bool hyphenated = lineEnd != LineEnd::No && coreLen > 1 && coreLen <= tokenLen && word[wordEnd - 1] == '-' &&
                          marker[tokenCoreStart + coreLen - 1] != '-';
  if (hyphenated) --coreLen;
  bool cutHere = false;
  if (coreLen > tokenLen && pos == markerLen) {
    // A bracket at the marker's end is not in the token's core, and is in the middle of the word.
    size_t next = wordStart + tokenLen;
    for (size_t i = tokenCoreEnd; i < pos && next < wordEnd && word[next] == marker[i]; ++i) ++next;
    if (next < wordEnd) {
      // At a hyphen the layout added, the character that did not fit is the next line's: taken for the longest.
      const bool goesOnBelow = lineEnd != LineEnd::No && next + 1 == wordEnd && word[next] == '-';
      const int needed = goesOnBelow ? 4 : utf8CodepointLen(static_cast<unsigned char>(word[next]));
      cutHere = static_cast<size_t>(needed) > markerRoom;
    }
  }
  if (coreLen > tokenLen && !cutHere) return false;
  const size_t compared = cutHere ? tokenLen : coreLen;
  for (size_t i = 0; i < compared; ++i) {
    if (marker[tokenCoreStart + i] != word[wordStart + i]) return false;
  }
  if (cutHere || coreLen == tokenLen) {
    markerPos = pos;
    return true;
  }
  // The front of the token: only where the token could have been split there (see above), and never inside a code
  // point.
  const size_t splitAt = tokenCoreStart + coreLen;
  if ((static_cast<unsigned char>(marker[splitAt]) & 0xC0) == 0x80) return false;
  if (!nextGlued && !hyphenated) {
    const uint32_t before = codepointBefore(marker, tokenCoreStart, splitAt);
    const uint32_t after = codepointAt(marker, splitAt, tokenCoreEnd);
    const auto isDigit = [](const uint32_t cp) { return cp >= '0' && cp <= '9'; };
    const bool cutThere = lineEnd == LineEnd::Alone && !(isDigit(before) && isDigit(after));
    const bool afterDash = lineEnd != LineEnd::No && isDash(before);
    if (!cutThere && !afterDash && !cjkSplit(before, after)) return false;
  }
  markerPos = splitAt;
  return true;
}

// True when every token of the marker has been accounted for -- i.e. the run of page words that
// matched is the whole link text and its box is complete. What is left may be wrappers, which match no word: a text cut
// behind an opening bracket ("The editor [" for "The editor [Smith]") ends in one.
inline bool complete(const char* marker, const size_t markerLen, const size_t markerPos) {
  if (marker == nullptr || markerPos == 0) return false;
  size_t start = 0;
  size_t end = 0;
  return markerPos >= markerLen || !core(marker + markerPos, markerLen - markerPos, start, end);
}

}  // namespace LinkMarkerMatch
