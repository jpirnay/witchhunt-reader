#pragma once

#include <EpdFontFamily.h>
#include <TextScale.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "BlockFontFamilies.h"
#include "FontSizeLadder.h"
#include "blocks/TextBlock.h"

class GfxRenderer;

// The characters a reader font from the card lacks, drawn in a built-in font instead (discussion #1248: a dyslexia
// font read for its letterforms, in books with characters it has no glyph for). The reader's font stays the font of
// everything it covers.
//
// Decided when a word is added to its paragraph (ParsedText::addWord), which cuts the word where its font changes and
// puts the missing characters in kSlot, a word font slot like those of the book's own families (TextBlock::WordFont):
// a page then prewarms and draws them as runs of one font, where a lookup per glyph would go back and forth between
// two fonts' compressed groups.
//
// Per character outside ASCII, with the marks that follow it: the word's font when it has all of it, else the backup
// when that has all of it, else what the word's font shows for a character it lacks (a blank, a lookalike, U+FFFD). A
// font without U+FFFD would show nothing at all: that goes to the backup too, whose U+FFFD says something is missing.
class BackupFont {
 public:
  // The slot after the body's (0) and the book's families' (BlockFontFamilies::slotOf).
  static constexpr uint8_t kSlot = BlockFontFamilies::kMaxFamilies + 1;
  static_assert(kSlot < TextBlock::kMaxWordFonts, "the backup's slot is one a line can name");

  // `families`: the build's other families, whose slots a word may be in; nullptr: none. It and `renderer` outlive
  // this. `backupFontId` is the backup's face at the body size, `ladder` its sizes as percents of that.
  BackupFont(const GfxRenderer& renderer, const int bodyFontId, const BlockFontFamilies* families,
             const int32_t backupFontId, const FontSizeLadder& ladder)
      : renderer_(renderer),
        bodyFontId_(bodyFontId),
        families_(families),
        backupFontId_(backupFontId),
        ladder_(ladder) {}

  // A stretch of a word in one font, from byte `at` to the next run's or the word's end.
  struct Run {
    size_t at;
    bool backup;
  };
  // The runs of `word`, set in `style` in the font of `fontSlot`; none when all of it stays in that font. Valid until
  // the next call. Under RenderLock, as every lookup in a font.
  std::span<const Run> runsOf(const std::string& word, EpdFontFamily::Style style, uint8_t fontSlot);

  // The font of kSlot in text at `size`, a multiple of the body size.
  TextBlock::WordFont at(TextScale size) const;

 private:
  enum class Font : uint8_t { Words, Backup, Either };
  // Where the character `cp` and the marks after it, up to `end`, are drawn. Either: it draws nothing of its own.
  Font fontFor(uint32_t cp, const unsigned char* marks, const unsigned char* end, int wordFontId,
               EpdFontFamily::Style style) const;
  bool covers(int fontId, uint32_t cp, const unsigned char* marks, const unsigned char* end,
              EpdFontFamily::Style style) const;

  const GfxRenderer& renderer_;
  int bodyFontId_;
  const BlockFontFamilies* families_;
  int32_t backupFontId_;
  FontSizeLadder ladder_;
  std::vector<Run> runs_;  // kept between words: a book in a script its font lacks fills it with every word
};
