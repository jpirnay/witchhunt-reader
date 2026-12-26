# Text in a table cell can leave its line's room

Part of [Memory and parsing](../memory-and-parsing.md).

**Open.** Since #1315 a cell's lines stand as far apart as the row's height counts them:
`ChapterHtmlSlimParser::cellLineHeight()`, the body font's line height at the reader's Line Spacing, kept in
`PageTableFragment::lineHeight`. Two cases still leave that room:
- **Larger text in a cell.** `layoutTableRow` gives every line of a cell the same height, whatever size its words have.
  A paragraph's line grows with its largest word (`TextBlock::maxSizePct()`, in `addLineToPage`). With the host test
  font (24 px a line) and a `<span>` of `font-size: 160%` over several lines, the lines are 38 px apart in a paragraph
  and 24 px in a cell, so the lines of the cell can overlap. Laid out on the PC, not seen in a book.
- **The last line of a row at a tight spacing.** At 80 % the line's height is less than its glyphs need, and the row
  adds only `TABLE_CELL_PADDING` (5 px) below it. In Noto Sans on a Murphy the tails of "Diary page" touched the line
  under the heading row. The text stays readable.

**Why it matters.** The first can make a cell hard to read, in a book that sets text inside a table larger than its
body. The second is a matter of looks, and only at the tightest spacings.

**Where.** `ChapterHtmlSlimParser::layoutTableRow` (`cellTextHeight`) and `PageTableFragment::layOutCellLines`. The two
have to count alike: that they did not was the fault #1315 fixed.

**Next step.** For the first, scale the height by `maxSizePct()` in both places, as `addLineToPage` does, and extend
`TableLineSpacingTest` by a cell with larger text. The stored rows change their height, so `SECTION_FILE_VERSION` goes
up. `TableColumnReader` measures such a cell at the body's size
([its item](a-tables-columns-are-measured-from-its-plain-rows.md)), so its words may still be cut. For the second, give
a row's last line at least its glyphs' height; that makes every table a little taller at a tight spacing (decide).
