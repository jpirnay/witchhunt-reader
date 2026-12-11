#pragma once

#include <Utf8.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>

// Which font a dictionary definition is drawn in (#1080).
//
// A definition opens in the dictionary's own font, which carries the phonetic alphabet (DICTIONARY_FONT_ID). A
// bilingual dictionary's definitions are written in a second script, though, which that font may lack: Burmese under an
// English headword drew as a row of boxes while the reader's font, Noto Sans Myanmar, had every letter. Such a
// definition is drawn in the reader's font instead.
namespace definition_font {

// The most code points the reader's font is asked about before the dictionary font is kept. Each is a glyph lookup,
// and in a TrueType font a lookup of a character it has renders it (TtfFont::glyph): a definition in a script neither
// font has, Greek under a Latin-only reader font, should not render its whole alphabet to find that out.
constexpr size_t MAX_ASKED = 8;

// Whether `cp` is a letter of a script, rather than Latin (U+0000-036F, every font's, and the phonetic alphabet, which
// the dictionary font has and the reader's may not), a symbol or punctuation, a private-use character or one that draws
// nothing. Only a letter is reason to leave the dictionary font: an arrow or a star it lacks is one mark drawn as a
// stand-in or a box, while the reader's font may lack the whole pronunciation line.
constexpr bool isScriptLetter(const uint32_t cp) {
  if (cp < 0x0370 || utf8IsDefaultIgnorable(cp)) return false;
  return !((cp >= 0x2000 && cp <= 0x2BFF)       // punctuation, symbols, arrows, maths, box drawing, dingbats
           || (cp >= 0x2E00 && cp <= 0x2E7F)    // supplemental punctuation
           || (cp >= 0x3000 && cp <= 0x303F)    // CJK symbols and punctuation
           || (cp >= 0xE000 && cp <= 0xF8FF)    // private use
           || (cp >= 0xFE10 && cp <= 0xFE6F)    // vertical, compatibility and small forms
           || (cp >= 0xFFF0 && cp <= 0xFFFF)    // specials, the replacement character among them
           || (cp >= 0x1F000 && cp <= 0x1FBFF)  // game pieces, pictographs, emoji
           || cp >= 0xF0000);                   // supplementary private use
}

// `bookFont` when the text has a letter `dictionaryFont` lacks and `bookFont` has, else `dictionaryFont`.
// `hasGlyph(fontId, cp)` answers whether a font draws a code point: GfxRenderer::hasGlyph, under the RenderLock, which
// a TrueType face is read under. `text` is NUL-terminated.
template <typename HasGlyph>
int choose(const char* text, const int dictionaryFont, const int bookFont, HasGlyph&& hasGlyph) {
  if (bookFont == dictionaryFont) return dictionaryFont;
  uint32_t asked[MAX_ASKED];
  size_t askedCount = 0;
  const auto* p = reinterpret_cast<const unsigned char*>(text);
  uint32_t cp;
  while ((cp = utf8NextCodepoint(&p)) != 0) {
    if (!isScriptLetter(cp) || hasGlyph(dictionaryFont, cp)) continue;
    if (std::find(asked, asked + askedCount, cp) != asked + askedCount) continue;
    if (hasGlyph(bookFont, cp)) return bookFont;
    asked[askedCount++] = cp;
    if (askedCount == MAX_ASKED) break;
  }
  return dictionaryFont;
}

}  // namespace definition_font
