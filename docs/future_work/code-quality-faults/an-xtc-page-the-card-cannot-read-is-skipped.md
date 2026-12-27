# An XTC page the card cannot read is skipped

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** When the card fails while a page of an XTC book is drawn, nothing changes on the screen, and the page is saved
as read all the same. The next press shows the page after it. When the page cannot be opened at all, the screen says
"Memory error", also for a card error or a damaged file. Found by reading the code (2026-12-27); not seen on a reader.

**Why it matters.** Rare. The reader loses a page without a word.

**Where.** `XtcReaderActivity::renderPage()` and `render()` (`src/activities/reader/XtcReaderActivity.cpp`).

**Next step.** Let `renderPage()` return what happened (drawn, no memory, not readable), show a text for each, and save
the place only for a page that was drawn.
