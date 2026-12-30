# A table's columns are measured from its plain rows

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** At the `<table>` tag `TableColumnReader` reads the table once ahead and measures its cells, and
`divideTableWidth` gives each column what its text needs (`TableColumns.h`). It keeps a column's widest line and up to
eight widths of its words, each in the weight the book's tags and CSS give it. It leaves out:
- **Rows with a cell over several columns.** Its `colspan` is not read, so such a row counts for nothing. A table in
  which every row has one keeps even columns.
- **Widths the book gives,** on `<col>`, on a cell or in its CSS. None of the books at hand sets any.
- **Sizes other than the body's.** A cell whose text the book sets larger is measured too narrow, and a word of it may
  still be cut.
- **The rows past the first 16 KB** (`kMaxBytes`). A longer word further down is cut as before.
- **CSS that takes bold off a `<b>`, a `<th>` or a heading, when there was no memory to ask the stylesheet** and the
  tags alone were read. The column is then a few pixels wider than its words need. The chapter is not laid out again
  for that, as it is where the CSS makes a word bold.
- **What the `hidden` attribute hides, with the book's style off:** text, a cell or a row. Only the tags are read then,
  not their attributes.
- **Ruby.** A reading counts as text beside its base, so the column of a cell with ruby gets more than it needs.
- **How much longer one long cell is than another.** A line is measured up to the table's width, so two columns of
  paragraphs, one of 100 characters and one of 1,000, get about the same width.

**Why it matters.** Each of these gives columns no worse than the even ones before. On a narrow page the words of a
table may need more than there is whatever the division. It then cuts where a pixel costs the fewest words, a number
counting as three, but it does cut: at 224 px (the Murphy in portrait) numbers in the second table of Appendix B of
*Through the Brazilian Wilderness* (`test_table_narrow_columns.epub`).

**Next step.** None planned. The first three have what they need at hand since the reader asks the stylesheet for a
word's weight: a tag's attributes, and its style by `CellStyles`. Take them up when a book shows the need. For a narrow
page, a smaller font inside the table is the other way out.
