#pragma once
// The pen of text drawn with its font's glyphs as they are: nearly all text. GfxRenderer draws by it and layout
// measures by it, so a word ends where layout says it does. Text at a scale has a pen of its own (ScaledPen.h). Its own
// file, so a host test can walk it over a real font.

#include <EpdFontFamily.h>
#include <LetterSpacing.h>
#include <MarkOverlay.h>
#include <SmallCaps.h>
#include <Utf8.h>

#include <cstdint>

namespace plain_pen {

/// A letter as the walk comes to it: a ligature its letters make, a lower-case letter folded to its small capital.
struct Letter {
  uint32_t cp;
  const EpdGlyphRef& glyph;  ///< not valid for a letter the font lacks: nothing is drawn
  bool folded;               ///< drawn at smallCaps::SCALE
  int x;                     ///< where its advance begins, in whole pixels
};

/// Walks `text` from `x` and returns where the pen stands after it. Each step is the advance of the letter before and
/// the kern to this one, snapped together, so the same pair of letters is as far apart wherever it comes on a line.
/// `onLetter(const Letter&)` is called for each letter, `onMark(cp)` for each mark that is drawn over the letter before
/// it and moves no pen. `spacingFP` goes between the letters where they take it (LetterSpacing.h), 12.4 fixed point.
template <typename OnLetter, typename OnMark>
int walk(const EpdFontFamily& font, const char* text, const EpdFontFamily::Style style, int x, OnLetter&& onLetter,
         OnMark&& onMark, const int32_t spacingFP = 0) {
  const bool smallCapsStyle = (style & EpdFontFamily::SMALL_CAPS) != 0;
  uint32_t cp;
  uint32_t prevCp = 0;
  int32_t prevAdvanceFP = 0;  // 12.4 fixed point
  letter_spacing::Walk spacing(spacingFP);
  while ((cp = utf8NextCodepoint(reinterpret_cast<const uint8_t**>(&text)))) {
    if (overlaysItsBase(cp)) {
      onMark(cp);
      continue;
    }
    if (spacing.joins(cp)) cp = font.applyLigatures(cp, text, style);
    const int32_t spaceFP = spacing.before(cp);
    // Decided per letter: capitals, digits and punctuation stay full size.
    const bool folded = smallCapsStyle && smallCaps::fold(cp);
    int step = 0;
    if (prevCp != 0) {
      auto kernFP = static_cast<int32_t>(font.getKerning(prevCp, cp, style)) + spaceFP;
      if (folded) kernFP = smallCaps::SCALE.apply(kernFP);
      step = fp4::toPixel(prevAdvanceFP + kernFP);
    }
    const EpdGlyphRef glyph = font.getGlyph(cp, style);
    if (!glyph) {
      x += fp4::toPixel(prevAdvanceFP);  // past the letter before it, as EpdFont::getTextBounds() goes
      onLetter(Letter{cp, glyph, folded, x});
      prevCp = 0;
      prevAdvanceFP = 0;
      continue;
    }
    x += step;
    onLetter(Letter{cp, glyph, folded, x});
    prevAdvanceFP = folded ? smallCaps::SCALE.apply(glyph.advanceX) : glyph.advanceX;
    prevCp = cp;
  }
  return x + fp4::toPixel(prevAdvanceFP);
}

/// How far the pen goes over `text`, in whole pixels.
inline int advance(const EpdFontFamily& font, const char* text, const EpdFontFamily::Style style,
                   const int32_t spacingFP = 0) {
  return walk(font, text, style, 0, [](const Letter&) {}, [](uint32_t) {}, spacingFP);
}

}  // namespace plain_pen
