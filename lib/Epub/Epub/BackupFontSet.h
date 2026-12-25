#pragma once

#include <cstdint>

#include "FontSizeLadder.h"

// The fonts a chapter draws the characters its own font lacks in (BackupFont), in the order they are asked: the family
// the reader chose for it (Backup Font), then the built-in Noto Sans.
struct BackupFontSet {
  static constexpr uint8_t kMaxFonts = 2;

  struct Font {
    int32_t fontId = 0;    // its face at the body size
    FontSizeLadder sizes;  // its sizes, relative to that; they follow from fontId
  };

  Font fonts[kMaxFonts];
  uint8_t count = 0;

  void add(const int32_t fontId, const FontSizeLadder& sizes) {
    if (fontId != 0 && count < kMaxFonts) fonts[count++] = {fontId, sizes};
  }
};
