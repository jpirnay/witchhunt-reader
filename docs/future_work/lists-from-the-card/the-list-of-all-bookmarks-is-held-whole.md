# The list of all bookmarks is held whole

Part of [Lists that stop or are held whole](../lists-from-the-card.md).

**What is open.** `GlobalBookmarkIndex` reads all of `global_bookmarks.bin` into memory, every book with every bookmark
and its text, for the Bookmarks screen and for each change: a book closed with new bookmarks, a book moved or deleted.
Where the heap has no room it is not loaded, and the change is not made in the index. A file of more than 1,000 books is
taken for damaged, and none of its books are read.

**Why it matters.** Bookmarks collect over years, and an X3 has the least room for them right after a book, when the
index is updated. The bookmarks themselves are safe: each book's own `bookmarks.bin` holds them.

**Where.** `GlobalBookmarkIndex::load`, `readEntries`, `readEntry`, `save` (`src/GlobalBookmarkIndex.cpp`); the readers of
`getEntries()`, all in `src/activities/home/GlobalBookmarksActivity.cpp` and `BookmarkRows`.

**What was tried.** Nothing yet.

**Next step.** Two parts that can ship apart:

1. Changes without loading: copy the old file to a new one entry by entry, with the one book replaced, left out or
   added, and put it in place through `FileReplace`. One entry is in memory at a time.
2. The screen reads a window: a first pass notes each book's place in the file and its number of bookmarks (6 bytes a
   book), and the rows on screen are read from there.
