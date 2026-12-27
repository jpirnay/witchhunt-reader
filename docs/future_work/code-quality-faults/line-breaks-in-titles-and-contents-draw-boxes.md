# Line breaks in titles and contents draw boxes

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** When a book's contents file or its title wraps its text over lines, the line breaks and tabs are stored as
they are. A chapter name then breaks its row, and the title shows boxes. Found by reading the code (2026-12-27); not
seen on a reader.

**Why it matters.** Uncommon (books run through HTML Tidy, books made by hand), but for such a book it is so on every
screen.

**Where.** The `characterData` handlers of `TocNavParser`, `TocNcxParser` and `ContentOpfParser`
(`lib/Epub/Epub/parsers/`), and `BookMetadataCache::createTocEntry()`, which removes soft hyphens only.

**Next step.** Turn each run of blanks, tabs and line breaks into one blank in `createTocEntry()` and for page labels,
and do the same with the title. This raises `BOOK_CACHE_VERSION`, and every book is then indexed again, so do it with
the next change that raises it anyway.
