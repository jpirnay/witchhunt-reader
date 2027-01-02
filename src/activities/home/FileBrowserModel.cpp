#include "FileBrowserModel.h"

#include <Arduino.h>
#include <CooperativeAbort.h>
#include <FirmwareFiles.h>
#include <FsHelpers.h>
#include <HalStorage.h>
#include <HalSystem.h>
#include <I18n.h>
#include <LibraryKeys.h>
#include <LibraryOrder.h>
#include <LibrarySearch.h>
#include <Logging.h>
#include <Memory.h>
#include <ProtectedPaths.h>
#include <Utf8.h>

#include <algorithm>
#include <bitset>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <optional>

#include "BookDetails.h"
#include "FolderCountMemo.h"
#include "FolderSearch.h"
#include "LibraryFreshness.h"
#include "RecentBooksStore.h"

// Where the searches keep what they found. Named as a book's folder is, so that the storage layer holds it open and
// finds its files without a walk through /.crosspoint (HeldFolder, lib/hal/HalStorage.cpp). A host test gives its own.
#ifndef SEARCH_RESULTS_DIR
#define SEARCH_RESULTS_DIR "/.crosspoint/search_0"
#endif

namespace {

// A browser's own files. Two can be there at once, the folder picker of "Move to folder" over the browser it was asked
// from, but never two of one kind.
struct SearchFiles {
  const char* rows;    // the matches in one folder
  const char* paths;   // the matches of a card-wide search
  const char* starts;  // and where each of them starts
};
constexpr SearchFiles SEARCH_FILES[] = {
    {SEARCH_RESULTS_DIR "/library.row", SEARCH_RESULTS_DIR "/library.pth", SEARCH_RESULTS_DIR "/library.idx"},
    {SEARCH_RESULTS_DIR "/files.row", SEARCH_RESULTS_DIR "/files.pth", SEARCH_RESULTS_DIR "/files.idx"},
    {SEARCH_RESULTS_DIR "/firmware.row", SEARCH_RESULTS_DIR "/firmware.pth", SEARCH_RESULTS_DIR "/firmware.idx"},
    {SEARCH_RESULTS_DIR "/folders.row", SEARCH_RESULTS_DIR "/folders.pth", SEARCH_RESULTS_DIR "/folders.idx"},
};

// What the book index finds: only the Library asks it, and there is one of that.
constexpr char TITLED_PATHS[] = SEARCH_RESULTS_DIR "/titled.pth";
constexpr char TITLED_STARTS[] = SEARCH_RESULTS_DIR "/titled.idx";
constexpr char TITLED_NAMES[] = SEARCH_RESULTS_DIR "/titled.row";

// `needle` has been through utf8SearchFold().
bool nameMatches(std::string name, const std::string& needle) {
  utf8SearchFold(name);
  return name.find(needle) != std::string::npos;
}

std::string withSlash(std::string folder) {
  if (folder.empty() || folder.back() != '/') folder += '/';
  return folder;
}

// `folder` ends with its slash. In any case, as the card takes it: a download folder typed as "/books" is the card's
// "/Books", and the index has the card's spelling.
bool isBelow(const std::string& path, const std::string& folder) {
  return path.size() > folder.size() && ProtectedPaths::startsWithIgnoreCase(path, folder);
}

// What a book found in the index is shown as: "Pride and Prejudice · Jane Austen".
std::string titleAndAuthor(const std::string& searchText) {
  std::string shown(library::searchTextLine(searchText, 0));
  const std::string_view author = library::searchTextLine(searchText, 1);
  if (!shown.empty() && !author.empty()) shown += " \u00b7 ";
  return shown.append(author);
}

const SearchFiles& searchFilesFor(const FileBrowserModel::Mode mode) {
  using Mode = FileBrowserModel::Mode;
  switch (mode) {
    case Mode::AllFiles:
      return SEARCH_FILES[1];
    case Mode::PickFirmware:
      return SEARCH_FILES[2];
    case Mode::PickFolder:
      return SEARCH_FILES[3];
    case Mode::Books:  // the Library's tabs, one browser
    case Mode::Recents:
    case Mode::Added:
    case Mode::Authors:
      break;
  }
  return SEARCH_FILES[0];
}

// Books leaves out a folder with no book anywhere below it; All files and the Move-to-folder picker
// still list it. The accept function the SD index takes has no room for context, so the folder a
// Books load() is listing lives here while that load runs -- on the loop task, one at a time. Empty
// when folders are not being checked.
std::string emptyFolderParent;
// And whether that load compares what it lists with the book index (LibraryFreshness).
bool checkUnseenEntries = false;
bool folderHasBooks(const char* name, HalFile& folder);

// The later of an entry's modified and created dates, packed as FAT (date << 16) | time: the date the
// book index records.
uint32_t latestDate(HalFile& entry) {
  uint16_t date = 0;
  uint16_t time = 0;
  uint32_t latest = 0;
  if (entry.getModifyDateTime(&date, &time)) latest = (uint32_t{date} << 16) | time;
  if (entry.getCreateDateTime(&date, &time)) latest = std::max(latest, (uint32_t{date} << 16) | time);
  return latest;
}

// Folders below the root the index's walk descends to (LibraryBuilder::MAX_DEPTH): deeper books are
// not indexed, so a listing there says nothing about the index.
constexpr int INDEXED_DEPTH = 8;

int depthOf(const std::string& path) {
  int depth = 0;
  for (size_t i = 0; i < path.size(); ++i) {
    if (path[i] != '/' && (i == 0 || path[i - 1] == '/')) ++depth;
  }
  return depth;
}

// Turns the Books filter's checks on for one load() of a Books folder.
struct BooksLoad {
  explicit BooksLoad(const std::string& folder) {
    emptyFolderParent = folder;
    if (emptyFolderParent.empty() || emptyFolderParent.back() != '/') emptyFolderParent += '/';
    checkUnseenEntries = depthOf(folder) <= INDEXED_DEPTH;
  }
  ~BooksLoad() {
    if (checkUnseenEntries) LibraryFreshness::listingDone();
    emptyFolderParent.clear();
    checkUnseenEntries = false;
  }
  BooksLoad(const BooksLoad&) = delete;
  BooksLoad& operator=(const BooksLoad&) = delete;
};

// Compares a book the listing shows, or the first one found in a folder it shows, with the book index.
// Only a book the index's walk takes (LibraryBuilder): one it leaves out would ask for a rebuild at
// every visit.
void compareBook(const std::string& folder, const char* name, HalFile& entry) {
  if (!checkUnseenEntries || depthOf(folder) > INDEXED_DEPTH) return;
  if (folder.size() + 1 + strlen(name) > library::MAX_STRING || FirmwareFiles::isEntry(folder, name, false)) return;
  LibraryFreshness::checkListedEntry(latestDate(entry));
  LibraryFreshness::checkListedBook(name, static_cast<uint32_t>(entry.fileSize()));
}

// The part of the filter that does not depend on what the browser is picking: hidden entries (when
// Show Hidden Files is off), macOS metadata (AppleDouble ._* etc.), and the FAT volume-information
// folder are never listed, whatever the mode.
bool isListableName(const char* name) {
  if (ProtectedPaths::isMacOsMetadata(name)) return false;
  if (!SETTINGS.showHiddenFiles && name[0] == '.') return false;
  return strcmp(name, "System Volume Information") != 0;
}

// What the book listings add: the firmware's own folder and the system folders hold no books, so
// they stay out even with hidden files shown, as they do in the library index. All files still
// lists .crosspoint then.
bool isBookListableName(const char* name) { return isListableName(name) && !ProtectedPaths::holdsNoBooks(name); }

// The books the reader can open. Images are not books: the viewer opens them, but in the book
// browser they are mostly covers saved beside the book they belong to, listed a second time.
bool isReadableBook(const std::string_view filename) {
  return FsHelpers::hasEpubExtension(filename) || FsHelpers::hasXtcExtension(filename) ||
         FsHelpers::hasTextBookExtension(filename);
}

bool isViewableImage(const std::string_view filename) {
  return FsHelpers::hasBmpExtension(filename) || FsHelpers::hasJpgExtension(filename) ||
         FsHelpers::hasPngExtension(filename);
}

std::string fileExtension(const std::string& name) {
  const char* dot = strrchr(name.c_str(), '.');
  if (!dot || dot == name.c_str() || name.back() == '/') {
    return "";  // directory, no extension, or dot-file
  }
  return std::string(dot + 1);
}

// The in-RAM listing of a folder whose SD index could not be built. Free heap it leaves to the
// rest of the screen: a page of rows, a cover thumbnail, the render task. The figure is the one
// crosspoint-reader PR #2385 settled on for the same listing, from the X3's observed low point.
constexpr uint32_t RAM_LISTING_HEAP_FLOOR = 24 * 1024;
// What one kept entry costs the heap: its std::string, the block its name takes (book filenames
// run 30 to 60 bytes; with the allocator's header and the heap-poisoning canaries, about 64), its
// size and date, and its row in resort()'s index.
constexpr size_t RAM_LISTING_ENTRY_BYTES = sizeof(std::string) + 64 + 2 * sizeof(uint32_t) + sizeof(size_t);
// The four per-entry arrays -- names, sizes, dates, the sort's index -- are a block each, and are
// counted as if all of them came out of the largest free one, less some slack for the allocator.
constexpr size_t RAM_LISTING_ARRAY_BYTES = sizeof(std::string) + 2 * sizeof(uint32_t) + sizeof(size_t);
constexpr uint32_t RAM_LISTING_BLOCK_SLACK = 1024;

}  // namespace

void FileBrowserModel::load() {
  // What the last load listed goes first: its names, and an index open on the old folder.
  if (mode == Mode::Recents || mode == Mode::Added || mode == Mode::Authors) {
    releaseRamListing();
  } else {
    // A folder is read into the same vectors at once: keep their capacity rather than free and regrow it.
    files.clear();
    fileSizes.clear();
    fileDateTimes.clear();
  }
  fileIndex = nullptr;
  listingCut = false;
  slowLoadNoticed = false;
  if (mode == Mode::Recents) {
    loadRecents();
    return;
  }
  if (mode == Mode::Added) {
    loadAdded();
    return;
  }
  if (mode == Mode::Authors) {
    loadAuthors();
    return;
  }

  // The enumeration below and the SD index's own scan both go through acceptForBooks.
  std::optional<BooksLoad> booksLoad;
  if (mode == Mode::Books) booksLoad.emplace(basepath);

  // A folder with an index was large when it was last listed: the index reads it, and it is not
  // counted first. Counting read every entry once more -- 0.2 s for 300 books on an X3 -- and, in
  // Books, looked inside every folder once more.
  const bool hadIndex = FileIndex::existsFor(basepath.c_str(), indexFilter().id);
  if (hadIndex && openIndex()) return;

  // Names are kept only while the folder may still turn out small. A large one is counted, and the
  // SD index then reads it for itself. Reading it into RAM first held every name, size and date as
  // well, for as long as the folder was open; and the name vector's doubling asked for one 24 KB
  // block at the 513th entry, which a heap with both framebuffers in it seldom has -- the device
  // aborted on the way into the folder.
  //
  // Based on crosspoint-reader PR #2385 (Adrian Ratiu, @10ne1), reworked for the SD index: there
  // the listing is always in RAM and is cut off at a heap floor; here only the fallback is.
  //
  // Read no further than it takes to know the folder is large: its index reads it whole next, and
  // in Books each entry here costs a walk into each folder. Reading on, a first visit to 300 author
  // folders on an X3 read them all once more, 0.4 s.
  const size_t entries = readDirectory(INDEX_THRESHOLD, 0, INDEX_THRESHOLD);
  if (entries >= INDEX_THRESHOLD) {
    releaseRamListing();
    // No index on the card: one is about to be built.
    if (!hadIndex) noteSlowLoad();
    if (!hadIndex && openIndex()) return;
    // No index (an SD write error): the folder is listed from RAM, as far as the heap has room.
    const size_t listed = readDirectory(ramListingRoom(SIZE_MAX), RAM_LISTING_HEAP_FLOOR);
    if (files.size() < listed) {
      listingCut = true;
      LOG_ERR("FBR", "Low heap: listing %u of %u entries in %s", static_cast<unsigned>(files.size()),
              static_cast<unsigned>(listed), basepath.c_str());
    }
  }
  resort();
}

size_t FileBrowserModel::readDirectory(const size_t keep, const uint32_t heapFloor, const size_t stopAt) {
  auto root = Storage.open(basepath.c_str());
  if (!root || !root.isDirectory()) {
    if (root) root.close();
    listingCut = Storage.lookUp(basepath.c_str()) == HalStorage::Found::Unknown;
    return 0;
  }

  root.rewindDirectory();

  // One block each for what is kept: grown entry by entry, every doubling asked for twice the room
  // while the old block was still held, and left it behind as a hole.
  files.reserve(keep);
  fileSizes.reserve(keep);
  fileDateTimes.reserve(keep);
  size_t room = keep;

  size_t accepted = 0;
  const auto nameBuffer = makeUniqueNoThrow<char[]>(FsHelpers::MAX_FILE_NAME_BYTES);
  if (!nameBuffer) {
    LOG_ERR("FBR", "OOM: name buffer for %s", basepath.c_str());
    root.close();
    listingCut = true;
    return 0;
  }
  char* const name = nameBuffer.get();
  for (auto file = root.openNextFile(); file; file = root.openNextFile()) {
    file.getName(name, FsHelpers::MAX_FILE_NAME_BYTES);
    const bool isDir = file.isDirectory();
    if (!acceptEntry(name, isDir, file)) {
      file.close();
      continue;
    }
    if (++accepted == stopAt) {
      file.close();
      break;
    }
    // Below the floor nothing more is kept, even should the heap recover: the list stays a prefix.
    if (files.size() < room && heapFloor > 0 && ESP.getFreeHeap() < heapFloor) room = files.size();
    if (files.size() >= room) {
      file.close();
      continue;
    }

    if (isDir) {
      std::string& dirName = files.emplace_back();
      dirName.reserve(strlen(name) + 1);  // the name and its '/' in one block
      dirName.append(name).push_back('/');
      fileSizes.push_back(0);      // directories have size 0
      fileDateTimes.push_back(0);  // will use default date
    } else {
      files.emplace_back(name);
      fileSizes.push_back(static_cast<uint32_t>(file.fileSize()));
      uint16_t fdate = 0, ftime = 0;
      file.getModifyDateTime(&fdate, &ftime);
      uint32_t combined = (static_cast<uint32_t>(fdate) << 16) | ftime;
      fileDateTimes.push_back(combined);
    }
    file.close();
  }
  if (root.listingCut()) {
    LOG_ERR("FBR", "Not read to its end: %s", basepath.c_str());
    listingCut = true;
  }
  root.close();
  return accepted;
}

size_t FileBrowserModel::ramListingRoom(const size_t entries) {
  const uint32_t freeHeap = ESP.getFreeHeap();
  const uint32_t largestBlock = ESP.getMaxAllocHeap();
  const size_t byHeap =
      freeHeap > RAM_LISTING_HEAP_FLOOR ? (freeHeap - RAM_LISTING_HEAP_FLOOR) / RAM_LISTING_ENTRY_BYTES : 0;
  const size_t byBlock =
      largestBlock > RAM_LISTING_BLOCK_SLACK ? (largestBlock - RAM_LISTING_BLOCK_SLACK) / RAM_LISTING_ARRAY_BYTES : 0;
  return std::min({entries, byHeap, byBlock});
}

void FileBrowserModel::releaseRamListing() {
  std::vector<std::string>().swap(files);
  std::vector<uint32_t>().swap(fileSizes);
  std::vector<uint32_t>().swap(fileDateTimes);
}

bool FileBrowserModel::acceptForBooks(const char* name, const bool isDir, HalFile& entry) {
  if (!isBookListableName(name)) return false;
  // Every folder is worth descending into -- but a Books folder being listed leaves out the ones with
  // no book below them. The SD index applies this to its staleness scan too, so a folder that gains
  // a book changes the index's signature and comes back.
  const bool listed =
      isDir ? emptyFolderParent.empty() || folderHasBooks(name, entry) : isReadableBook(std::string_view{name});
  // A book or folder listed here that is newer than everything the book index knows was put on the
  // card where the firmware did not see it. Here, not in the listing, because a folder with an SD
  // index is read by the index's own scan alone. The index leaves the firmware's own files out, so
  // their dates say nothing about it: a crash report newer than every book would otherwise ask for a
  // rebuild each time the root is listed.
  if (listed && !isDir) {
    compareBook(emptyFolderParent, name, entry);
  } else if (listed && checkUnseenEntries && !FirmwareFiles::isEntry(emptyFolderParent, name, isDir)) {
    LibraryFreshness::checkListedEntry(latestDate(entry));
  }
  return listed;
}

bool FileBrowserModel::isOpenable(const std::string_view filename) {
  return isReadableBook(filename) || isViewableImage(filename);
}

namespace {

// Folder counts already worked out this session (see FolderCountMemo). One table for every
// browser, so leaving Browse Files and coming back keeps them; 512 bytes, whatever the library.
// The render task reads it (a folder card being drawn) while the loop task's walk writes it.
FolderCountMemo folderCounts;
std::mutex folderCountsMutex;

int rememberedCount(const std::string& folder, const uint32_t stamp) {
  std::lock_guard<std::mutex> guard(folderCountsMutex);
  return folderCounts.find(folder, stamp);
}

void rememberCount(const std::string& folder, const int books, const uint32_t stamp) {
  std::lock_guard<std::mutex> guard(folderCountsMutex);
  folderCounts.store(folder, books, stamp);
}

// What a count depends on besides the folder: what is on the card, and whether hidden entries
// are counted (isBookListableName).
uint32_t countStamp() { return (Storage.contentGeneration() << 1) | (SETTINGS.showHiddenFiles ? 1u : 0u); }

}  // namespace

int FileBrowserModel::knownBooksBelow(const std::string& dirPath) { return rememberedCount(dirPath, countStamp()); }

namespace {

// A folder in the one a Books load() is listing: does it hold a book anywhere below? Stops at the
// first book. What the folder counts already know is used, and every folder searched to its end
// without one is recorded there as holding none -- an exact count -- so it is not walked again until
// the card changes. A press gives up, and the folder is listed. `folder` is the listing's own entry
// for it: walked through that handle, the folder is not looked up by name in its parent again.
bool folderHasBooks(const char* name, HalFile& folder) {
  FolderSearch::Rules rules;
  rules.listable = &isBookListableName;
  rules.wanted = &FileBrowserModel::isBookName;
  rules.known = [](void*, const std::string& path) { return rememberedCount(path, countStamp()); };
  rules.foundNone = [](void*, const std::string& path) { rememberCount(path, 0, countStamp()); };
  rules.found = [](void*, const std::string& path, const char* book, HalFile& entry) {
    compareBook(path, book, entry);
  };
  rules.stop = [](void*) {
    HalSystem::feedWatchdog();
    return CooperativeAbort::shouldAbortLongTask();
  };
  return FolderSearch::anyBelow(folder, emptyFolderParent + name, rules);
}

}  // namespace

// Depth first, one open directory per level -- at most MAX_DEPTH + 1 of them, however wide the
// tree -- so a folder's total is complete when its directory runs out, and is recorded then.
// A folder already in the table is added without being entered, so a count interrupted by a
// button press resumes past everything it finished, and counting a parent after a child (or the
// other way round) walks each folder once.
int FileBrowserModel::countBooksBelow(const std::string& dirPath) {
  constexpr int MAX_DEPTH = 8;  // as deep as anyone files books; a cycle-proof bound besides
  const uint32_t stamp = countStamp();
  if (const int known = rememberedCount(dirPath, stamp); known >= 0) return known;

  const CooperativeAbort::TapStopsJob tapStops;  // the row asks for its count again
  struct Level {
    HalFile dir;
    std::string path;
    int books = 0;
    bool complete = true;  // nothing below was cut off by MAX_DEPTH
  };
  std::vector<Level> levels;
  levels.reserve(MAX_DEPTH + 1);  // references into it stay valid while it grows
  {
    auto root = Storage.open(dirPath.c_str());
    if (!root || !root.isDirectory()) return 0;
    root.rewindDirectory();
    levels.push_back(Level{std::move(root), dirPath});
  }
  int counted = 0;      // every book found so far, for the cap
  bool unread = false;  // a folder on the way was not read to its end
  const auto nameBuffer = makeUniqueNoThrow<char[]>(FsHelpers::MAX_FILE_NAME_BYTES);
  if (!nameBuffer) {
    LOG_ERR("FBR", "OOM: name buffer for %s", dirPath.c_str());
    return -1;
  }
  char* const name = nameBuffer.get();
  while (true) {
    if (CooperativeAbort::shouldAbortLongTask()) return -1;  // the levels close their directories
    if (counted > MAX_COUNTED_BOOKS) {
      // More than the card can say. The folder asked about is recorded as such; the ones still
      // open below it are not finished, so they are not recorded at all.
      rememberCount(dirPath, MAX_COUNTED_BOOKS + 1, stamp);
      return MAX_COUNTED_BOOKS + 1;
    }
    Level& level = levels.back();
    auto entry = level.dir.openNextFile();
    if (!entry) {
      // This folder is done. Its total is recorded when nothing in it was cut off by depth, and
      // always for the folder asked about -- that is the number on its card. Not one a card error broke off: the next
      // look counts again.
      unread = unread || level.dir.listingCut();
      level.dir.close();
      const int books = level.books;
      const bool complete = level.complete && !unread;
      if (complete || (levels.size() == 1 && !unread)) rememberCount(level.path, books, stamp);
      levels.pop_back();
      if (levels.empty()) return std::min(books, MAX_COUNTED_BOOKS + 1);
      levels.back().books += books;
      levels.back().complete = levels.back().complete && complete;
      HalSystem::feedWatchdog();
      continue;
    }
    entry.getName(name, FsHelpers::MAX_FILE_NAME_BYTES);
    if (!isBookListableName(name)) continue;
    if (!entry.isDirectory()) {
      if (isReadableBook(std::string_view{name})) {
        ++level.books;
        ++counted;
      }
      continue;
    }
    std::string child = level.path + "/" + name;
    if (const int known = rememberedCount(child, stamp); known >= 0) {
      level.books += known;
      counted += known;
      continue;
    }
    if (levels.size() > MAX_DEPTH) {
      level.complete = false;  // deeper than we look: this total is a lower bound
      continue;
    }
    // The entry already is this folder. Opening it by path would search its parent from the first
    // entry, which in a folder of 1,800 subfolders costs 27 ms each.
    entry.rewindDirectory();
    levels.push_back(Level{std::move(entry), std::move(child)});
  }
}

bool FileBrowserModel::acceptForAllFiles(const char* name, const bool /*isDir*/, HalFile& /*entry*/) {
  return isListableName(name);
}

bool FileBrowserModel::acceptForFirmware(const char* name, const bool isDir, HalFile& /*entry*/) {
  if (!isListableName(name)) return false;
  if (isDir) return true;
  return FsHelpers::checkFileExtension(std::string_view{name}, ".bin");
}

bool FileBrowserModel::acceptForFolders(const char* name, const bool isDir, HalFile& /*entry*/) {
  // Only somewhere a file can be put. Listing the files too would be scenery to scroll past.
  return isListableName(name) && isDir;
}

bool FileBrowserModel::acceptEntry(const char* name, const bool isDir, HalFile& entry) const {
  switch (mode) {
    case Mode::PickFirmware:
      return acceptForFirmware(name, isDir, entry);
    case Mode::PickFolder:
      return acceptForFolders(name, isDir, entry);
    case Mode::AllFiles:
      return acceptForAllFiles(name, isDir, entry);
    case Mode::Books:
    case Mode::Recents:
      break;
  }
  return acceptForBooks(name, isDir, entry);
}

FileBrowserModel::FileBrowserModel(const Mode mode)
    : matches(searchFilesFor(mode).rows),
      titledResults(TITLED_PATHS, TITLED_STARTS),
      deepResults(searchFilesFor(mode).paths, searchFilesFor(mode).starts),
      mode(mode) {}

void FileBrowserModel::noteSlowLoad() {
  if (slowLoadNoticed || slowLoadNotice == nullptr) return;
  slowLoadNoticed = true;
  slowLoadNotice(slowLoadNoticeUser);
}

// A changed id costs each folder's index of that kind one rebuild. Books keeps 0, the name every
// index had before the modes kept their own.
FileBrowserModel::IndexFilter FileBrowserModel::indexFilter() const {
  switch (mode) {
    case Mode::PickFirmware:
      return {&acceptForFirmware, 2};
    case Mode::PickFolder:
      return {&acceptForFolders, 3};
    case Mode::AllFiles:
      return {&acceptForAllFiles, 1};
    case Mode::Books:
    case Mode::Recents:
      break;
  }
  return {&acceptForBooks, 0};
}

// The SD index for a folder of INDEX_THRESHOLD entries or more. False when it could not be had,
// and the folder is then listed from RAM.
bool FileBrowserModel::openIndex() {
  fileIndex = makeUniqueNoThrow<FileIndex>();
  if (!fileIndex) {
    LOG_ERR("FBR", "OOM: FileIndex for %s", basepath.c_str());
    return false;
  }
  const FileIndex::SortMode indexSortMode = static_cast<FileIndex::SortMode>(sortMode);
  const IndexFilter modeFilter = indexFilter();
  // The folder counts' stamp: what the filters' answers depend on besides the folder is the card's
  // contents and whether hidden entries are listed.
  if (!fileIndex->open(basepath.c_str(), indexSortMode, modeFilter.accept, modeFilter.id, {&noteSlowLoadFrom, this},
                       {true, countStamp()})) {
    LOG_ERR("FBR", "FileIndex build failed for %s, falling back to in-RAM sort", basepath.c_str());
    fileIndex = nullptr;
    return false;
  }
  rebuildMatches();  // the rows were just renumbered
  return true;
}

std::optional<size_t> FileBrowserModel::cutOffAt() const {
  if (mode == Mode::Added || mode == Mode::Authors) {
    if (!bookIndex.partial()) return std::nullopt;
    // One author's list counts its own rows: any book the index left out may be theirs.
    const bool authorOpen = mode == Mode::Authors && !atAuthorList();
    return authorOpen ? entryCount() : bookIndex.header().bookCount;
  }
  const bool cut = deepSearch ? deepStopped || deepUnread || indexLeftOut || deepResults.cut() || titledResults.cut()
                              : listingCut || (isFiltered() && (matches.cut() || indexLeftOut));
  if (!cut) return std::nullopt;
  return entryCount();
}

size_t FileBrowserModel::unfilteredEntryCount() const { return fileIndex ? fileIndex->totalCount() : files.size(); }

size_t FileBrowserModel::entryCount() const {
  if (mode == Mode::Authors) return atAuthorList() ? bookIndex.header().authorCount : authorBooks.size();
  if (streamsRecents()) return recentCount;
  if (listsPaths()) return deepSearch ? titledResults.size() + deepResults.size() : addedBooks.size();
  return isFiltered() ? matches.size() : unfilteredEntryCount();
}

bool FileBrowserModel::indexEntryAt(const size_t displayIndex, FileIndex::Entry& out) {
  if (!fileIndex) return false;
  const bool desc = (sortDirection == CrossPointSettings::SORT_DESCENDING);
  return fileIndex->entryAt(displayIndex, desc, out);
}

// Returns the row's name in the canonical browser form: a trailing '/' marks a
// directory. For the in-RAM backend `files` already stores this form; for the SD
// index we reconstruct it from the Entry. Out-of-range / index-read failure → "".
std::string FileBrowserModel::entryName(const size_t displayIndex) {
  if (mode == Mode::Authors) return atAuthorList() ? authorRowName(displayIndex) : authorBookName(displayIndex);
  if (streamsRecents()) {
    if (!ensureRecentRow(displayIndex)) return "";
    const std::string& bookPath = recentWindow[displayIndex - recentWindowStart].path;
    return bookPath.size() > 1 && bookPath.front() == '/' ? bookPath.substr(1) : "";
  }
  if (listsPaths()) {
    const size_t titled = titledResults.size();
    if (deepSearch)
      return displayIndex < titled ? titledResults.at(displayIndex) : deepResults.at(displayIndex - titled);
    return displayIndex < addedBooks.size() ? addedBooks[displayIndex] : "";
  }
  if (isFiltered()) {
    const uint32_t row = matches.at(displayIndex);
    return row != FoundRows::kNone ? backendEntryName(row) : "";
  }
  return backendEntryName(displayIndex);
}

std::string FileBrowserModel::backendEntryName(const size_t displayIndex) {
  FileIndex::Entry e;
  if (indexEntryAt(displayIndex, e)) {
    std::string name(e.name);
    if (e.isDir) name += '/';
    return name;
  }
  if (fileIndex || displayIndex >= files.size()) return "";  // index read failed, or OOR
  return files[displayIndex];
}

size_t FileBrowserModel::findEntry(const std::string& name) {
  if (mode == Mode::Authors) {
    const size_t count = entryCount();
    for (size_t i = 0; i < count; i++)
      if (entryName(i) == name) return i;
    return count;
  }
  if (streamsRecents()) {
    // Window by window from the newest, each the one after the last: a few reads for a hundred books.
    for (size_t i = 0; i < recentCount; i++)
      if (entryName(i) == name) return i;
    return recentCount;
  }
  if (listsPaths()) {
    if (deepSearch) {
      const size_t titled = titledResults.size();
      const size_t row = titledResults.find(name);
      return row < titled ? row : titled + deepResults.find(name);
    }
    for (size_t i = 0; i < addedBooks.size(); i++)
      if (addedBooks[i] == name) return i;
    return addedBooks.size();
  }
  if (isFiltered()) {
    for (size_t i = 0; i < matches.size(); i++)
      if (entryName(i) == name) return i;
    return matches.size();
  }
  if (fileIndex) {
    // The index stores names without the trailing '/'; strip it for the lookup.
    std::string bare = name;
    if (!bare.empty() && bare.back() == '/') bare.pop_back();
    const bool desc = (sortDirection == CrossPointSettings::SORT_DESCENDING);
    const size_t row = fileIndex->findRowByName(bare.c_str(), desc);
    return (row == SIZE_MAX) ? entryCount() : row;
  }
  for (size_t i = 0; i < files.size(); i++)
    if (files[i] == name) return i;
  return files.size();
}

void FileBrowserModel::setFilter(std::string query) {
  // Trim: a stray space from the keyboard should not be the reason nothing matches.
  while (!query.empty() && query.front() == ' ') query.erase(query.begin());
  while (!query.empty() && query.back() == ' ') query.pop_back();
  if (query == filterQuery) return;
  filterQuery = std::move(query);
  rebuildMatches();
  if (filterQuery.empty()) releaseSearchIndex();
}

void FileBrowserModel::rebuildMatches() {
  matches.clear();
  indexLeftOut = false;
  if (filterQuery.empty()) return;
  FoundRows titled(TITLED_NAMES);
  if (mode == Mode::Books) searchIndexHere(titled);
  matchRows(titled);
}

void FileBrowserModel::matchRows(FoundRows& titled) {
  matches.clear();
  // Substring match on search keys (utf8SearchFold): either case, in Latin, Greek and Cyrillic
  // alike, and a Greek name's accents not needed in the query. The lowercase mapping is the one the
  // hyphenators and the dictionary already use, so it costs no table of its own.
  std::string needle = filterQuery;
  utf8SearchFold(needle);

  // Some rows at a time, each of them compared with every hash in `titled`, which are on the card when there are many.
  // Not the other way round: the matches are to be in the rows' order.
  constexpr size_t ROWS = FoundRows::kHeld;
  uint32_t nameHashes[ROWS];
  const size_t total = unfilteredEntryCount();
  for (size_t first = 0; first < total && !matches.cut(); first += ROWS) {
    const size_t rows = std::min(ROWS, total - first);
    std::bitset<ROWS> found;
    for (size_t i = 0; i < rows; i++) {
      nameHashes[i] = 0;
      std::string name = backendEntryName(first + i);
      if (name.empty()) continue;
      if (name.back() == '/') {
        name.pop_back();  // match on the name, not the marker
      } else if (titled.size() > 0) {
        nameHashes[i] = LibraryKeys::bookIdentity(name.c_str(), 0);
      }
      found[i] = nameMatches(std::move(name), needle);
    }
    for (size_t at = 0; at < titled.size(); at++) {
      const uint32_t hash = titled.at(at);
      for (size_t i = 0; i < rows && hash != 0; i++) {
        if (nameHashes[i] == hash) found.set(i);
      }
    }
    for (size_t i = 0; i < rows; i++) {
      if (found[i]) matches.add(static_cast<uint32_t>(first + i));
    }
  }
  matches.finish();
}

LibrarySearch::End FileBrowserModel::eachInIndex(const std::string& query, const LibrarySearch::Take take, void* user) {
  if (!bookIndex.isOpen() && !bookIndex.open(library::INDEX_PATH)) return LibrarySearch::End::All;
  const LibrarySearch::End end = LibrarySearch::each(bookIndex, LibrarySearch::Query(query), take, user);
  indexLeftOut = bookIndex.partial() || end == LibrarySearch::End::Unread;
  return end;
}

// Hashes of their names, as a row has no other link to the index. Two names of one hash would list a book too many, one
// search in millions.
void FileBrowserModel::searchIndexHere(FoundRows& nameHashes) {
  struct Here {
    std::string folder;
    FoundRows& nameHashes;
    uint32_t stamp = 0;
  } here{withSlash(basepath), nameHashes};
  eachInIndex(
      filterQuery,
      [](void* user, const std::string& path, const std::string&) {
        auto& to = *static_cast<Here*>(user);
        if (isBelow(path, to.folder) && path.find('/', to.folder.size()) == std::string::npos) {
          const uint32_t hash = LibraryKeys::bookIdentity(path.c_str() + to.folder.size(), 0);
          to.nameHashes.add(hash);
          to.stamp += hash | 1;  // a sum: a new index may have the same books in another order
        }
        return !to.nameHashes.cut();
      },
      &here);
  nameHashes.finish();
  titledStamp = here.stamp;
  indexLeftOut = indexLeftOut || nameHashes.cut();
}

bool FileBrowserModel::searchIndex(const std::string& query, const Verify verify, const StopAsked stop, void* user) {
  struct Search {
    std::string needle;
    std::string root;
    Verify verify;
    StopAsked stop;
    void* user;
    FoundPaths& results;
    bool stopped = false;
  } search{query, withSlash(deepRoot), verify, stop, user, titledResults};
  utf8SearchFold(search.needle);
  eachInIndex(
      query,
      [](void* self, const std::string& path, const std::string& text) {
        auto& s = *static_cast<Search*>(self);
        HalSystem::feedWatchdog();
        s.stopped = s.stop != nullptr && s.stop(s.user);
        if (s.stopped) return false;
        if (!isBelow(path, s.root)) return true;
        // An index made with hidden files shown, and not built again yet.
        if (!SETTINGS.showHiddenFiles && path.find("/.") != std::string::npos) return true;
        // The walk finds it by its name.
        if (nameMatches(path.substr(path.rfind('/') + 1), s.needle)) return true;
        // Deleted or moved since the index was built.
        if (s.verify == Verify::Yes && !Storage.exists(path.c_str())) return true;
        s.results.add(std::string_view(path).substr(s.root.size()), titleAndAuthor(text));
        return !s.results.cut();
      },
      &search);
  titledResults.finish();
  return search.stopped;
}

void FileBrowserModel::refreshSearch() {
  if (!searchesIndex()) return;
  if (!deepSearch) {
    // A build publishes every hundred books, and reading a large folder's names again each time would hold the screen
    // up: only when the index finds other books here than it did.
    const uint32_t before = titledStamp;
    FoundRows titled(TITLED_NAMES);
    searchIndexHere(titled);
    if (titledStamp != before) matchRows(titled);
    return;
  }
  titledResults.clear();
  searchIndex(deepQuery, Verify::No, nullptr, nullptr);  // the index was made from the card a moment ago
}

std::string FileBrowserModel::foundAs(const size_t displayIndex) {
  return deepSearch && displayIndex < titledResults.size() ? titledResults.noteAt(displayIndex) : "";
}

std::string FileBrowserModel::entryFullPath(const size_t displayIndex) {
  const std::string name = entryName(displayIndex);
  if (name.empty()) return "";
  const std::string& base = listsPaths() ? deepRoot : basepath;
  std::string full = base;
  if (full.empty() || full.back() != '/') full += '/';
  full += name;
  if (!full.empty() && full.back() == '/') full.pop_back();  // directories carry a marker
  return full;
}

uint32_t FileBrowserModel::entrySize(const size_t displayIndex) {
  if (listsPaths()) return 0;
  size_t backendIndex = displayIndex;
  if (isFiltered()) {
    const uint32_t row = matches.at(displayIndex);
    if (row == FoundRows::kNone) return 0;
    backendIndex = row;
  }
  FileIndex::Entry e;
  if (indexEntryAt(backendIndex, e)) return e.isDir ? 0 : e.size;
  if (fileIndex || backendIndex >= fileSizes.size()) return 0;
  return fileSizes[backendIndex];
}

std::string FileBrowserModel::resultFolder(const size_t displayIndex) {
  if (!listsPaths() || displayIndex >= entryCount()) return "";
  const std::string rel = entryName(displayIndex);
  const size_t slash = rel.rfind('/');
  if (slash == std::string::npos) return deepRoot;  // it sat in the search root
  std::string folder = deepRoot;
  if (folder.empty() || folder.back() != '/') folder += '/';
  folder += rel.substr(0, slash);
  return folder;
}

bool FileBrowserModel::searchEverywhere(const std::string& query, const StopAsked stop, void* user) {
  clearSearch();
  if (query.empty()) return false;

  std::string needle = query;
  utf8SearchFold(needle);  // as rebuildMatches() matches

  deepRoot = basepath;
  deepSearch = true;
  deepQuery = query;
  // First, as it is the faster one: what it has found is there when the walk is stopped.
  if (mode == Mode::Books && searchIndex(query, Verify::Yes, stop, user)) {
    deepStopped = true;
    return true;
  }

  // Depth first, one open directory per level, as countBooksBelow walks: what the search holds is
  // bounded by how deep it goes, not by how wide a folder is. A queue of the folders still to visit
  // held a path for every one of them, and above a library of a thousand author folders that queue
  // alone ran the heap out. Explicit levels, not recursion: the reader's task stack is not the
  // place to find out how deep a card goes.
  constexpr int MAX_DEPTH = 8;  // as countBooksBelow and the book index look
  struct Level {
    HalFile dir;
    std::string path;
  };
  std::vector<Level> levels;
  levels.reserve(MAX_DEPTH + 1);  // references into it stay valid while it grows
  {
    auto root = Storage.open(basepath.c_str());
    if (!root || !root.isDirectory()) {
      if (root) root.close();
      deepUnread = true;
      return false;
    }
    root.rewindDirectory();
    levels.push_back(Level{std::move(root), basepath});
  }

  const auto nameBuffer = makeUniqueNoThrow<char[]>(FsHelpers::MAX_FILE_NAME_BYTES);
  if (!nameBuffer) {
    LOG_ERR("FBR", "OOM: name buffer for %s", basepath.c_str());
    deepUnread = true;
    return false;
  }
  char* const name = nameBuffer.get();
  while (!levels.empty() && !deepResults.cut()) {
    if (stop != nullptr && stop(user)) {
      deepStopped = true;
      break;
    }
    Level& level = levels.back();
    auto entry = level.dir.openNextFile();
    if (!entry) {
      deepUnread = deepUnread || level.dir.listingCut();
      level.dir.close();
      levels.pop_back();
      HalSystem::feedWatchdog();
      continue;
    }
    entry.getName(name, FsHelpers::MAX_FILE_NAME_BYTES);
    const bool isDir = entry.isDirectory();
    // "." and ".." always; anything else beginning with a dot only when the browser is
    // showing hidden files, so a search sees exactly what browsing would.
    if (name[0] == '.') {
      const bool dotdot = (name[1] == '\0') || (name[1] == '.' && name[2] == '\0');
      if (dotdot || !SETTINGS.showHiddenFiles) continue;
    }
    std::string child = level.path;
    if (child.empty() || child.back() != '/') child += '/';
    child += name;
    if (isDir) {
      if (!acceptEntry(name, true, entry)) continue;
      if (static_cast<int>(levels.size()) > MAX_DEPTH) {
        deepUnread = true;
        continue;
      }
      entry.rewindDirectory();  // the entry is the folder: see countBooksBelow()
      levels.push_back(Level{std::move(entry), std::move(child)});
      continue;
    }
    if (!acceptEntry(name, false, entry)) continue;
    if (!nameMatches(name, needle)) continue;
    // Stored relative to the root, so the row shows which folder it came from.
    deepResults.add(std::string_view(child).substr(deepRoot.size() + (deepRoot.back() == '/' ? 0 : 1)));
  }
  deepResults.finish();
  return deepStopped;
}

void FileBrowserModel::resultMoved(const std::string& from, const std::string& to) {
  if (!deepSearch || from == to) return;
  const std::string base = withSlash(deepRoot);
  if (!isBelow(from, base)) return;
  const std::string_view was = std::string_view(from).substr(base.size());
  for (FoundPaths* const results : {&titledResults, &deepResults}) {
    const size_t row = results->find(was);
    if (row == results->size()) continue;
    if (isBelow(to, base)) {
      results->replace(row, std::string_view(to).substr(base.size()));
    } else {
      results->erase(row);
    }
    return;
  }
}

void FileBrowserModel::resort() {
  if (fileIndex || listsPaths() || mode == Mode::Authors) return;  // ordered at build time / by the index
  // Whatever happens below renumbers the rows, so the match list is rebuilt at the end.
  // Create index array to preserve metadata array alignment
  std::vector<size_t> indices(files.size());
  for (size_t i = 0; i < files.size(); ++i) indices[i] = i;

  std::sort(indices.begin(), indices.end(), [this](size_t idx_a, size_t idx_b) {
    const std::string& a = files[idx_a];
    const std::string& b = files[idx_b];
    const bool isDir_a = a.back() == '/';
    const bool isDir_b = b.back() == '/';

    // Directories always sort first
    if (isDir_a != isDir_b) return isDir_a;

    // Both are directories or both are files; apply sort mode
    const char* name_a = a.c_str();
    const char* name_b = b.c_str();

    int cmp = 0;  // -1 if a < b, 0 if equal, +1 if a > b

    switch (sortMode) {
      case CrossPointSettings::SORT_BY_NAME:
        cmp = FsHelpers::naturalCompare(name_a, name_b);
        break;

      case CrossPointSettings::SORT_BY_DATE: {
        // Use cached metadata (no file opens)
        uint32_t dt_a = (idx_a < fileDateTimes.size()) ? fileDateTimes[idx_a] : 0;
        uint32_t dt_b = (idx_b < fileDateTimes.size()) ? fileDateTimes[idx_b] : 0;
        if (dt_a < dt_b) {
          cmp = -1;
        } else if (dt_a > dt_b) {
          cmp = 1;
        } else {
          cmp = FsHelpers::naturalCompare(name_a, name_b);  // Tie: use name
        }
        break;
      }

      case CrossPointSettings::SORT_BY_SIZE: {
        // Use cached metadata (no file opens)
        uint32_t size_a = (idx_a < fileSizes.size()) ? fileSizes[idx_a] : 0;
        uint32_t size_b = (idx_b < fileSizes.size()) ? fileSizes[idx_b] : 0;
        if (size_a < size_b) {
          cmp = -1;
        } else if (size_a > size_b) {
          cmp = 1;
        } else {
          cmp = FsHelpers::naturalCompare(name_a, name_b);  // Tie: use name
        }
        break;
      }

      case CrossPointSettings::SORT_BY_TYPE: {
        std::string ext_a = fileExtension(a);
        std::string ext_b = fileExtension(b);
        // Case-insensitive extension comparison
        std::transform(ext_a.begin(), ext_a.end(), ext_a.begin(), ::tolower);
        std::transform(ext_b.begin(), ext_b.end(), ext_b.begin(), ::tolower);
        cmp = FsHelpers::naturalCompare(ext_a.c_str(), ext_b.c_str());
        if (cmp == 0) {
          cmp = FsHelpers::naturalCompare(name_a, name_b);  // Tie: use name
        }
        break;
      }

      default:
        cmp = 0;
    }

    // Apply sort direction
    if (sortDirection == CrossPointSettings::SORT_DESCENDING) {
      cmp = -cmp;
    }

    return cmp < 0;
  });

  // Put the rows in that order in place, one cycle of the permutation at a time (indices[row] is
  // the entry that belongs at row): each name is moved to its row, not copied into a second
  // listing, which held every name twice at once. A row done is marked by indices[row] == row.
  for (size_t start = 0; start < indices.size(); ++start) {
    if (indices[start] == start) continue;
    std::string name = std::move(files[start]);
    const uint32_t size = fileSizes[start];
    const uint32_t dateTime = fileDateTimes[start];
    size_t row = start;
    while (indices[row] != start) {
      const size_t from = indices[row];
      files[row] = std::move(files[from]);
      fileSizes[row] = fileSizes[from];
      fileDateTimes[row] = fileDateTimes[from];
      indices[row] = row;
      row = from;
    }
    files[row] = std::move(name);
    fileSizes[row] = size;
    fileDateTimes[row] = dateTime;
    indices[row] = row;
  }
  rebuildMatches();  // the rows were just renumbered
}

// The recent-books list, newest first, as paths relative to "/" -- the shape a card-wide search's
// results already have, so every row accessor serves both. Streamed: its first window now, the
// rest as the list is scrolled to it (ensureRecentRow).
void FileBrowserModel::loadRecents() {
  clearDeepSearch();
  deepRoot = "/";
  recentCount = RECENT_BOOKS.count();
  ensureRecentRow(0);
}

bool FileBrowserModel::ensureRecentRow(const size_t displayIndex) {
  if (displayIndex >= recentWindowStart && displayIndex < recentWindowStart + recentWindow.size()) return true;
  if (displayIndex >= recentCount) return false;
  const size_t start = displayIndex / kRecentWindow * kRecentWindow;
  uint32_t before = RecentBooksStore::kNewest;
  size_t at = 0;
  if (recentWindow.size() == kRecentWindow && start == recentWindowStart + kRecentWindow) {
    before = recentWindow.back().seq;
    at = start;
  }
  std::vector<RecentBooksStore::Row> rows;
  rows.reserve(kRecentWindow);
  for (;;) {
    rows.clear();
    RECENT_BOOKS.rowsBefore(before, kRecentWindow, rows);
    if (at == start || rows.size() < kRecentWindow) break;
    before = rows.back().seq;
    at += rows.size();
  }
  recentWindow = std::move(rows);
  recentWindowStart = at;
  // A page drops the books gone from the card that it meets: the list may be shorter than it was counted.
  recentCount = RECENT_BOOKS.count();
  return displayIndex >= recentWindowStart && displayIndex < recentWindowStart + recentWindow.size();
}

void FileBrowserModel::clear() {
  releaseRamListing();
  filterQuery.clear();
  matches.clear();
  clearDeepSearch();
  bookIndex.close();
  openAuthorRow = -1;
  std::vector<uint16_t>().swap(authorBooks);
  if (fileIndex) fileIndex->close();
  fileIndex = nullptr;
}

bool FileBrowserModel::isBookName(const char* name) { return isReadableBook(std::string_view{name}); }

void FileBrowserModel::releaseIndex() { bookIndex.close(); }

// The index's newest books, as paths from the root like Recents' rows. A book gone since the index
// was built is left out.
void FileBrowserModel::loadAdded() {
  clearDeepSearch();
  deepRoot = "/";
  if (!bookIndex.isOpen() && !bookIndex.open(library::INDEX_PATH)) return;
  addedBooks.reserve(bookIndex.header().newCount);
  std::string bookPath;
  library::BookRecord record{};
  for (uint16_t rank = 0; rank < bookIndex.header().newCount; ++rank) {
    uint16_t recordIndex = 0;
    if (!bookIndex.newBook(rank, recordIndex) || !bookIndex.book(recordIndex, record) ||
        !bookIndex.blobString(record.pathOff, bookPath)) {
      continue;
    }
    if (bookPath.size() > 1 && bookPath.front() == '/' && Storage.exists(bookPath.c_str()))
      addedBooks.push_back(bookPath.substr(1));
  }
}

// The author list, or -- when an author was open -- that author's books again, found by hash: a
// rebuilt index may have moved its row.
void FileBrowserModel::loadAuthors() {
  clearDeepSearch();
  deepRoot = "/";
  if (!bookIndex.isOpen()) bookIndex.open(library::INDEX_PATH);
  if (openAuthorRow < 0) return;
  closeAuthor();
  openAuthorByHash(openAuthorHash);
}

bool FileBrowserModel::openAuthorByHash(const uint32_t hash) {
  if (mode != Mode::Authors) return false;
  if (openAuthorRow >= 0) closeAuthor();
  library::AuthorRecord author{};
  for (uint16_t row = 0; row < bookIndex.header().authorCount; ++row) {
    if (bookIndex.author(row, author) && author.hash == hash) return openAuthor(row);
  }
  return false;
}

// The opened author's header: the name as the books spell it ("Terry Pratchett").
std::string FileBrowserModel::openAuthorName() {
  if (mode != Mode::Authors || openAuthorRow < 0) return "";
  library::AuthorRecord author{};
  std::string name;
  if (!bookIndex.author(static_cast<uint16_t>(openAuthorRow), author)) return "";
  if (author.hash == library::AUTHOR_PENDING) return tr(STR_NOT_YET_INDEXED);
  if (author.hash == library::AUTHOR_UNKNOWN || !bookIndex.authorName(author, name) || name.empty()) {
    return tr(STR_UNKNOWN_AUTHOR);
  }
  return name;
}

bool FileBrowserModel::openAuthor(const size_t row) {
  library::AuthorRecord author{};
  if (!atAuthorList() || row > UINT16_MAX || !bookIndex.author(static_cast<uint16_t>(row), author)) return false;
  authorBooks.clear();
  authorBooks.reserve(author.count);
  for (uint32_t slot = author.firstBook; slot < uint32_t{author.firstBook} + author.count; ++slot) {
    uint16_t record = 0;
    if (bookIndex.authorBook(slot, record)) authorBooks.push_back(record);
  }
  openAuthorRow = static_cast<int>(row);
  openAuthorHash = author.hash;
  deepRoot = "/";
  orderAuthorBooks();
  return true;
}

size_t FileBrowserModel::closeAuthor() {
  const int row = openAuthorRow;
  openAuthorRow = -1;
  std::vector<uint16_t>().swap(authorBooks);
  return row < 0 ? 0 : static_cast<size_t>(row);
}

bool FileBrowserModel::authorAt(const size_t row, uint16_t& books, uint32_t& hash) {
  library::AuthorRecord author{};
  if (row > UINT16_MAX || !bookIndex.author(static_cast<uint16_t>(row), author)) return false;
  books = author.count;
  hash = author.hash;
  return true;
}

// An author row, marked as a folder: opening it lists the author's books. It shows the filing name
// ("Pratchett, Terry"), which is what the list is sorted by.
std::string FileBrowserModel::authorRowName(const size_t row) {
  library::AuthorRecord author{};
  std::string name;
  std::string filing;
  if (row > UINT16_MAX || !bookIndex.author(static_cast<uint16_t>(row), author)) return "";
  if (author.hash == library::AUTHOR_PENDING) {
    name = tr(STR_NOT_YET_INDEXED);
  } else if (author.hash == library::AUTHOR_UNKNOWN || !bookIndex.authorName(author, name, &filing) || name.empty()) {
    name = tr(STR_UNKNOWN_AUTHOR);
  } else if (!filing.empty()) {
    name = std::move(filing);
  }
  return name + '/';
}

std::string FileBrowserModel::authorBookName(const size_t row) {
  library::BookRecord record{};
  std::string bookPath;
  if (row >= authorBooks.size() || !bookIndex.book(authorBooks[row], record) ||
      !bookIndex.blobString(record.pathOff, bookPath) || bookPath.size() < 2) {
    return "";
  }
  return bookPath.substr(1);
}

// An author's books by series, then series index, then title, as the book lists show them; books in
// no series after the series. Sorted in the lent framebuffer (LibraryOrder), never on the heap. Without
// it, or past MAX_ORDERED books -- the details reads would take seconds -- the index's order stands.
void FileBrowserModel::orderAuthorBooks() {
  constexpr size_t MAX_ORDERED = 200;
  if (authorBooks.size() < 2 || authorBooks.size() > MAX_ORDERED || scratchSource == nullptr) return;
  BuildArena* scratch = scratchSource(scratchUser);
  if (scratch == nullptr) return;
  LibraryOrder::sortBySeries(authorBooks.data(), authorBooks.size(), *scratch, &FileBrowserModel::bookKey, this);
}

// What one of the open author's books sorts by: its details, and its filename when it has no title.
bool FileBrowserModel::bookKey(void* self, const uint16_t record, LibraryOrder::BookKey& key) {
  auto& model = *static_cast<FileBrowserModel*>(self);
  library::BookRecord book{};
  std::string bookPath;
  if (!model.bookIndex.book(record, book) || !model.bookIndex.blobString(book.pathOff, bookPath)) return false;
  BookDetails details;
  if (BookDetailsLookup::cached(bookPath, 0, details)) {
    key.series = std::move(details.series);
    key.seriesIndex = std::move(details.seriesIndex);
    key.title = std::move(details.title);
  }
  if (key.title.empty()) key.title = bookPath.substr(bookPath.rfind('/') + 1);
  return true;
}
