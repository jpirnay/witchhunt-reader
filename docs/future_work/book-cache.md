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
