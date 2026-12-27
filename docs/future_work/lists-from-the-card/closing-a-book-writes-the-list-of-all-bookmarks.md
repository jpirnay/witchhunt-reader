# Closing a book with bookmarks writes the list of all bookmarks

Part of [Lists that stop or are held whole](../lists-from-the-card.md). Planned for: 2.61.

**What is open.** The list behind Bookmarks (`/.crosspoint/global_bookmarks.bin`) is written anew each time a book with
bookmarks is closed, also when none of them has changed.

**Why it matters.** The file holds the bookmarks of all books, so the more there are, the longer each closing takes, and
the card is written for nothing. The time has not been measured.

**Where.** `GlobalBookmarkIndex::listOpenBook()` (`src/GlobalBookmarkIndex.cpp`), called from
`EpubReaderActivity::onExit()`; `prepareEntry()` writes the new file without a look at what the old one says.

**What was tried.** Nothing. Found by reading the code.

**Next step.** Compare the book's entry with its bookmarks first and write only where they differ. The note of a changed
book (`noteChange()`) is not enough by itself: the closing also brings an entry back that a damaged list has lost.
