#pragma once

#include <Utf8.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "hyphenation/HyphenationCommon.h"

// How Bionic Reading cuts a word: a bold start and the rest. For the layout (ParsedText) and for what measures a word
// before it (TableColumnReader).
namespace bionic_reading {

constexpr int kMinCodepoints = 4;
constexpr int kMinBoldPrefix = 1;

// Half of the letters, rounded up.
constexpr int boldPrefixCount(const int codepoints) { return std::max(kMinBoldPrefix, (codepoints + 1) / 2); }

inline bool isWordCodepoint(const uint32_t cp) {
  if (cp == 0) return false;
  return utf8IsCombiningMark(cp) || isAlphabetic(cp) || isAsciiDigit(cp) || isApostrophe(cp);
}

// The tokens made of a word, in their order: emit(start, end, bold) over its bytes. A stretch of letters, digits and
// apostrophes of at least kMinCodepoints gives its bold start and its rest; a shorter one, and what stands between
// them, gives itself. `word` ends with a NUL, as a std::string does.
template <typename Emit>
void forEachPiece(const std::string_view word, Emit&& emit) {
  const auto* const base = reinterpret_cast<const unsigned char*>(word.data());
  const auto emitStretch = [&](const size_t start, const size_t end, const bool isWord, const int codepoints) {
    size_t cut = start;
    if (isWord && codepoints >= kMinCodepoints) {
      const unsigned char* ptr = base + start;
      for (int i = boldPrefixCount(codepoints); i > 0; --i) utf8NextCodepoint(&ptr);
      cut = static_cast<size_t>(ptr - base);
      emit(start, cut, true);
    }
    if (cut < end) emit(cut, end, false);
  };

  const unsigned char* ptr = base;
  size_t start = 0;
  int codepoints = 0;
  bool isWord = false;
  while (true) {
    const size_t at = static_cast<size_t>(ptr - base);
    const uint32_t cp = utf8NextCodepoint(&ptr);
    if (cp == 0) break;
    const bool cpIsWord = isWordCodepoint(cp);
    if (codepoints == 0) {
      isWord = cpIsWord;
    } else if (!utf8IsCombiningMark(cp) && cpIsWord != isWord) {
      emitStretch(start, at, isWord, codepoints);
      start = at;
      codepoints = 0;
      isWord = cpIsWord;
    }
    ++codepoints;
  }
  if (codepoints > 0) emitStretch(start, word.size(), isWord, codepoints);
}

}  // namespace bionic_reading
