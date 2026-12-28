# The note on a cut chapter covers the first lines of a page

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** When a chapter ends before the book's text does, a box at the top of the page says so ("Low memory: chapter
may be cut short" and what to turn off). It lies over the page's first lines, on the first two pages drawn of that
chapter, and stays until the next turn. Seen on a Murphy M3 (2026-12-28), where it covers two lines of text.

**Why it matters.** Those lines cannot be read there without turning back to the page later. The box itself is wanted:
without it the missing text goes unnoticed. On the chapter's last page it comes only when the reader turns on, after the
page was read.

**Where.** `CutChapterNote` (`src/activities/reader/CutChapterNote.h`) decides on which pages it stands;
`EpubReaderActivity.cpp` draws it after the page (`showTruncatedSectionHintThisRender`).

**Ideas, not tried.** Say it once on a screen of its own before the first page. Or treat the first turn after the note as
"take the box away", as the last page does the other way round. A box that goes by itself costs a refresh.

**Next step.** Choose one of them, with the text in German on the Murphy, where the box is highest.
