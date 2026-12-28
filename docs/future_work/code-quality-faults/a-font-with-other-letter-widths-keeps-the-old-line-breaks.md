# A card font with other letter widths keeps the old line breaks

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: 2.61.

**Open.** When a `.cpfont` file is replaced by one that differs only in its letter widths or kerning values, books that
were already laid out keep their old line breaks. Words run into each other and lines run off the edge of the page,
until the book's cache is deleted. Seen on an X3 on 2026-12-28 with a font file made for it, every letter a quarter
wider, with the build of #1462.

**Why it matters.** Rare: a new version of a font nearly always changes a count or the place where a style starts, and
the book is then laid out again. That was seen in the same test with another font under the old name. When it does
happen, every book read in that font is hard to read, and nothing on the screen says why.

**Where.** `SdCardFont::load()` and `loadFromMmap()` (`lib/EpdFont/SdCardFont.cpp`, "KNOWN LIMITATION"): the hash of a
font's content takes in the file's header and its table of styles only, not its glyphs or kerning. The font's ID comes
from that hash (`SdCardFontManager::computeFontId()`), and a laid-out chapter is found by the font's ID.

**Next step.** Take the letter widths and kerning values into the hash, or a mark the font builder writes into the file.
Two costs to weigh first: another hash gives every card font another ID, so every book read in one is laid out once more
after the update. And reading all glyph records at every open takes time where the font is read from the card. Not
looked at: whether a replaced TrueType font has the same fault.
