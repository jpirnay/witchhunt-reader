#pragma once

#include <GfxRenderer.h>

#include <algorithm>

#include "TextSpacing.h"

// A gap between two words that the reader's settings widen or narrow, in pixels at `scale`: the font's space `spaceFP`
// (GfxRenderer::spaceGlyphAdvanceFP, kerned or not) at the reader's percentage, and where `lettersSpaced` the Character
// Spacing on both its sides. That is where the characters on both sides take it: counted side by side, the gap after
// every full stop of an Arabic text, whose letters take none, would be wider than the others. Rounded once, and never
// nothing.
inline int spacedGap(const GfxRenderer& renderer, const int font, const TextScale scale, const TextSpacing& spacing,
                     const int32_t spaceFP, const bool lettersSpaced) {
  const int32_t lettersFP = lettersSpaced ? 2 * renderer.letterSpacingFP(font, spacing.letterHundredths) : 0;
  return std::max(1, renderer.snapSpaceAdvance(font, scale.applySymmetric(spacing.gapFP(spaceFP, lettersFP))));
}
