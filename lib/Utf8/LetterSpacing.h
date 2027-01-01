#pragma once

#include <cstdint>

#include "Utf8.h"

// Character Spacing: an amount added between the letters of a word, or taken from between them. Where it goes is
// decided from the two characters alone, so that layout, which measures a word, and drawing, which has its text and no
// more, agree, and a word cut into pieces is as wide as the whole one.
namespace letter_spacing {

namespace detail {
struct Range {
  uint32_t first;
  uint32_t last;
};
// What stays as its font sets it, in ascending order. Letters that join, or that build one shape with their neighbours:
// space between them breaks the word. And the characters of Chinese and Japanese text, which fill a grid of their own.
// Korean is not among them: its words are spaced, as Latin ones are.
constexpr Range kUnspaced[] = {
    {0x0600, 0x109F},    // Arabic, Syriac, Thaana, NKo, the Indic scripts, Thai, Lao, Tibetan, Myanmar
    {0x1100, 0x11FF},    // Hangul jamo, which build a syllable
    {0x1700, 0x18AF},    // the Philippine scripts, Khmer, Mongolian
    {0x1900, 0x1C4F},    // Limbu to Lepcha
    {0x1CD0, 0x1CFF},    // Vedic signs
    {0x2500, 0x259F},    // box drawing and blocks: lines that meet
    {0x2E80, 0x312F},    // CJK radicals and punctuation, kana, bopomofo
    {0x3190, 0xA4CF},    // the rest of CJK, Yi
    {0xA800, 0xAAFF},    // Syloti Nagri to Meetei Mayek, with more Hangul jamo
    {0xABC0, 0xABFF},    // Meetei Mayek
    {0xD7B0, 0xD7FF},    // Hangul jamo
    {0xF900, 0xFAFF},    // CJK compatibility ideographs
    {0xFB50, 0xFF9F},    // Arabic presentation forms, CJK compatibility forms, fullwidth forms, halfwidth katakana
    {0xFFE0, 0xFFFC},    // fullwidth signs, and U+FFFC, which stands for a picture
    {0x10A00, 0x11FFF},  // the historic joining scripts, and the Indic ones of plane 1
    {0x16FE0, 0x1B2FF},  // Tangut, Khitan, kana supplements
    {0x1E900, 0x1E95F},  // Adlam
    {0x1F200, 0x1F2FF},  // enclosed ideographs
    {0x20000, 0x3FFFF},  // ideographs
};
}  // namespace detail

/// A character that is not drawn and is no letter: it takes no space, and the letters on its two sides are neighbours.
inline bool isPassedOver(const uint32_t cp) { return cp == 0x00AD || utf8IsDefaultIgnorable(cp); }

/// Whether `cp` takes space beside it. A space does not: the gap between two words has its own width, which counts both
/// its sides (ParsedText::wordGapBefore).
inline bool takes(const uint32_t cp) {
  if (cp <= ' ' || cp == 0x00A0) return false;
  for (const detail::Range& range : detail::kUnspaced) {
    if (cp < range.first) return true;
    if (cp <= range.last) return false;
  }
  return true;
}

/// Whether space goes between two characters that follow each other. Two dashes or two ellipses are one sign.
inline bool between(const uint32_t left, const uint32_t right) {
  const bool oneSign = left == right && (left == 0x2014 || left == 0x2015 || left == 0x2026);
  return !oneSign && takes(left) && takes(right);
}

/// The space of a text as a pen walks it, letter by letter.
class Walk {
 public:
  explicit Walk(const int32_t spacingFP) : spacingFP_(spacingFP) {}

  /// What goes between the letter before and `cp`, in the unit the walk was given.
  int32_t before(const uint32_t cp) {
    if (spacingFP_ == 0 || isPassedOver(cp)) return 0;
    const bool spaced = previous_ != 0 && between(previous_, cp);
    previous_ = cp;
    return spaced ? spacingFP_ : 0;
  }
  /// Whether `cp` may open a ligature: one glyph cannot be spread, so spaced letters make none.
  bool joins(const uint32_t cp) const { return spacingFP_ == 0 || !takes(cp); }

 private:
  const int32_t spacingFP_;
  uint32_t previous_ = 0;
};

}  // namespace letter_spacing
