# Text loses its direction after a rule, a picture or a `<span>` set as a block

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** Two cases. No text is lost.

1. An element that forces the direction of its letters (`<bdo>`, or `unicode-bidi: bidi-override`) holds a rule (`<hr>`),
   a picture set as a block, or the "[Image: ...]" text shown in a picture's place. The text after that stands as usual,
   though the element is still open: `<div style="unicode-bidi: bidi-override; direction: rtl">one two<hr/>three
   four</div>` reverses "one two" and not "three four". After a `<br>` it is right. Only a forced direction is lost, not
   a plain `dir="rtl"`.
2. A heading with `dir="rtl"` holds a `<span style="display: block">`. In `<h1 dir="rtl">one.<span style="display:
   block">two.</span>three four.</h1>` the line "three four." runs from left to right. After a `<br>` it is right.

**Why it matters.** Rarely: it takes one of these inside such an element. Both are older than 2.60. Seen in the layout
tool on a PC, not on a reader.

**Where.** All in `ChapterHtmlSlimParser.cpp`.

1. `startNewTextBlock()` ends the markup of the open elements, and only `startNewTextBlockWithinElements()` puts it in
   again (`reopenBidiEdges()`). The plain one is called in `startElement()` for the `<hr>`, for the "[Image: ...]" text
   (`handleImageFallback()`) and for a picture set as a block, in `letGoOfWaitingFloat()` when too many floats wait, and
   in `takeTableImage()` for a further picture in a cell set as paragraphs. The first two were run, the others found by
   reading the code.
2. `endBlockSpan()` gives the text that goes on the alignment, size and insets of the heading, but no direction.

**Next step.** About 40 lines with their tests, and `SECTION_FILE_VERSION` goes up.

1. Call `reopenBidiEdges()` at these places once the new block has started. At the "[Image: ...]" text only behind it:
   the name is not the element's text. A page laid out from such text on already gets the markup, because the start tags
   of the open elements run again there, so today it can differ from the same page of the whole chapter.
2. Set `directionAround(depth)` in `endBlockSpan()`, for `resumed` and for the `style` of its branch for an empty block,
   which else keeps the span's direction.

The tests belong into `BidiLayout` (`test/epub_pipeline/WritingModeLayoutTest.cpp`), next to
`AnIsolateGoesOnAfterALineBreak`: each case against its twin that closes the element and opens it anew.
