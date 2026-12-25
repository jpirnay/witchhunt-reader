# Book cache

Status: open items from the cache-clear work (#538). `lib/FsHelpers/BookCache` decides what a clear keeps
(`BookCache::Keep::ReadingState` keeps `progress.bin`, `bookmarks.bin`, `linkstack.bin`,
`koreader_syncmethod.txt` and `overrides.bin`: `BookCache::isReadingState`). The file browser, the web file manager,
WebDAV and, since #883, the OPDS download clear a book's cache through one helper, `clearBookCacheIfNeeded()`
(`src/BookCacheReset.h`, #781). A book replaced at its path keeps its reading state, whoever replaced it; one deleted
on the reader or over the web interface does not.

## TXT and Markdown

- There is no per-book Delete Book Cache for TXT/MD (the Library's Options offer it for EPUB and XTC only,
  `FileContextMenuActivity`); Settings → Clear Reading Cache covers them.
- A serial-transfer `rm` leaves the book's cache folder behind, for every format
  (`SerialTransferDevice::removeFile` does not call `clearBookCacheIfNeeded()`). A new file at that path
  then opens at the old position.

## Inconsistencies

- `BookRelocation::bookMoved` calls `Storage.removeDir` directly instead of `BookCache`
  (`src/BookRelocation.cpp`).
- `clearBookCachesInDirectory()` (`src/network/CrossPointWebServer.cpp`) is dead code: only it calls
  itself.
- Clear Reading Cache's "N items removed" also counts folders whose reading state was kept
  (`ClearCacheActivity::clearCache`).
