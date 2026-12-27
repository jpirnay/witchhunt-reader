# A cut-off font file on the card

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** Two things go wrong with a `.cpfont` file that was cut off while it was copied by hand. Files from the Font
Manager are checked by CRC.
- An empty or unreadable size beside good ones stops the copy into flash at each opening of a book: "Loading font"
  comes, the font area is erased, the copy fails, and the font is read from the card.
- A file whose end is missing is taken from flash without a check that its glyph table and its kerning table are inside
  it. Reading past the end can crash the reader or give wrong spacing.

Found by reading the code (2026-12-27); not seen on a reader.

**Why it matters.** Low. The first costs about 10 seconds at each opening on the X4, by a comment in the code, and wears
the flash.

**Where.** `writeFamily()` in `lib/EpdFont/SdCardFontManager.cpp` and `FlashFontPartition::appendFile()`;
`SdCardFont::loadFromMmap()` (`lib/EpdFont/SdCardFont.cpp`).

**Next step.** Leave out the files whose size could not be read or is 0, and correct the comment about the fallback. Add
the missing comparisons with the file's size, and refuse the file as `load()` would.
