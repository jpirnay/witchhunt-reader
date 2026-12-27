# Lists that stop or are held whole

The open items are one file each in [lists-from-the-card/](lists-from-the-card/). A PR that closes an item deletes its
file, and a follow-up it finds goes into a new file. Neither touches this page or this topic's row in
[README.md](README.md).

Some lists are as long as the card, a book or a server makes them. The rule (`.skills/SKILL.md`, "Memory"): pass such a
list on entry by entry, or keep it on the card and read a window of it; a limit that stays must say on screen that there
is more. A search through the firmware on 2026-12-26 judged every limit by that rule. Most stand: they guard a page, a
frame or the time a step takes, and say so, or nobody reaches them. The items here are the lists that could be whole and
are not yet.

## Mechanisms to use

- **A window of an index file on the card:** `FileIndex` (`lib/FileIndex/`) for a folder of 64 entries or more, and
  `RecentBooksStore::rowsBefore()` for the recent books, 16 rows at a time.
- **Paths or numbers written as they are found, read back by row:** `FoundPaths` and `FoundRows`
  (`src/activities/home/FoundRows.h`), the searches of the file browser.
- **Hits written as they are found, read back by number:** `BookSearch::HitFile`
  (`lib/Epub/Epub/BookSearchHitFile.h`), records of one size, the search of an open book.
- **A long answer over Wi-Fi without holding it:** `ChunkedJsonArray`, used by the web server's lists.

## What is not worth lifting

The search of an open book (1,000 hits), the recent books (100) and the count on a folder's card (999) stay: each says
on screen that there is more, or is meant to be that long.
