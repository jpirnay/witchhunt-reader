# Every table column has the same width

Part of [Memory and parsing](../memory-and-parsing.md).

**Open.** A grid divides the table's width by its number of columns, whatever stands in them. In the daily ration of
Appendix B of *Through the Brazilian Wilderness* (`test_table_narrow_columns.epub`, eight columns on 460 px) the first
column holds "Dehydrated potatoes" in 47 px and takes five lines, while seven columns of one or two digits leave most of
theirs empty. The heading "Daily Ration for Five Men" takes six lines, again on each page.

**Why it matters.** A word wider than its cell is cut, so nothing is drawn over the next cell, but such a table is long
and hard to read. On the Murphy (416x240, Serif 10 pt) the eight columns take "Dehydrated potatoes" apart into seven
lines in landscape. In portrait the five columns of the book's other table split its numbers: "7.90" reads "7.9" over
"0". Rows this tall also meet two limits: the row of the days and the "Fruits" row are taller than the landscape page and
become plain lines, and the other table's header, over a third of the portrait page, is not repeated on the pages after
its first.

**Where.** `layoutTableRow` takes `contentWidth / columnCount`, `commitPendingRow` refuses a grid whose columns are below
`MIN_COL_INNER_WIDTH` by the same division, and `columnEdges` (`Page.cpp`) finds the edges again when the page is drawn.
A fragment stores its column count and its width, not its columns.

**What stands in the way.** Rows are laid out and dropped as they are read, so the widths a table wants are not known at
its first row. Buffering the table is out: the smallest boards have no room for it. A row already on a page cannot
change its columns.

**Next step.** Decide between widths from the first rows a page holds (the header and what is buffered with it) and a
measuring pass over the table before the layout. Either way a fragment carries its column edges, which changes the
section format. Compare on this book and on `test_table_grid_edges.epub`.
