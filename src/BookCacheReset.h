#pragma once

#include <BookCache.h>
#include <FolderWalk.h>
#include <WString.h>

#include <cstdint>
#include <string>

// What the reader keeps for a book at a path (position, bookmarks, laid-out chapters, covers and
// thumbnails) is about the bytes that were there. Whatever writes, replaces or removes a file calls
// this once the change is made: the device's file browser (delete, Delete cache), the web file
// manager (upload, fetch, delete) and WebDAV (PUT, COPY, MOVE onto a file, DELETE).
// The USB Transfer screen (upload, remove) does too.
//  - For a book (EPUB, XTC, TXT, Markdown) it clears the book's cache folder as `keep` says. A file
//    written at the path keeps the reading state: it is a newer copy of the book far more often than
//    another book under its name, and a position or a bookmark past the new one's end is refused
//    where it is read. (User decision 2026-12-11, prompted by matcha-reader #825 by Eszter Schuffert,
//    itself inspired by cappuccino8080's matcha-reader fork.) A file removed takes the reading state
//    with it, so nothing is left for another book to find.
//  - For a cover sidecar ("book.jpg" beside "book.epub") it drops only that book's cached covers
//    and thumbnails, which were drawn from the old cover; the book's reading state and layout stay.
// Anything else is left alone.
//
// One helper for every caller: the file browser and WebDAV each kept a narrower copy. The browser's
// left TXT and Markdown caches behind, so a new file at the path of a deleted one opened at the old
// position with the old bookmarks; WebDAV's left a replaced cover's thumbnails.
//
// `removal` is BookCache::Removal::SetAside for a caller whose host waits for an answer; it then sees to
// BookCache::sweepSetAside() itself.
void clearBookCacheIfNeeded(const std::string& path, BookCache::Keep keep,
                            BookCache::Removal removal = BookCache::Removal::Now);

inline void clearBookCacheIfNeeded(const String& path, const BookCache::Keep keep) {
  clearBookCacheIfNeeded(std::string(path.c_str(), path.length()), keep);
}

// FileReplace::replace() for a file somebody sends to the card, before the clear above. "Dune.epub" takes the place of
// "dune.epub", one name on FAT, but what the reader keeps for a book goes by its path as spelled: it goes along to the
// new spelling (BookRelocation::bookMoved()). It used to stay behind, and the new copy opened at its first page.
bool replaceBookFile(const std::string& fromPath, const std::string& destPath);

// The two halves of it, for a caller whose file is put in place elsewhere: `path` as the card spells its last name,
// empty when there is nothing, asked before; and, after, the move from there to `path`.
std::string spellingOnCard(const std::string& path);
void bookRespelled(const std::string& before, const std::string& path);

// Removes the file or the folder at `path`, a folder with everything in it, and clears what the reader kept for each
// book that went. False when something could not be removed: what is left is still there, its caches too.
bool removeWithBookCaches(const std::string& path, BookCache::Removal removal = BookCache::Removal::Now);

// The same for a folder, hidden files too (FolderWalk::removeTree), for a caller somebody waits for: once `budgetMs`
// are over it stops after the file it is at and answers More, and the same call again goes on. 0: until it is done.
FolderWalk::Removal removeFolderWithBookCaches(const std::string& path, uint32_t budgetMs = 0,
                                               BookCache::Removal removal = BookCache::Removal::Now);
