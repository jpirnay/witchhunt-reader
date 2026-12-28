#pragma once
// Host-test stand-in for GfxRenderer: the fonts SdCardFontManager registers with it, and nothing drawn. It resolves
// ahead of lib/GfxRenderer/GfxRenderer.h, which is last on the include path, for GlyphRun.h and FontLookup.h only.

#include <EpdFontFamily.h>
#include <FontLookup.h>
#include <TextScale.h>

#include <map>
#include <optional>

class SdCardFont;

class GfxRenderer {
 public:
  const std::map<int, EpdFontFamily>& getFontMap() const { return fonts; }
  void insertFont(const int fontId, const EpdFontFamily font) { fonts.emplace(fontId, font); }
  void insertScaledFont(const int fontId, const EpdFontFamily font, TextScale) { fonts.insert_or_assign(fontId, font); }
  void removeFont(const int fontId) { fonts.erase(fontId); }
  void registerSdCardFont(const int fontId, SdCardFont* font) { cardFonts[fontId] = font; }
  void registerSdCardFontAlias(const int fontId, SdCardFont* font) { cardFonts[fontId] = font; }
  void unregisterSdCardFont(const int fontId) { cardFonts.erase(fontId); }
  void clearSdCardFonts() { cardFonts.clear(); }
  void setFontResolver(std::optional<ResolvedFont<EpdFontFamily>> (*)(void*, int), void*) {}

  std::map<int, EpdFontFamily> fonts;
  std::map<int, SdCardFont*> cardFonts;
};
