#include "BookRelocation.h"

#include <BookCache.h>
#include <Epub.h>
#include <FolderWalk.h>
#include <FsHelpers.h>
#include <HalStorage.h>
#include <KOReaderDocumentId.h>
#include <Logging.h>
#include <ProtectedPaths.h>
#include <SidecarFiles.h>
#include <Txt.h>
#include <Xtc.h>
#include <ZipFile.h>

#include "CrossPointState.h"
#include "GlobalBookmarkIndex.h"
#include "ReadingStats.h"
#include "RecentBooksStore.h"

namespace BookRelocation {
namespace {

constexpr char CACHE_ROOT[] = "/.crosspoint";

// "epub", "xtc" or "txt": a cache made by one reader is no use to another.
std::string cacheKind(const std::string& cacheDir) {
  const size_t slash = cacheDir.rfind('/');
  const size_t underscore = cacheDir.rfind('_');
  if (slash == std::string::npos || underscore == std::string::npos || underscore < slash) return {};
  return cacheDir.substr(slash + 1, underscore - slash - 1);
}

// A .txt and a .md share a kind of folder, but one is cut into chapters differently from the other, so a place in the
// one means nothing in the other: the new one starts afresh, the reading history goes along.
bool becomesAnotherText(const std::string& oldPath, const std::string& newPath) {
  return Epub::formatOf(oldPath) != Epub::formatOf(newPath);
}

// The reader's own files stay under the name that is gone, for the book to come back to: a sync tool or its owner may
// have set it aside. What was made from the book goes: another copy of it may come back. (Owner's decision 2026-12-26.)
void keepReadingStateOnly(const std::string& cacheDir) {
  if (!BookCache::clear(cacheDir, BookCache::Keep::ReadingState)) {
    LOG_ERR("BKR", "Could not clear %s", cacheDir.c_str());
  }
}

// A folder is not there only where the card says so. Taken for gone after a lookup that failed, the book's place and
// bookmarks were left behind: the move is tried then, and finds out itself.
bool mayBeThere(const std::string& cacheDir) { return Storage.lookUp(cacheDir.c_str()) != HalStorage::Found::No; }

// Whether the book was ever opened. Its folder alone does not say so: the library makes one for each book it lists. A
// folder the card does not show whole counts as holding something, since what is taken for a book never opened goes.
bool holdsReadingState(const std::string& cacheDir) {
  HalFile dir = Storage.open(cacheDir.c_str());
  if (!dir || !dir.isDirectory()) return mayBeThere(cacheDir);
  char name[128];
  for (HalFile entry = dir.openNextFile(); entry; entry = dir.openNextFile()) {
    entry.getName(name, sizeof(name));
    if (BookCache::isReadingState(name)) return true;
  }
  return dir.listingCut();
}

// One move at a time: the reader that has the book open closes it right after the move.
std::string pendingOldPath;
std::string pendingNewPath;

}  // namespace

std::string cacheDirFor(const std::string& path) {
  if (FsHelpers::hasEpubExtension(path)) return Epub(path, CACHE_ROOT).getCachePath();
  if (FsHelpers::hasXtcExtension(path)) return Xtc(path, CACHE_ROOT).getCachePath();
  if (FsHelpers::hasTextBookExtension(path)) {
    return Txt(path, CACHE_ROOT).getCachePath();
  }
  return {};
}

void bookMoved(const std::string& oldPath, const std::string& newPath) {
  // A protected book's protection holds the manifest in its cache open, and the cache moves.
  ZipFile::unprotect(oldPath);
  const std::string oldCache = cacheDirFor(oldPath);
  if (oldCache.empty()) return;
  const std::string newCache = cacheDirFor(newPath);

  if (newCache.empty() || cacheKind(newCache) != cacheKind(oldCache)) {
    // A new extension makes it another kind of book, or none: nothing cached carries over. The recent list and the
    // Bookmarks list pass over a book that is not there, so its rows can stay too.
    keepReadingStateOnly(oldCache);
    LOG_DBG("BKR", "%s became another kind of file; its place stays under the old name", oldPath.c_str());
    return;
  }

  // A protected book opens only with its key beside it. The device's own moves take every sidecar along before they get
  // here; the web File Manager, WebDAV and the serial transfer move the book alone, and it reported "no key".
  if (!SidecarFiles::moveProtection(oldPath, newPath)) {
    LOG_ERR("BKR", "The key or licence of %s did not follow it to %s", oldPath.c_str(), newPath.c_str());
  }

  if (becomesAnotherText(oldPath, newPath)) {
    GLOBAL_BOOKMARKS.removeBySourcePath(oldPath);
    keepReadingStateOnly(oldCache);
    keepReadingStateOnly(newCache);  // a place from when it had this name before
  } else {
    // What sits under the new path's key is from a book that is no longer there. One that was opened brings its own
    // place. For one that never was, the place that waits there stays: mostly it is a newer copy of the same book.
    const bool opened = holdsReadingState(oldCache);
    if (opened) {
      if (mayBeThere(newCache)) Storage.removeDir(newCache.c_str());
      GLOBAL_BOOKMARKS.removeBySourcePath(newPath);
    } else {
      keepReadingStateOnly(newCache);
    }
    if (!opened && mayBeThere(newCache)) {
      if (mayBeThere(oldCache)) Storage.removeDir(oldCache.c_str());
    } else if (mayBeThere(oldCache) && !Storage.rename(oldCache.c_str(), newCache.c_str())) {
      LOG_ERR("BKR", "Could not move %s to %s; %s starts afresh", oldCache.c_str(), newCache.c_str(), newPath.c_str());
    }
  }

  RECENT_BOOKS.relocate(oldPath, newPath, oldCache, newCache);
  GLOBAL_BOOKMARKS.relocate(oldPath, newPath, newCache);
  if (APP_STATE.openEpubPath == oldPath) {
    APP_STATE.openEpubPath = newPath;
    APP_STATE.saveToFile();
  }

  const std::string oldDocId = KOReaderDocumentId::calculateFromFilename(oldPath);
  const std::string newDocId = KOReaderDocumentId::calculateFromFilename(newPath);
  if (oldDocId != newDocId) {
    // NotFound is the common case: a book never read for long enough has no history.
    const auto result = READING_STATS.renameBook(oldDocId, newDocId);
    if (result == ReadingStatsStore::WriteResult::Failed || result == ReadingStatsStore::WriteResult::NoMemory) {
      LOG_ERR("BKR", "Reading stats for %s not carried over to %s", oldPath.c_str(), newPath.c_str());
    }
  }
  LOG_DBG("BKR", "Moved %s -> %s", oldPath.c_str(), newPath.c_str());
}

void folderMoved(const std::string& oldDir, const std::string& newDir) {
  // Not a queue of the folders still to visit: that held every folder of a level at once, so a
  // library of thousands of folders could take the heap. FolderWalk holds one position per level
  // and still reaches every book. bookMoved() writes only under /.crosspoint, never in the tree
  // being walked, as the walk needs: the key and licence it would carry moved with the folder, so
  // there is nothing at their old paths to rename.
  struct Move {
    const std::string& oldDir;
    const std::string& newDir;
  };
  Move move{oldDir, newDir};
  const auto relocate = [](const std::string& path, void* ctx) {
    const size_t slash = path.rfind('/');
    const std::string_view base =
        slash == std::string::npos ? std::string_view(path) : std::string_view(path).substr(slash + 1);
    if (ProtectedPaths::isMacOsMetadata(base)) return true;
    const auto& m = *static_cast<const Move*>(ctx);
    bookMoved(m.oldDir + path.substr(m.newDir.size()), path);
    return true;
  };
  if (!FolderWalk::eachFile(newDir, relocate, &move)) {
    LOG_ERR("BKR", "Not every book under %s was seen; one that was not keeps no state", newDir.c_str());
  }
}

void moved(const std::string& oldPath, const std::string& newPath) {
  FsFile target = Storage.open(newPath.c_str());
  const bool isDir = target && target.isDirectory();
  if (target) target.close();
  if (isDir) {
    folderMoved(oldPath, newPath);
  } else {
    bookMoved(oldPath, newPath);
  }
}

void bookMovedWhileOpen(const std::string& oldPath, const std::string& newPath) {
  // A move still held would be lost by overwriting it; carry it over now instead.
  bookClosed();
  pendingOldPath = oldPath;
  pendingNewPath = newPath;
}

void bookClosed() {
  if (pendingOldPath.empty()) return;
  const std::string oldPath = std::move(pendingOldPath);
  const std::string newPath = std::move(pendingNewPath);
  pendingOldPath.clear();
  pendingNewPath.clear();
  bookMoved(oldPath, newPath);
}

}  // namespace BookRelocation
