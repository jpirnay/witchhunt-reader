# The headings of a table are not bold

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: 2.61 (decided 2026-12-28).

**Open (R397).** A heading cell (`<th>`) is drawn like any other cell, also when the book's CSS says
`th { font-weight: bold }`. A browser and CrossPoint draw it bold. Seen on the X3 (2026-12-28, master `1aec68062`) with
two small test books; both pages are in the [comparison](../../feature-comparison.md#rendering-comparisons). 2.58 has the
same code, so 2.60 loses nothing here.

**Why it matters.** In a table with many rows the headings are harder to find. No text is lost.

**Where.** `ChapterHtmlSlimParser::startElement()`, the part for `td` and `th`: it takes the direction and the alignment
from the cell's style, but not its weight, slant or size. From that reading, a bold or italic `td` should be affected
too; not tried. `isHeader` only draws the thicker line and repeats the heading row on the next page. The Markdown writer
works around it and puts a `<b>` into its heading cells (`lib/Md/MdHtmlWriter.cpp`, "Bold by hand").

**Next step.** Give the cell's text the weight and the slant of its style, and `<th>` bold as the default; then take the
`<b>` out of the Markdown writer. Bold words are wider, so the measured width of the columns (`TableColumnReader`) has to
know it too. It changes the layout, so it needs a new `SECTION_FILE_VERSION`.
