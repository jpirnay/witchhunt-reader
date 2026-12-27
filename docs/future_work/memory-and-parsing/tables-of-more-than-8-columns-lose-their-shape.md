# Tables of more than 8 columns lose their shape

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: no release set.

**Open.** A table of more than 8 columns is set as one cell below the other, without the names of the columns. No text
is lost, but which value belongs to which column cannot be seen.

**Why it matters.** Textbooks often have 9 to 12 columns.

**Where.** `MAX_TABLE_COLS` (`Page.h`), the degrade path of `ChapterHtmlSlimParser`.

**Next step.** Decide how such a table should look on a page 480 pixels wide: the first column repeated beside groups of
columns, or each value with its column's name in front. Changes the section's version.
