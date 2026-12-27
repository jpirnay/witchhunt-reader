# Loose text after a block, inside an inline element with its own `dir`, takes that element's side

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** In `<div>before <span dir="rtl">one<p>two</p>three</span></div>` the word "three" starts a line of its own.
That line belongs to the `<div>` and should stand on its side, at the left like "before". It stands at the right margin.
"two" is right there: a `<p>` inside the span takes over its direction. Table cells are not affected: their lines take
the cell's alignment. No text is lost, and the words are in order.

**Why it matters.** Rarely: it takes an inline element with a direction against its paragraph's, a block inside it, and
text after that block. Seen in the layout tool on a PC with the example above, not on a reader, and not counted in real
books.

**Where.** `looseTextStyle()` in `ChapterHtmlSlimParser.cpp` asks `directionAround()`, which gives the direction of the
nearest element around, whether that is a block or an inline one (`flowAround()`). In CSS the block decides.

**Next step.** Note in `FlowEntry` whether its element is a block, and let the loose text skip the inline ones. What an
inline element passes on to the elements inside it stays as it is.
