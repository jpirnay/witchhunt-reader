# Page Forward as an action stops at the last page of an XTC book

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: 2.60 or 2.61, not decided
yet.

**Open.** When Page Forward is given to a key or a gesture as an action, it does not leave the last page of an XTC book.
The end screen does not come, and the book is not marked as finished. The plain page keys work. On the end screen, the
action for ten pages forward goes back a page. Found by reading the code (2026-12-27); not seen on a reader.

**Why it matters.** Everyone who set such an action and reads XTC books meets it at the end of each book.

**Where.** `XtcReaderActivity::onButtonAction()` (`src/activities/reader/XtcReaderActivity.cpp`) turns only while
`currentPage + 1` is below the page count; `loop()` lets the page reach the count, which is the end screen. The EPUB
reader sends the action through its `pageTurn()`.

**Next step.** One function for a page turn, used by `loop()` and by `onButtonAction()`.
