#pragma once

#include <EpdFontFamily.h>
#include <TextScale.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "BackupFontSet.h"
#include "BlockFontFamilies.h"
#include "blocks/TextBlock.h"

class GfxRenderer;

// The characters a reader font lacks, drawn in another font instead (discussion #1248: a dyslexia font read for its
// letterforms, in books with characters it has no glyph for): the family the reader chose for them, then a built-in one
// (BackupFontSet). The reader's font stays the font of everything it covers.
//
// Decided when a word is added to its paragraph (ParsedText::addWord), which cuts the word where its font changes and
// puts the missing characters in a slot of the backup's, a word font slot like those of the book's own families
// (TextBlock::WordFont): a page then prewarms and draws them as runs of one font, where a lookup per glyph would go
// back and forth between two fonts' compressed groups.
//
// Outside ASCII, keep marks with the base: try the requested face, its matching upright if italic, then the first
// backup that has all of it, else what the word's font shows for a character it lacks (a blank, a lookalike, U+FFFD). A
// font without U+FFFD would show nothing at all: that goes to the last backup, whose U+FFFD says something is missing.
class BackupFont {
 public:
  // The slot of backup `n`: after the body's (0) and the book's families' (BlockFontFamilies::slotOf).
  static constexpr uint8_t slotOf(const uint8_t n) { return BlockFontFamilies::kMaxFamilies + 1 + n; }
  static_assert(BlockFontFamilies::kMaxFamilies + BackupFontSet::kMaxFonts < TextBlock::kMaxWordFonts,
                "every backup's slot is one a line can name");

  // `families`: the build's other families, whose slots a word may be in; nullptr: none. It and `renderer` outlive
  // this.
  BackupFont(const GfxRenderer& renderer, const int bodyFontId, const BlockFontFamilies* families,
             const BackupFontSet& backups)
      : renderer_(renderer), bodyFontId_(bodyFontId), families_(families), backups_(backups) {}

  // A stretch of a word in one font, from byte `at` to the next run's or the word's end; `slot` is the word's own font
  // slot or a backup's.
  struct Run {
    size_t at;
    uint8_t slot;
    EpdFontFamily::Style style;
  };
  // The runs of `word`, set in `style` in the font of `fontSlot`; none when neither font nor style changes. Valid until
  // the next call. Under RenderLock, as every lookup in a font.
  std::span<const Run> runsOf(const std::string& word, EpdFontFamily::Style style, uint8_t fontSlot);

  uint8_t count() const { return backups_.count; }
  // The font of slotOf(n) in text at `size`, a multiple of the body size.
  TextBlock::WordFont at(uint8_t n, TextScale size) const;

 private:
  static constexpr uint8_t kAnySlot = UINT8_MAX;
  // The slot the character `cp` and the marks after it, up to `end`, are drawn in, `wordSlot` being that of its word,
  // whose font is `wordFontId`. kAnySlot: it draws nothing of its own.
  uint8_t slotFor(uint32_t cp, const unsigned char* marks, const unsigned char* end, uint8_t wordSlot, int wordFontId,
                  EpdFontFamily::Style& style, bool tryUpright) const;
  bool covers(int fontId, uint32_t cp, const unsigned char* marks, const unsigned char* end,
              EpdFontFamily::Style style) const;

  const GfxRenderer& renderer_;
  int bodyFontId_;
  const BlockFontFamilies* families_;
  BackupFontSet backups_;
  std::vector<Run> runs_;  // kept between words: a book in a script its font lacks fills it with every word
};
