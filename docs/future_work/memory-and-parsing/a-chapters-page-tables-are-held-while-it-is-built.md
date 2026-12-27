# A chapter's page tables are held while it is built

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** A chapter being laid out holds two tables with an entry for every page. A book in one very long file is
therefore cut where memory ends, and at 10,000 pages on every board. 2.60 says at the cut that the rest is missing, and
does not mark such a book as finished.

**Why it matters.** Rare: by calculation it takes about 5,500 pages, or 3.4 MB of text in one file, on an X3.

**Where.** `lut` in `Section.cpp` (4 bytes a page), `paragraphLutPerPage` in `ChapterHtmlSlimParser.h`,
`Page::MAX_PAGES_PER_SECTION`, `ChapterHtmlSlimParser::stopOnFullPageTable()`.

**Next step.** Write both tables to a scratch file beside the section while the pages are written, as the anchors are
already, and copy them behind the pages at the end; hold only the last entries. The section format can stay. Whether
10,000 pages stay the limit is then a decision of its own.
