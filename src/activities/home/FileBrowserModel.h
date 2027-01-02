#pragma once

#include <FileIndex.h>
#include <LibraryIndexReader.h>
#include <LibrarySearch.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "CrossPointSettings.h"
#include "FoundRows.h"
#include "RecentBooksStore.h"

// The contents of one directory as the file browser sees them: enumerated, filtered to the
// types the browser can open, and ordered.
//
// Two interchangeable backends behind one interface. A small folder keeps its names and
// metadata in RAM and is sorted here; a folder of INDEX_THRESHOLD entries or more builds an
// SD-backed FileIndex instead, so RAM stays bounded whatever the card holds. Should the index
// fail to build (an SD write error), the folder is listed in RAM as far as the heap has room
// for, and no further. Both present the same entry-name form -- a trailing '/' marks a
// directory -- so nothing above this class has to know which one is live.
//
// Deliberately free of rendering, input and activity transitions: it answers "what is in this
// directory, in what order", and leaves what a row MEANS to the activity. That is also why the
// path is set rather than walked -- computing the parent or a child path is navigation, and
// navigation stays with the screen.
class BuildArena;
namespace LibraryOrder {
struct BookKey;
}

class FileBrowserModel {
 public:
  // Books = the books the reader can open, and nothing else: images and the sidecars beside a
  // book (its cover, its .opf) are left out, which is what keeps an OPDS download to one row;
  // AllFiles = every file on the card, for housekeeping;
  // PickFirmware = .bin only;
  // PickFolder = directories only, for choosing a destination to move a file into.
  // Recents lists the books lately opened, newest first, from wherever they are on the card --
  // the Recent Books screen. Its rows are paths, as a card-wide search's are.
  // Added lists the books added to the card most recently (the book index's New); Authors lists the
  // book index's authors and, once one is opened, that author's books. Both read the index that
  // LibraryBuilder keeps.
  enum class Mode { Books, AllFiles, PickFirmware, PickFolder, Recents, Added, Authors };

  // Whether the reader can open this file: a book, or an image for the viewer. Listing is the
  // mode's business; this is what selecting a row can do with it.
  [[nodiscard]] static bool isOpenable(std::string_view filename);

  // Books in `dirPath` and every folder below it, by the same rules Browse Files lists them: the
  // reader's book types, hidden entries only when they are shown. A folder card's number.
  //
  // Walks the tree, so it is for the loop task, not a frame being drawn. Stops at
  // MAX_COUNTED_BOOKS (the card then says "999+"), and gives up -- returning -1 -- when the reader
  // presses a button (CooperativeAbort), so a deep tree never holds up the screen; the caller asks
  // again later.
  //
  // Every folder it finishes is remembered for the session (FolderCountMemo, 64 of them), and
  // forgotten when the card changes (HalStorage::contentGeneration) or hidden entries are shown
  // or hidden: a folder seen again is not walked again, and a count interrupted by a press picks
  // up past the folders it finished.
  static constexpr int MAX_COUNTED_BOOKS = 999;
  [[nodiscard]] static int countBooksBelow(const std::string& dirPath);
  // The remembered count for `dirPath`, without walking anything; -1 when there is none.
  [[nodiscard]] static int knownBooksBelow(const std::string& dirPath);

  explicit FileBrowserModel(Mode mode = Mode::Books);

  [[nodiscard]] Mode getMode() const { return mode; }
  // Switches what is listed -- the Library's tabs -- letting go of everything the old mode held. The
  // folder path is kept; load() reads the new rows.
  void setMode(const Mode newMode) {
    clear();
    mode = newMode;
  }

  // The directory currently enumerated. setPath() only records it; call load() to re-read.
  [[nodiscard]] const std::string& path() const { return basepath; }
  // Changing directory ends any search: a filter is about the folder it was run in, and
  // carrying it into the next one silently hides most of what is there.
  void setPath(std::string newPath) {
    basepath = newPath.empty() ? "/" : std::move(newPath);
    filterQuery.clear();
    matches.clear();
    clearDeepSearch();
    releaseSearchIndex();
  }

  // Called at most once a load(), as soon as it turns out slow: a folder's SD index is about to be built, seconds for a
  // few hundred entries on a C3 with nothing new on screen. The Library shows its busy indicator from it. A load that
  // lists a small folder, or one whose index is current, calls nothing.
  using SlowLoadNotice = void (*)(void* user);
  void setSlowLoadNotice(const SlowLoadNotice notice, void* user) {
    slowLoadNotice = notice;
    slowLoadNoticeUser = user;
  }

  // Re-read the directory: filter, then either build the SD index or sort in RAM. In Recents,
  // re-read the recent-books list instead.
  void load();
  // Release both backends. Called on the way out so a browser sitting on the activity stack
  // is not holding a folder's worth of names, or an open index file.
  void clear();

  // Rows presented, in display order.
  [[nodiscard]] size_t entryCount() const;
  // The row's name in the canonical form: a trailing '/' marks a directory. Out-of-range or an
  // index read failure gives "". Non-const: the SD-index backend streams from the open file.
  std::string entryName(size_t displayIndex);
  // Display index of `name` (canonical form), or entryCount() when it is not present.
  size_t findEntry(const std::string& name);

  // Narrow the rows to those whose name contains `query`, in either case and, in Greek, with or
  // without its accents (utf8SearchFold). "" clears it. In Books, a book whose title, authors or series
  // have every word of the query stays too, as far as the book index knows it.
  //
  // A filter belongs here rather than in the screen because this class already answers "what is
  // in this directory, in what order", and because doing it here means both backends get it: the
  // match list is built through entryName(), so the SD-indexed folders that most need searching
  // are exactly the ones it works on.
  //
  // Applied once, on demand, not per keystroke. On the indexed backend building the list reads
  // every name from the index file, which is fine as the cost of pressing Search and much too
  // much to pay on each letter typed.
  void setFilter(std::string query);
  [[nodiscard]] const std::string& filter() const { return filterQuery; }
  [[nodiscard]] bool isFiltered() const { return !filterQuery.empty(); }
  // Rows the folder holds regardless of the filter. For telling someone their search matched
  // nothing in a folder that is not itself empty.
  [[nodiscard]] size_t unfilteredEntryCount() const;

  // Search every folder under the current path, not just this one.
  //
  // Walks the tree once, on demand, and keeps the paths that match. No index for the names: FAT
  // gives no change notification, so an index would have to re-walk the tree to know whether it
  // was still true -- which is the walk it was meant to save. Walking when asked is always
  // correct and costs nothing when nobody asks.
  //
  // In Books, the books whose title, authors or series match come first. A name on the card does not
  // say those, so they are looked up in the book index New and Authors keep: a book it does not hold
  // yet is found by its name alone, until the index catches up (refreshSearch()).
  //
  // Results are paths relative to the search root, so two books of the same name in different
  // folders can be told apart. They are kept on the card (FoundPaths), however many there are.
  //
  // Every folder is walked, which on a card of two thousand books takes half a minute on an X3:
  // `stop` is asked before each entry, and once it says true the search ends with what it has
  // found. Returns whether it was stopped.
  using StopAsked = bool (*)(void* user);
  bool searchEverywhere(const std::string& query, StopAsked stop = nullptr, void* user = nullptr);
  [[nodiscard]] bool isDeepSearch() const { return deepSearch; }
  // A search in Books, either kind: its rows come from the book index too.
  [[nodiscard]] bool searchesIndex() const { return mode == Mode::Books && (deepSearch || isFiltered()); }
  // The book index was built again while a search shows: what the search has from it, anew. The names found stay.
  void refreshSearch();
  // What a row found by its title, author or series is: "Pride and Prejudice \u00b7 Jane Austen". "" for any other.
  std::string foundAs(size_t displayIndex);
  // The rows are paths from all over the card -- a card-wide search, or Recents -- rather than
  // one folder's entries.
  [[nodiscard]] bool listsPaths() const {
    return deepSearch || mode == Mode::Recents || mode == Mode::Added || (mode == Mode::Authors && openAuthorRow >= 0);
  }

  // A readable book's filename, by the rule Browse Files lists books with; for the library builder.
  static bool isBookName(const char* name);

  // Authors mode, showing the author list rather than one author's books.
  [[nodiscard]] bool atAuthorList() const { return mode == Mode::Authors && openAuthorRow < 0; }
  // Shows the books of the author at `row` of the author list, by series, series index and title.
  // False when there is no such row.
  bool openAuthor(size_t row);
  // Back from an author's books to the author list; returns the row of the author that was open.
  size_t closeAuthor();
  // Opens the author whose hash is `hash`, after load(): how a return from a book, or a tab switched
  // back to, finds the author it left. False when the index has no such author.
  bool openAuthorByHash(uint32_t hash);
  // The open author's name as its row shows it; "" at the author list.
  std::string openAuthorName();
  // The open author's hash, for openAuthorByHash(); meaningful only while !atAuthorList().
  [[nodiscard]] uint32_t openAuthorKey() const { return openAuthorHash; }
  // A row of the author list: its books, and its author hash (library::AUTHOR_UNKNOWN and
  // AUTHOR_PENDING gather books with no author and books not indexed yet).
  bool authorAt(size_t row, uint16_t& books, uint32_t& hash);
  // Where an author's books are put in order: the screen's lent framebuffer, if it holds it at that
  // moment (nullptr when not, and the books keep the index's order). Asked on the loop task only.
  using ScratchSource = BuildArena* (*)(void* user);
  void setScratchSource(const ScratchSource source, void* user) {
    scratchSource = source;
    scratchUser = user;
  }
  // The book index New and Authors read. Let go before the builder replaces it; load() reopens it.
  void releaseIndex();
  [[nodiscard]] const LibraryIndexReader& index() const { return bookIndex; }
  // Set when the list ends before what there is to list: how many entries it ends after. A search was stopped, or the
  // card did not take all it found; a folder without an index was listed only as far as the heap had room; or the book
  // index left books out, and then the count is the index's books, not New's or Authors' rows; in an opened author's
  // list, that author's books.
  [[nodiscard]] std::optional<size_t> cutOffAt() const;
  // A card-wide search found books and the card took none of them, or a normal folder failed to read
  // with zero entries kept: not the same as an empty folder.
  [[nodiscard]] bool resultsLost() const {
    return (deepSearch && (deepResults.cut() || titledResults.cut()) && entryCount() == 0) ||
           (!deepSearch && !usesIndex() && listingCut && files.empty());
  }
  // Absolute path for a row, whichever mode is live. The caller no longer composes it.
  [[nodiscard]] std::string entryFullPath(size_t displayIndex);
  // The row's file size in bytes, or 0 when not known: a directory, a card-wide search result
  // (the walk keeps paths only), or an index read failure.
  [[nodiscard]] uint32_t entrySize(size_t displayIndex);
  // A book of the card-wide search was moved to `to`, or deleted (""): its row follows it, and goes where the search
  // would not find it any more. load() reads the folder below the results, not the results. Nothing in other lists.
  void resultMoved(const std::string& from, const std::string& to);
  // Ends a card-wide search and returns the browser to the folder it was started from.
  void clearSearch() {
    clearDeepSearch();
    releaseSearchIndex();
  }
  // Folder holding a result row, relative to the search root ("" when it sat at the root).
  [[nodiscard]] std::string resultFolder(size_t displayIndex);

  [[nodiscard]] CrossPointSettings::FILE_SORT_MODE getSortMode() const { return sortMode; }
  [[nodiscard]] CrossPointSettings::FILE_SORT_DIRECTION getSortDirection() const { return sortDirection; }
  void setSort(const CrossPointSettings::FILE_SORT_MODE mode, const CrossPointSettings::FILE_SORT_DIRECTION direction) {
    sortMode = mode;
    sortDirection = direction;
  }
  // Re-order the rows already in RAM without re-reading the directory. Does nothing while the
  // SD index is live: that one bakes its order in at build time, so a sort change there needs
  // load(). usesIndex() is how the caller tells the two apart.
  void resort();
  [[nodiscard]] bool usesIndex() const { return fileIndex != nullptr; }

 private:
  // At or above this many entries, the folder moves to the SD-backed index. Reading a folder
  // keeps no more names than this: past it the entries are only counted, and the index lists them.
  static constexpr size_t INDEX_THRESHOLD = 64;

  // Backend row indices that match the filter, in display order. Empty and unused when no
  // filter is set, so an unfiltered browser costs nothing.
  std::string filterQuery;
  FoundRows matches;

  // Card-wide search results: paths relative to deepRoot. Kept only while one is on screen;
  // cleared with everything else in clear() and on any directory change.
  bool deepSearch = false;
  bool deepStopped = false;
  bool deepUnread = false;  // a folder below was not read to its end, or lies deeper than the search goes
  std::string deepRoot;     // "/" for Recents, Added and an author's books
  std::string deepQuery;
  FoundPaths titledResults;   // the books found in the book index, listed first, each noted as what it is
  FoundPaths deepResults;     // the names found on the card
  bool indexLeftOut = false;  // the book index did not say of every book whether the search finds it
  enum class Verify : uint8_t { No, Yes };
  // The books the index finds for `query` into titledResults: below deepRoot, not found by their names, and with
  // Verify::Yes still on the card. True when `stop` ended it.
  bool searchIndex(const std::string& query, Verify verify, StopAsked stop, void* user);
  // The books in this folder that the index finds for the filter: a hash of each one's name.
  void searchIndexHere(FoundRows& nameHashes);
  uint32_t titledStamp = 0;  // of what searchIndexHere() found last
  // `matches` made of the rows whose name matches or is among `titled`. Reads every name of the folder.
  void matchRows(FoundRows& titled);
  LibrarySearch::End eachInIndex(const std::string& query, LibrarySearch::Take take, void* user);
  void releaseSearchIndex() {
    if (mode == Mode::Books) bookIndex.close();
  }
  // The Added list, paths as Recents': at most library::NEW_COUNT.
  std::vector<std::string> addedBooks;
  void rebuildMatches();
  void clearDeepSearch() {
    deepSearch = false;
    deepStopped = false;
    deepUnread = false;
    indexLeftOut = false;
    std::string().swap(deepQuery);
    titledResults.clear();
    deepResults.clear();
    std::vector<std::string>().swap(addedBooks);
    deepRoot.clear();
    recentCount = 0;
    recentWindowStart = 0;
    std::vector<RecentBooksStore::Row>().swap(recentWindow);
  }

  // Recents, streamed from recent-books.bin: a window of kRecentWindow rows at a time (RecentBooksStore::rowsBefore),
  // so a list of a hundred books holds no more than those. A window starts at a multiple of kRecentWindow; the one
  // after the window on hand reads on from its last row, any other is walked to from the newest.
  static constexpr size_t kRecentWindow = 16;
  size_t recentCount = 0;
  size_t recentWindowStart = 0;
  std::vector<RecentBooksStore::Row> recentWindow;
  [[nodiscard]] bool streamsRecents() const { return mode == Mode::Recents && !deepSearch; }
  // The window holding row `displayIndex`, read if it is not on hand. False past the list's end.
  bool ensureRecentRow(size_t displayIndex);
  // entryName() without the filter indirection: what the live backend holds at that row.
  std::string backendEntryName(size_t backendIndex);

  // What the browser lists, in the mode it was opened in. Both the in-RAM enumeration and the
  // index build/staleness scan go through these, so the two backends cannot disagree about
  // what the folder contains.
  //
  // One function per mode rather than one taking a Mode, because FileIndex::AcceptFn is a bare
  // function pointer with no user data: indexFilter() hands over the one that matches, with the
  // id that keeps its index file apart from the other modes'.
  static bool acceptForBooks(const char* name, bool isDir, HalFile& entry);
  static bool acceptForAllFiles(const char* name, bool isDir, HalFile& entry);
  static bool acceptForFirmware(const char* name, bool isDir, HalFile& entry);
  static bool acceptForFolders(const char* name, bool isDir, HalFile& entry);
  [[nodiscard]] bool acceptEntry(const char* name, bool isDir, HalFile& entry) const;
  struct IndexFilter {
    FileIndex::AcceptFn accept;
    uint8_t id;
  };
  [[nodiscard]] IndexFilter indexFilter() const;

  // Reads the directory into the in-RAM backend: keeps the first `keep` entries it accepts and
  // only counts the rest, and with a `heapFloor` keeps none once free heap falls below it.
  // Returns how many entries it accepted in all, or stops at `stopAt` of them.
  size_t readDirectory(size_t keep, uint32_t heapFloor, size_t stopAt = SIZE_MAX);
  // How many of a folder's `entries` the in-RAM backend has room for on the heap as it is now:
  // the listing for a folder whose index could not be built. SIZE_MAX: as many as there is room for.
  static size_t ramListingRoom(size_t entries);
  // Lets go of the in-RAM backend's names and metadata, capacity included.
  void releaseRamListing();
  bool openIndex();
  void loadRecents();
  bool indexEntryAt(size_t displayIndex, FileIndex::Entry& out);

  void loadAdded();
  void loadAuthors();
  void orderAuthorBooks();
  static bool bookKey(void* self, uint16_t record, LibraryOrder::BookKey& key);
  ScratchSource scratchSource = nullptr;
  void* scratchUser = nullptr;
  std::string authorRowName(size_t row);
  std::string authorBookName(size_t row);

  LibraryIndexReader bookIndex;
  int openAuthorRow = -1;
  uint32_t openAuthorHash = 0;        // to find the open author again after the index is rebuilt
  std::vector<uint16_t> authorBooks;  // the open author's records, in display order

  Mode mode = Mode::Books;
  std::string basepath = "/";

  // In-RAM backend: names plus the metadata the date/size sorts need, index-aligned.
  std::vector<std::string> files;
  std::vector<uint32_t> fileSizes;      // cached file sizes (0 for directories)
  std::vector<uint32_t> fileDateTimes;  // cached FAT date/time pairs
  bool listingCut = false;              // the folder has more entries than these, or may have

  // SD backend: null for small folders, active for INDEX_THRESHOLD+ entries.
  std::unique_ptr<FileIndex> fileIndex;

  SlowLoadNotice slowLoadNotice = nullptr;
  void* slowLoadNoticeUser = nullptr;
  bool slowLoadNoticed = false;  // this load() has called it
  void noteSlowLoad();
  static void noteSlowLoadFrom(void* model) { static_cast<FileBrowserModel*>(model)->noteSlowLoad(); }

  // Per-session, not persisted. Visibility toggles (showHiddenFiles / showFileExtensions)
  // live in SETTINGS.
  CrossPointSettings::FILE_SORT_MODE sortMode = CrossPointSettings::SORT_BY_NAME;
  CrossPointSettings::FILE_SORT_DIRECTION sortDirection = CrossPointSettings::SORT_ASCENDING;
};
