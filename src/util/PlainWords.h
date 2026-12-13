#pragma once

#include <Utf8.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>

// The words of one line of plain text, for selecting them in a definition (PagedTextBody::buildPlainPage).
namespace plain_words {

// Calls `visit(start, end)` for each word of `span`'s first `length` bytes, in order, as byte offsets into `span`. A
// token between blanks is one word, except that Han and kana, which have no spaces to end a word, are a word per
// character, as layout makes them on a book page: the cursor steps through them, and a lookup reads on from the one it
// starts on (CjkLookupRun). Hangul is written with spaces and stays whole. `span` must stay readable past `length` up
// to a NUL or the end of the codepoint that crosses it, which is never taken past `length`.
template <typename Visit>
void forEach(const char* span, const size_t length, Visit&& visit) {
  const auto isBlank = [](const char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
  // The codepoint at `at`, and in `next` where the one after it starts, never past `end`.
  const auto codepointAt = [span](const size_t at, const size_t end, size_t& next) {
    const auto* cursor = reinterpret_cast<const unsigned char*>(span + at);
    const uint32_t cp = utf8NextCodepoint(&cursor);
    next = std::min(static_cast<size_t>(reinterpret_cast<const char*>(cursor) - span), end);
    if (next <= at) next = at + 1;
    return cp;
  };
  size_t at = 0;
  while (at < length) {
    if (isBlank(span[at])) {
      at++;
      continue;
    }
    size_t end = at;
    while (end < length && !isBlank(span[end])) end++;
    size_t piece = at;
    while (piece < end) {
      size_t pieceEnd = piece;
      if (!utf8IsUnspacedCjk(codepointAt(piece, end, pieceEnd))) {
        // A run of anything else, up to the next Han or kana character.
        size_t next = pieceEnd;
        while (pieceEnd < end && !utf8IsUnspacedCjk(codepointAt(pieceEnd, end, next))) pieceEnd = next;
      }
      visit(piece, pieceEnd);
      piece = pieceEnd;
    }
    at = end;
  }
}

}  // namespace plain_words
