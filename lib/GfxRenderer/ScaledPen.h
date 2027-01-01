#pragma once
// The pen of text drawn at a scale: a word of an enlarged or reduced block, and all text in a font that is made from
// another size (GfxRenderer::fontBaseScale). GfxRenderer draws by it and measures by it, so a word ends where layout
// says it does. Its own file, so a host test can walk it over a real font.

#include <EpdFontFamily.h>
#include <LetterSpacing.h>
#include <MarkOverlay.h>
#include <SmallCaps.h>
#include <TextScale.h>
#include <Utf8.h>

#include <cstdint>

namespace scaled_pen {

/// What a text's own scale and its font's base scale (GfxRenderer::fontBaseScale) come to: the one scale the font's
/// glyphs are drawn at. Within 1 % of 1 it is exactly 1, where they are drawn as they are: the resample is not worth
/// its blur. A zero `scale` has always meant "as is", not "nothing". For text and glyph runs alike, so a shaped run and
/// its unshaped fallback agree.
constexpr TextScale total(const TextScale scale, const TextScale base) {
  const TextScale product = (scale.raw() == 0 ? TextScale() : scale) * base;
  return product > TextScale::percent(99) && product < TextScale::percent(101) ? TextScale() : product;
}

/// A letter as the walk comes to it: a ligature its letters make, a lower-case letter folded to its small capital.
struct Letter {
  uint32_t cp;
  const EpdGlyphRef& glyph;  ///< not valid for a letter the font lacks: nothing is drawn, and the pen stays
  TextScale scale;           ///< of this letter: a small capital's is smaller than the text's
  bool folded;
  int32_t penFP;  ///< where its advance begins, 12.4 fixed point
};

/// Walks `text` from `penFP` (12.4) and returns where the pen stands after it: the scaled kern and the scaled advance
/// of each letter are added in 12.4, unsnapped. `onLetter(const Letter&)` is called for each letter, `onMark(cp)` for
/// each mark that is drawn over the letter before it and moves no pen. `spacingFP` goes between the letters where they
/// take it (LetterSpacing.h), 12.4 in the font's own size: it grows with the text, as a kern does.
template <typename OnLetter, typename OnMark>
int32_t walk(const EpdFontFamily& font, const char* text, const EpdFontFamily::Style style, const TextScale scale,
             int32_t penFP, OnLetter&& onLetter, OnMark&& onMark, const int32_t spacingFP = 0) {
  const bool smallCapsStyle = (style & EpdFontFamily::SMALL_CAPS) != 0;
  uint32_t cp;
  uint32_t prevCp = 0;
  letter_spacing::Walk spacing(spacingFP);
  while ((cp = utf8NextCodepoint(reinterpret_cast<const uint8_t**>(&text)))) {
    if (overlaysItsBase(cp)) {
      onMark(cp);
      continue;
    }
    // Without it the word was drawn letter by letter and laid out with its ligatures: "office" at 24 pt ran into the
    // space after it.
    if (spacing.joins(cp)) cp = font.applyLigatures(cp, text, style);
    const int32_t spaceFP = spacing.before(cp);
    // Small-caps composes with the text's scale: folded glyphs are drawn at scale * SCALE.
    const bool folded = smallCapsStyle && smallCaps::fold(cp);
    const TextScale letterScale = folded ? scale * smallCaps::SCALE : scale;
    if (prevCp != 0) penFP += letterScale.applySymmetric(font.getKerning(prevCp, cp, style) + spaceFP);
    const EpdGlyphRef glyph = font.getGlyph(cp, style);
    onLetter(Letter{cp, glyph, letterScale, folded, penFP});
    if (!glyph) {
      prevCp = 0;
      continue;
    }
    penFP += letterScale.apply(glyph.advanceX);
    prevCp = cp;
  }
  return penFP;
}

/// How far the pen goes over `text`, in whole pixels: the snap a glyph's place takes when it is drawn.
inline int advance(const EpdFontFamily& font, const char* text, const EpdFontFamily::Style style, const TextScale scale,
                   const int32_t spacingFP = 0) {
  return (walk(font, text, style, scale, 0, [](const Letter&) {}, [](uint32_t) {}, spacingFP) + 8) >> 4;
}

}  // namespace scaled_pen
