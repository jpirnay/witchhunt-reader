# Naming older bookmarks writes the whole file each time

Part of [Lists that stop or are held whole](../lists-from-the-card.md). Planned for: 2.61.

**What is open.** A bookmark from an older firmware, or one set while its chapter was still being laid out, gets its place
in the book's text later, one bookmark at a time while the reader is idle. Each one writes the book's bookmark file anew.

**Why it matters.** With 5,000 bookmarks on a Murphy M3, a page turn meanwhile took 4.0 s instead of 1.0 s, and closing the
book 8.1 s. With 600 the page turn took 1.4 s. It happens once for each bookmark. Nothing is lost, and few books have
thousands.

**Where.** `StarAnchoring::parse()` changes one bookmark through `changeStar()` (`src/StarAnchoring.cpp`), and
`BookmarkStore::change()` writes the file. `settleSome()` beside it already changes many in one pass.

**What was tried.** Measured with #1431; the figures are in its text.

**Next step.** Keep a few names and write them together: a fixed number, so that nothing grows with the book, written when
it is full, when the chapter changes and when the book is closed. On the way, correct the comment in
`EpubReaderActivity::onExit()` that names `syncFromStore()`, which no longer exists.
