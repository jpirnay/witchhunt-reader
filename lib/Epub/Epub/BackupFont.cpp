#include "BackupFont.h"

#include <GfxRenderer.h>
#include <GlyphFallback.h>
#include <MarkOverlay.h>
#include <UnicodeSpace.h>
#include <Utf8.h>

#include <algorithm>

namespace {

// Blanks and characters that show nothing themselves: a font that lacks one is lacking nothing the reader would see
// (EpdFont::getGlyphSlow gives a blank its width).
bool drawsNothing(const uint32_t cp) {
  return cp == 0x00A0 || cp == 0x00AD || cp == 0xFFFC || unicode_space::isBlank(cp) || utf8IsDefaultIgnorable(cp);
}

// Drawn over the character before it, so in the font that character is in.
bool joinsTheCharacterBefore(const uint32_t cp) { return overlaysItsBase(cp) || utf8IsDefaultIgnorable(cp); }

}  // namespace

bool BackupFont::covers(const int fontId, const uint32_t cp, const unsigned char* marks, const unsigned char* const end,
                        const EpdFontFamily::Style style) const {
  if (cp >= 0x80 && !renderer_.hasGlyph(fontId, cp, style)) return false;
  while (marks < end) {
    const uint32_t mark = utf8NextCodepoint(&marks);
    if (!utf8IsDefaultIgnorable(mark) && !renderer_.hasGlyph(fontId, mark, style)) return false;
  }
  return true;
}

BackupFont::Font BackupFont::fontFor(const uint32_t cp, const unsigned char* const marks,
                                     const unsigned char* const end, const int wordFontId,
                                     const EpdFontFamily::Style style) const {
  if (marks == end) {
    if (cp < 0x80) return Font::Words;
    if (drawsNothing(cp)) return Font::Either;
  }
  if (covers(wordFontId, cp, marks, end, style)) return Font::Words;
  // A font without a space is one that is not loaded just now: its answers say nothing about what it has.
  if (!renderer_.hasGlyph(wordFontId, ' ', style)) return Font::Words;
  if (covers(backupFontId_, cp, marks, end, style)) return Font::Backup;
  if (cp < 0x80 || drawsNothing(cp) || renderer_.hasGlyph(wordFontId, cp, style)) return Font::Words;
  const uint32_t lookalike = fallbackGlyphCodepoint(cp);
  if (lookalike != cp && renderer_.hasGlyph(wordFontId, lookalike, style)) return Font::Words;
  return renderer_.hasGlyph(wordFontId, REPLACEMENT_GLYPH, style) ? Font::Words : Font::Backup;
}

std::span<const BackupFont::Run> BackupFont::runsOf(const std::string& word, const EpdFontFamily::Style style,
                                                    const uint8_t fontSlot) {
  if (std::none_of(word.begin(), word.end(), [](const char c) { return static_cast<unsigned char>(c) >= 0x80; })) {
    return {};
  }
  const BlockFontFamilies::Family* const family = families_ ? families_->family(fontSlot) : nullptr;
  const int wordFontId = family ? family->bodyFontId : bodyFontId_;
  runs_.clear();
  bool anyBackup = false;
  const auto* const begin = reinterpret_cast<const unsigned char*>(word.c_str());
  const auto* const end = begin + word.size();
  const unsigned char* p = begin;
  while (p < end) {
    const size_t at = runs_.empty() ? 0 : static_cast<size_t>(p - begin);  // the first takes what stands before it
    const uint32_t cp = utf8NextCodepoint(&p);
    if (cp == 0) break;
    const unsigned char* const marks = p;
    for (const unsigned char* next = p; next < end;) {
      if (!joinsTheCharacterBefore(utf8NextCodepoint(&next))) break;
      p = next;
    }
    const Font font = fontFor(cp, marks, p, wordFontId, style);
    if (font == Font::Either) continue;
    const bool backup = font == Font::Backup;
    if (!runs_.empty() && runs_.back().backup == backup) continue;
    runs_.push_back({at, backup});
    anyBackup |= backup;
  }
  if (!anyBackup) return {};
  return runs_;
}

TextBlock::WordFont BackupFont::at(const TextScale size) const {
  const FontSizeLadder::Resolved r = ladder_.resolve(size);
  return {r.fontId != 0 ? r.fontId : backupFontId_, r.residual};
}
