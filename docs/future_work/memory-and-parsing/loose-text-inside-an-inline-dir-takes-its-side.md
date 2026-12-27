# Loose text after a block, inside an inline element with its own `dir`, takes that element's side

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** In `<div>before <span dir="rtl">one<p>two</p>three</span></div>` the word "three" starts a line of its own.
That line belongs to the `<div>` and should stand on its side, at the left like "before". It stands at the right margin.
"two" is right there: a `<p>` inside the span takes over its direction. No text is lost, and the words are in order.

In a table cell the same example is right, because its lines take the cell's alignment. One case there is not: the text
after a table that stands inside the cell takes its direction from the inline element around it too.

**Why it matters.** Rarely: it takes an inline element with a direction against its paragraph's, a block inside it, and
text after that block. The first example was seen in the layout tool on a PC, not on a reader; how many real books have
such text was not counted.

**Where.** `looseTextStyle()` in `ChapterHtmlSlimParser.cpp` asks `directionAround()`, which gives the direction of the
nearest element around, whether that is a block or an inline one (`flowAround()`). In CSS the block decides. The text
after a table inside a cell has the same cause.

**Next step.** Note in `FlowEntry` whether its element is a block, and let the loose text skip the inline ones. What an
inline element passes on to the elements inside it stays as it is.
