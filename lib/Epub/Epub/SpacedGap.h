#pragma once

#include <GfxRenderer.h>

#include <algorithm>

#include "TextSpacing.h"

// A gap between two words that the reader's settings widen or narrow, in pixels at `scale`: the font's space `spaceFP`
// (GfxRenderer::spaceGlyphAdvanceFP, kerned or not) at the reader's percentage, with the Character Spacing of `sides`
// of its two sides. Rounded once, and never nothing.
inline int spacedGap(const GfxRenderer& renderer, const int font, const TextScale scale, const TextSpacing& spacing,
                     const int32_t spaceFP, const int sides) {
  const int32_t lettersFP = sides == 0 ? 0 : sides * renderer.letterSpacingFP(font, spacing.letterHundredths);
  return std::max(1, renderer.snapSpaceAdvance(font, scale.applySymmetric(spacing.gapFP(spaceFP, lettersFP))));
}
