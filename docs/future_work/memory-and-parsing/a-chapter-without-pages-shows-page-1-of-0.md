# A chapter without pages shows page 1 of 0

Part of [Memory and parsing](../memory-and-parsing.md). Planned for: 2.61.

**Open.** A chapter that has no page shows its message ("Empty chapter", "Not enough memory" or "SD card error") and,
in the status bar below it, the page count "1/0". Seen on a Murphy M3 with 2.60's code (2026-12-28).

**Why it matters.** Looks only: the message is right, and the place in the book is kept (#1453).

**Where.** `EpubReaderActivity::renderNormalPass()` calls `renderStatusBar()` for such a chapter too.
`chapterPageDisplay()` takes `currentPage + 1` and a count of 0, and `BaseTheme::drawStatusBar()` writes both.

**Next step.** Leave the counter out of the status bar when the count is 0, in `drawStatusBar()`, so that every reader
and theme gets it. Look at what the chapter progress bar shows for a count of 0 at the same time.
