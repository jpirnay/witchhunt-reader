#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "BookmarkFile.h"
#include "BookmarkStore.h"

// The bookmarks of every book in one list.
// Persisted as /.crosspoint/global_bookmarks.bin; updated from a book's
// BookmarkStore as the book closes, and reconciled against the filesystem
// when GlobalBookmarksActivity opens. A book that was not closed (a crash, an empty battery) is listed at the first
// use after the start: noteChange().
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

  // The home screen's bookmark list as rows: each book with bookmarks gives a heading, then one row per bookmark.
  //
  // Of any size: what is held does not grow with the books or the bookmarks. It is where every n-th book starts, n
  // growing with the books, and a Reader walks the file from there to the row it is asked for.
  // It is of the file as load() found it: load() again after every change.
  class View {
   public:
    struct Row {
      uint32_t book = 0;         // tells the books apart: where the book's entry starts in the file
      bool isHeading = false;    // the book's title
      size_t bookmarkIndex = 0;  // among that book's bookmarks (0 for a heading)
      size_t bookmarkCount = 0;  // how many the book has
    };

    View() = default;
    View(const View&) = delete;
    View& operator=(const View&) = delete;

    // With an index that cannot be read, no rows.
    void load();
    void clear();
    [[nodiscard]] int rowCount() const { return static_cast<int>(rows); }
    // False when the last load() could not read the index: no rows then says nothing about the bookmarks.
    [[nodiscard]] bool wasRead() const { return read; }
    // The row of one bookmark of the book at `sourcePath`, by a walk through the file; nothing when it is not listed.
    [[nodiscard]] std::optional<int> find(const std::string& sourcePath, size_t bookmarkIndex) const;

    // Reads rows from the card. It keeps its place in the file, so rows one after the other cost no walk, and a row of
    // the book it is at no card access. One for each task that asks: they would move each other's file.
    class Reader {
     public:
      explicit Reader(const View& view) : view(view) {}
      // Nothing for a number outside the list, or when the card does not give the row.
      std::optional<Row> at(int row);
      // The book of a row, and the bookmark of one that is no heading. False when the card does not give it.
      bool readBook(int row, Book& out);
      bool readBookmark(int row, Bookmark& out);
      // Closes the file, which stays open from one read to the next. The place is kept.
      void close();

     private:
      struct Place {
        uint32_t start = 0;          // the book's entry in the file
        uint32_t firstRow = 0;       // its heading
        uint32_t bookmarks = 0;      // how many
        uint32_t firstBookmark = 0;  // where they start in the file
      };
      const View& view;
      uint32_t loadSeen = 0;
      FsFile file;
      bool isOpen = false;
      std::optional<Place> place;
      // The bookmark that starts at `nextAt`: reading on from it skips the ones before.
      uint32_t nextAt = 0;
      uint32_t nextIndex = 0;

      bool open();
      bool goTo(uint32_t row);
      bool skipTo(uint32_t bookmarkIndex);
    };

   private:
    struct Mark {
      uint32_t offset = 0;  // of a book's entry
      uint32_t firstRow = 0;
    };
    std::array<Mark, 64> marks;
    size_t markCount = 0;
    size_t booksPerMark = 1;
    uint32_t rows = 0;
    bool read = true;
    uint32_t loads = 0;  // tells a Reader that its place is of an older file

    [[nodiscard]] const Mark& markBefore(uint32_t row) const;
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
  // The bookmarks the book's own file has, passed on one by one. False too when that file could not be read.
  bool prepareFromCard(const Book& book);
  // False when the card did not take it: the old index stands.
  bool put();

  // For a book that is open, before its changed bookmarks go into its own file: the index hears of them as the book
  // closes, and a note on the card says so until then. Written once a sitting.
  void noteChange(const Book& book);

  // Per-book removal. No-op if not indexed.
  void removeBySourcePath(const std::string& sourcePath);

  // A book renamed or moved on the card (BookRelocation): its entry follows it, and so does the
  // cache folder its bookmarks are read from. No-op if not indexed.
  void relocate(const std::string& oldPath, const std::string& newPath, const std::string& newCacheDir);

  // Convenience wrapper that pulls bookmarks out of a BookmarkStore and upserts.
  // Also removes the entry if the store is empty. Does nothing for a store that could not be read.
  // For the open book: noteChange()'s note of it goes once the index has it.
  void syncFromStore(const BookmarkStore& store, const std::string& sourcePath, const std::string& cacheDir,
                     const std::string& title, bool isTxt);

  // Walk every entry; look up sourcePath + cacheDir. Drop entries whose source file
  // is missing. Called on GlobalBookmarksActivity entry.
  // Returns true if anything changed.
  bool reconcile();

  // Whether any book has a bookmark: from what the last save learned of the file, else from its header, read once and
  // remembered. After a start it lists the book of a note first, as reconcile() does.
  [[nodiscard]] bool hasAny();
  // Forget what is remembered of the card, for files changed behind the index's back. Nothing in the
  // firmware writes them except this class, so only the tests need this; a reboot forgets it too.
  void forgetFileState() {
    fileState = FileState::Unknown;
    note = Note::Unknown;
  }

 private:
  static GlobalBookmarkIndex instance;

  // Whether the file holds any entry, so that Home, which asks on every entry, reads the card once
  // per boot and not every time.
  enum class FileState : uint8_t { Unknown, Empty, HasEntries };
  FileState fileState = FileState::Unknown;
  void noteFileHolds(const bool any) { fileState = any ? FileState::HasEntries : FileState::Empty; }

  // Whether noteChange()'s note is on the card. Unknown until it is looked for, and while the card fails: one that may
  // be there is another book's, and is neither written over nor removed before that book is listed.
  enum class Note : uint8_t { Unknown, None, OfOpenBook };
  Note note = Note::Unknown;
  void listNotedBook();
  void removeNote();

  uint16_t preparedCount = 0;  // the entries of the file prepare() wrote

  enum class Prepared : uint8_t {
    Ready,         // for put()
    NothingToPut,  // the index says so already
    Failed,
  };
  // Whether the index has it.
  bool putIfNeeded(const Prepared prepared) {
    return prepared == Prepared::NothingToPut || (prepared == Prepared::Ready && put());
  }
  // prepare() for a book with `bookmarks` bookmarks, which `write(to)` writes.
  template <typename Write>
  Prepared prepareEntry(const Book& book, size_t bookmarks, Write&& write);
  Prepared prepareEntry(const Book& book, const std::vector<BookmarkStore::Bookmark>& bookmarks);
  Prepared prepareEntryFromCard(const Book& book);
  // Writes the new file beside the old one: `count` entries, whose bytes `body(old, out)` writes.
  template <typename Body>
  bool writeNew(size_t count, Body&& body);
};

#define GLOBAL_BOOKMARKS GlobalBookmarkIndex::getInstance()
