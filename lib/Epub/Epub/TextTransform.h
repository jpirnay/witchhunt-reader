#pragma once

#include <Utf8.h>

#include <cstdint>

#include "css/CssStyle.h"

// CSS text-transform, one character at a time: the parser asks it of each character as the text comes in, so a word an
// inline element cuts takes each part's own value. The mapping is one character for one, which keeps the visible
// offsets; a capital no single character holds (the SS of ß) leaves the letter as it is.
//
// After crosspoint-reader PR #4712 ("fix: Missing characters due to no text-transform support", Justin Mitchell /
// @itsthisjustin and Uri Tauber). Theirs: the property, and a word that keeps its punctuation in front of its capital.
// Ours: the character at a time (theirs maps a word when it is flushed), hyphens, Turkish and Greek.
namespace TextTransform {

constexpr bool changesCase(const CssTextTransform transform) { return transform > CssTextTransform::None; }

// Says nothing of where a word starts: an apostrophe is inside "don't" and in front of "'tis".
inline bool isWordNeutral(const uint32_t cp) {
  return cp == '\'' || cp == 0x2018 || cp == 0x2019 || cp == 0xAD || utf8IsCombiningMark(cp);
}

// A letter or a digit: a letter right after it is not a word's first. Everything past ASCII that is no space or
// punctuation.
inline bool isWordCharacter(const uint32_t cp) {
  if (cp < 0x80) return (cp >= '0' && cp <= '9') || (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z');
  return cp >= 0xC0 && cp != 0xD7 && cp != 0xF7 && !(cp >= 0x2000 && cp <= 0x206F) && !(cp >= 0x3000 && cp <= 0x303F);
}

// Whether a letter right after the `length` bytes at `text` is its word's first: the last of them that says so decides,
// `otherwise` where none does.
inline bool startsWord(const char* text, int length, const bool otherwise) {
  while (length > 0) {
    int lead = length - 1;
    while (lead > 0 && (static_cast<uint8_t>(text[lead]) & 0xC0) == 0x80) --lead;
    const auto* p = reinterpret_cast<const unsigned char*>(text + lead);
    const uint32_t cp = utf8NextCodepoint(&p);
    if (!isWordNeutral(cp)) return !isWordCharacter(cp);
    length = lead;
  }
  return otherwise;
}

// Greek writes its capitals without the accent: ά is Α in a heading set in capitals, though Ά at the start of a word.
constexpr uint32_t withoutTonos(const uint32_t capital) {
  switch (capital) {
    case 0x0386:  // Ά
      return 0x0391;
    case 0x0388:  // Έ
      return 0x0395;
    case 0x0389:  // Ή
      return 0x0397;
    case 0x038A:  // Ί
      return 0x0399;
    case 0x038C:  // Ό
      return 0x039F;
    case 0x038E:  // Ύ
      return 0x03A5;
    case 0x038F:  // Ώ
      return 0x03A9;
    case 0x0390:  // ΐ, whose capital with both accents is no single character
      return 0x03AA;
    case 0x03B0:  // ΰ
      return 0x03AB;
    default:
      return capital;
  }
}

// `cp` under `transform`. `dottedI`: the language has i and ı as two letters, i/İ and ı/I (Turkish, Azerbaijani).
// `wordStart`: the character is its word's first letter; only Capitalize asks.
inline uint32_t apply(const uint32_t cp, const CssTextTransform transform, const bool dottedI, const bool wordStart) {
  const auto upper = [dottedI](const uint32_t c) { return dottedI && c == 'i' ? 0x0130 : utf8UpperCodepoint(c); };
  switch (transform) {
    case CssTextTransform::Uppercase:
      return withoutTonos(upper(cp));
    case CssTextTransform::Lowercase:
      return dottedI && cp == 'I' ? 0x0131 : utf8LowerCodepoint(cp);
    case CssTextTransform::Capitalize:
      return wordStart ? upper(cp) : cp;
    case CssTextTransform::Unset:
    case CssTextTransform::None:
      break;
  }
  return cp;
}

}  // namespace TextTransform
