# A side note the book floats gets no box

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open (R398).** Text in an element with `float: left` or `float: right` is drawn as an ordinary block, without the
border or the shade the book gives it. A browser draws the box beside the text; CrossPoint draws it in the text's column.

**Why it matters.** Side notes and info boxes are often floated, and the frame is what sets them apart from the text. No
text is lost, and 2.58 has the same condition, so 2.60 loses nothing here.

**How to see it.** On the X3 (2026-12-28, master `1aec68062`): *Alice's Adventures in Wonderland*
([Project Gutenberg 28885](https://www.gutenberg.org/ebooks/28885)), Chapter II, first page: "Pool of Tears", whose CSS
is `.sidenote { float: right; border: solid 1px; ... }`. The page is in the
[comparison](../../feature-comparison.md#rendering-comparisons).

**Where.** `ChapterHtmlSlimParser::planBox()` returns no box when `floated` is set. That is on purpose, for pictures: the
reader floats pictures only, and the picture of a floated wrapper is placed beside the text after it, outside the
wrapper, so a frame would stand around nothing. Text in a floated element stays in the column and could have its frame.

**Next step.** Allow the box where the floated element holds text and no picture; the element's content is not known yet
when the box is planned. It changes the layout, so it needs a new `SECTION_FILE_VERSION`.
