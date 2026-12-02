#pragma once

#include <cstddef>
#include <string_view>

// Where a line of plain text ends, for the readers that wrap a paragraph themselves (TXT, Markdown).
namespace LineBreakSearch {

// The byte after `pos`'s character: past its UTF-8 continuation bytes.
inline size_t nextCharEnd(const std::string_view text, size_t pos) {
  ++pos;
  while (pos < text.size() && (static_cast<unsigned char>(text[pos]) & 0xC0) == 0x80) ++pos;
  return pos;
}

// The length of the first line of `text`: `fits(n)` says whether its first n bytes fit the line.
// - The whole text when it fits.
// - Otherwise the longest prefix that ends before a space, a space after position `minSpace` (0 for none: the
//   Markdown reader passes a code line's indentation, inside which a break would leave a blank line).
// - Otherwise the longest whole-character prefix of the text before that first space (the whole text when it has
//   none). 0 when not even one character fits; the caller decides what to do then.
//
// Searched forward, stopping at the first prefix that does not fit, so a line costs measurements up to its own
// length. The readers searched backward from the end of the paragraph, measuring every prefix down to the fit: a
// 114 KB TXT of 280-character paragraphs took over a minute to index on the X3 (2026-12-01). Both find the same
// break as long as a longer prefix is never narrower, which holds for a line of text (test/line_break_search).
// The whole text is measured last, only when every prefix up to its last space fits: it is the longest measurement,
// and every line of a paragraph but its last overflows before that.
template <typename Fits>
size_t lineEnd(const std::string_view text, const size_t minSpace, Fits&& fits) {
  size_t firstSpace = std::string_view::npos;
  size_t best = 0;
  bool overflowed = false;
  // minSpace may be npos (a Markdown span of spaces only), which leaves no space to break at.
  const size_t from = minSpace >= text.size() ? text.size() : minSpace + 1;
  for (size_t space = text.find(' ', from); space != std::string_view::npos; space = text.find(' ', space + 1)) {
    if (firstSpace == std::string_view::npos) firstSpace = space;
    if (!fits(space)) {
      overflowed = true;
      break;
    }
    best = space;
  }
  if (!overflowed && fits(text.size())) return text.size();
  if (best != 0) return best;

  const size_t limit = firstSpace == std::string_view::npos ? text.size() : firstSpace;
  size_t fit = 0;
  for (size_t end = nextCharEnd(text, 0); end < limit; end = nextCharEnd(text, end)) {
    if (!fits(end)) break;
    fit = end;
  }
  return fit;
}

}  // namespace LineBreakSearch
