# Book cache

Status: open items from the cache-clear work (#538). `lib/FsHelpers/BookCache` decides what a clear keeps
(`BookCache::Keep::ReadingState` keeps `progress.bin`, `bookmarks.bin`, `linkstack.bin`, `kosync_push.bin`,
`koreader_syncmethod.txt`, `overrides.bin` and an old `index.bin`: `BookCache::isReadingState`). The file browser, the
web file manager, WebDAV, the USB Transfer screen and, since #883, the OPDS download clear a book's cache through one
helper, `clearBookCacheIfNeeded()` (`src/BookCacheReset.h`, #781). A book replaced at its path keeps its reading state,
whoever replaced it; one deleted on the reader, over the web interface or over USB Transfer does not.

## TXT and Markdown

- There is no per-book Delete Book Cache for TXT/MD (the Library's Options offer it for EPUB and XTC only,
  `FileContextMenuActivity`); Settings → Clear Reading Cache covers them.

## Inconsistencies

- `BookRelocation::bookMoved` calls `Storage.removeDir` directly instead of `BookCache`
  (`src/BookRelocation.cpp`).
- `clearBookCachesInDirectory()` (`src/network/CrossPointWebServer.cpp`) is dead code: only it calls
  itself.
- Clear Reading Cache's "N items removed" also counts folders whose reading state was kept
  (`ClearCacheActivity::clearCache`).

## A waiting place can meet another book

Planned for: 2.61, only if somebody reports it. When a program on the computer sets a book aside to replace it
(`A.epub` becomes `A.epub.bak`), its place in the book waits under the old name (#1383). A different book that gets the
name before it was ever opened then opens at that place. Deleting the `.bak` file leaves the waiting place on the card.

- Where: `BookRelocation::bookMoved()` (`src/BookRelocation.cpp`).
- Next step: keep the book's size with the waiting place and compare it at the first open.

## Folders under two names: what #1379 leaves

Planned for: 2.61.

- The reading places of the books under a deleted second name of a folder stay on the card, unused.
- After a power cut in the very last step of a folder's rename the folder has one name and keeps the mark of two.
  Deleting it later does not free its space until a computer checks the card.
- A WebDAV client that deletes a folder file by file still empties both names ([file-transfer.md](file-transfer.md)).

## No host test for a new spelling of a name

Planned for: 2.61. A book sent as `A.epub` where the card has `a.epub` keeps its reading place. USB Transfer and WebDAV
have a test for that; the browser upload, a plugin's download and the catalog's download have none.
