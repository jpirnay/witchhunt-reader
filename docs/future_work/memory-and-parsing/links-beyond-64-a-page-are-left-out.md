# Links beyond 64 a page are left out

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** A page keeps 64 links. A later one is not in the list of the page's links and does not answer a tap. A link
whose address is longer than 95 bytes is left out as well.

**Why it matters.** Indexes at the end of a book. Measured in the files (not on a reader): two files of Project
Gutenberg's War and Peace come to about 100 links on a page's worth of text.

**Where.** `Page::MAX_FOOTNOTES_PER_PAGE` (`Page.h`; 64 of them are 8 KB in one block), `FOOTNOTE_HREF_LEN`
(`FootnoteEntry.h`), `kMaxTargets` (`src/components/themes/TapTargets.h`).

**Next step.** Records of their own length, so that a short address takes little and a long one fits, written with the
page and read by window for the list and by position for a tap. Changes the section's version.
