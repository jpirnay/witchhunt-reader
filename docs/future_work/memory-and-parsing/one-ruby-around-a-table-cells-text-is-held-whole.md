# One ruby around a table cell's text is held whole

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** A long table cell is laid out in parts, so that a chapter in one cell needs no more memory than a long
paragraph. While a `<ruby>` element is open the cell waits, without a limit. A single `<ruby>` around hundreds of
characters with a reading each is therefore held whole. The word lists ask the heap before they grow, so a refusal there
cuts the chapter, with its note. The list of the readings does not ask, so there a refusal restarts the reader. A
paragraph outside a table waits for 32 words at most.

Found by reading the code (2026-12-28, R388); no book known, not seen on a reader.

**Why it matters.** Rare: it takes a cell with that much text in one `<ruby>`, and a heap that is nearly used up, on the
X3 or X4.

**Where.** `ChapterHtmlSlimParser::flushPartWordBuffer()`: the split of an open cell asks for `rubyDepth_ < 0`, the one of a
paragraph allows `kRubyGroupSlack` words more. `ParsedText::addRubyGroup()`: `rubyTexts_.insert()`.

**Next step.** The same 32 words for the cell, with a test: one `<ruby>` with several hundred readings in a cell, against the
same text outside a table. The layout of other books does not change, so the section version stays.
