# Text placed straight in a `<section>` ignores the section's `text-align` and side margins

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** `<section style="text-align: right">text</section>` stands at the left, and with a `margin-left` or
`margin-right` on the section the text still takes the full width. The same in a `<div>` is right. It concerns the
containers that open no paragraph of their own: `<section>`, `<article>`, `<aside>`, `<main>` and `<ul>`. Only text
placed straight in one, before its first paragraph, is affected, not the paragraphs inside it.

**Why it matters.** Books rarely put bare text there, but one that does loses its centred, right-aligned or indented
lines. Older than 2.60. Seen in the layout tool on a PC, not on a reader.

**Where.** `ChapterHtmlSlimParser::startElement()`, where `containerTop` is made for such a container. It takes the
element's space above and the insets around it, but not its alignment and not its own side margins.

**Next step.** Give `containerTop` the element's `text-align`, as other blocks get it (`takeTextAlign()`), and its own
insets. The margins were left out on purpose: the number or bullet of a list item around the container, if it still
waits for its text, stands in that block and must not move with it. It changes the layout of ordinary books, so compare
the pages of a number of real ones before and after, and raise `SECTION_FILE_VERSION`.
