# Text of a framed aside or section stands outside its frame

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: 2.61.

**Open (R411).** An `<aside>`, `<section>`, `<article>` or `<main>` that has a border or a shade, and text of its own in
no paragraph, has that text at the left edge of the column around it. The frame starts at the element's own margin, so
its line runs through the text, or the text begins left of it. No text is lost. The same element as a `<div>`, or with
its text in a `<p>`, is right. Unlike most pages here, this was seen in a page dump on the host, not on a reader.

**How to see it.** Host page dump of `cfb6e4441` with `<aside class="note">aside text</aside>` and
`.note { padding: 8px; margin: 12px 0 0 16px; border: solid 1px }`: the frame starts at x = 16, the text at x = 0. In a
`<div>` the text is at x = 25.

**Where.** `ChapterHtmlSlimParser::startElement()`, at `isBlockContainer`: the empty block such an element starts takes
the insets around it, not its own, because a list marker that still waits lands in it. Lists need that; these four do
not. #1470 draws no frame for such an element when the book floats it, so it adds no new case.

**Next step.** Give the block the element's own insets, except for `<ul>` and `<ol>` and while a list marker waits, with
a test for text of its own in each of the four. It changes the layout, so it needs a new `SECTION_FILE_VERSION`.
