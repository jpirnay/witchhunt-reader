#pragma once

#include <ChunkedVector.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "BookmarkFile.h"
#include "BookmarkStore.h"

// The bookmarks of every book in one list.
// Persisted as /.crosspoint/global_bookmarks.bin; updated from a book's
// BookmarkStore as the book closes, and reconciled against the filesystem
// when GlobalBookmarksActivity opens.
//
// Never held in RAM. A change writes a new file from the old one, copying the entries it does not touch, and a screen
// reads the rows it draws (View). The index was loaded whole for either, in one block that grew with the books, and a
// book's own bookmarks were copied into it, without asking whether there was room: without it the reader restarts.
class GlobalBookmarkIndex {
 public:
  // What an entry says of its book. Its bookmarks follow it in the file.
  struct Book {
    std::string sourcePath;  // e.g. /books/foo.epub
    std::string cacheDir;    // e.g. /.crosspoint/epub_12345
    std::string title;       // display title
    bool isTxt = false;      // hint for jump dispatch
  };

  // The index as a screen reads it: 8 bytes in RAM for each book, and the texts from the card when they are asked for.
  // It is of the file as load() found it: load() again after every change. Not for two tasks at once: a screen reads
  // under its render lock.
  class View {
   public:
    // With an index that cannot be read, no books.
    void load();
    [[nodiscard]] size_t bookCount() const { return places.size(); }
    [[nodiscard]] size_t bookmarkCount(const size_t book) const { return places[book].bookmarks; }
    // These read the card. False when it does not give what load() found, or there is no such book or bookmark.
    // Bookmarks one after the other are read without going back to the first.
    bool readBook(size_t book, Book& out);
    bool readBookmark(size_t book, size_t index, Bookmark& out);
    // The book at that path, by a walk through the file.
    [[nodiscard]] std::optional<size_t> find(const std::string& sourcePath) const;
    // Closes the file, which stays open from one read to the next.
    void close();

   private:
    struct Place {
      uint32_t offset = 0;  // of the entry in the file
      uint16_t bookmarks = 0;
    };
    // The bookmark the file stands before.
    struct Next {
      size_t book;
      size_t index;
    };

    ChunkedVector<Place, 16, 512, UINT16_MAX> places;
    FsFile file;
    bool open = false;
    std::optional<Next> next;

    bool seekTo(size_t book);
  };

  // Singleton access.
  static GlobalBookmarkIndex& getInstance() { return instance; }

  // Per-book update. Replaces (or removes when empty) the entry for this source path.
  // Safe to call during BookmarkStore::save() hook.
  void upsertFromStore(const std::string& sourcePath, const std::string& cacheDir, const std::string& title, bool isTxt,
                       const std::vector<BookmarkStore::Bookmark>& bookmarks);

  // The same in two steps, for a screen that draws from the file: the new index is written beside the old one, and
  // put() gives it the old one's place, which is a matter of two renames and done under the render lock. False when
  // there is nothing to put: the index says so already, or could not be read or written.
  bool prepare(const Book& book, const std::vector<BookmarkStore::Bookmark>& bookmarks);
  void put();

  // Per-book removal. No-op if not indexed.
  void removeBySourcePath(const std::string& sourcePath);

  // A book renamed or moved on the card (BookRelocation): its entry follows it, and so does the
  // cache folder its bookmarks are read from. No-op if not indexed.
  void relocate(const std::string& oldPath, const std::string& newPath, const std::string& newCacheDir);

  // Convenience wrapper that pulls bookmarks out of a BookmarkStore and upserts.
  // Also removes the entry if the store is empty. Does nothing for a store that could not be read.
  void syncFromStore(const BookmarkStore& store, const std::string& sourcePath, const std::string& cacheDir,
                     const std::string& title, bool isTxt);

  // Walk every entry; look up sourcePath + cacheDir. Drop entries whose source file
  // is missing. Called on GlobalBookmarksActivity entry.
  // Returns true if anything changed.
  bool reconcile();

  // Whether any book has a bookmark: from what the last save learned of the file, else from its header, read once and
  // remembered.
  [[nodiscard]] bool hasAny() const;
  // Forget what hasAny() remembers, for a file changed behind the index's back. Nothing in the
  // firmware writes it except this class, so only the tests need this; a reboot forgets it too.
  void forgetFileState() { fileState = FileState::Unknown; }

 private:
  static GlobalBookmarkIndex instance;

  // Whether the file holds any entry, so that Home, which asks on every entry, reads the card once
  // per boot and not every time.
  enum class FileState : uint8_t { Unknown, Empty, HasEntries };
  mutable FileState fileState = FileState::Unknown;
  void noteFileHolds(const bool any) const { fileState = any ? FileState::HasEntries : FileState::Empty; }

  uint16_t preparedCount = 0;  // the entries of the file prepare() wrote

  // Writes the new file beside the old one: `count` entries, whose bytes `body(old, out)` writes.
  template <typename Body>
  bool writeNew(size_t count, Body&& body);
};

#define GLOBAL_BOOKMARKS GlobalBookmarkIndex::getInstance()
