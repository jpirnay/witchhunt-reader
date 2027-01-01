#pragma once

#include <LetterSpacing.h>
#include <Utf8.h>

#include <cstdint>

// Character Spacing for the stub renderers, whose letters have whole-pixel widths: the pair rule is the firmware's, the
// sum is rounded once.
namespace stub_letter_spacing {

// GfxRenderer::letterSpacingFP for a font with this ascender.
inline int32_t fp(const int ascender, const int hundredths) {
  const int32_t scaled = static_cast<int32_t>(ascender) * 16 * hundredths;
  return (scaled + (scaled < 0 ? -50 : 50)) / 100;
}

// What it adds to the width of `text`, in pixels.
inline int width(const char* text, const int32_t spacingFP) {
  if (spacingFP == 0) return 0;
  letter_spacing::Walk walk(spacingFP);
  int32_t sum = 0;
  const auto* p = reinterpret_cast<const unsigned char*>(text);
  while (const uint32_t cp = utf8NextCodepoint(&p)) sum += walk.before(cp);
  return static_cast<int>((sum + 8) >> 4);
}

}  // namespace stub_letter_spacing
