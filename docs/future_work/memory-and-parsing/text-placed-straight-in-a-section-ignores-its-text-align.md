# Text placed straight in a `<section>` ignores the section's `text-align`

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** `<section style="text-align: right">text</section>` stands at the left. The same in a `<div>` is right. It
concerns the containers that open no paragraph of their own: `<section>`, `<article>`, `<aside>`, `<main>` and `<ul>`.
Only text placed straight in one is affected, not the paragraphs inside it.

**Why it matters.** Books rarely put bare text there, but one that does loses its centred or right-aligned lines. Older
than 2.60. Seen in the layout tool on a PC, not on a reader.

**Where.** `ChapterHtmlSlimParser::startElement()`, where `containerTop` is made for such a container. It takes the
element's spacing and the insets around it, but not its alignment.

**Next step.** One line there: give `containerTop` the element's `text-align`, as other blocks get it
(`takeTextAlign()`). It changes the layout of ordinary books, so compare the pages of a number of real ones before and
after, and raise `SECTION_FILE_VERSION`.
