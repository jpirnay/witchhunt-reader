#include "BookRelocation.h"

#include <Epub.h>
#include <FolderWalk.h>
#include <FsHelpers.h>
#include <HalStorage.h>
#include <KOReaderDocumentId.h>
#include <Logging.h>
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
// one means nothing in the other: the cache and the bookmarks go, the reading history stays.
bool becomesAnotherText(const std::string& oldPath, const std::string& newPath) {
  return Epub::formatOf(oldPath) != Epub::formatOf(newPath);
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
    // A new extension makes it another kind of book: nothing cached carries over.
    if (Storage.exists(oldCache.c_str())) Storage.removeDir(oldCache.c_str());
    RECENT_BOOKS.removeBook(oldPath);
    GLOBAL_BOOKMARKS.removeBySourcePath(oldPath);
    LOG_DBG("BKR", "%s became another kind of file; its cache is dropped", oldPath.c_str());
    return;
  }

  // A protected book opens only with its key beside it. The device's own moves take every sidecar along before they get
  // here; the web File Manager, WebDAV and the serial transfer move the book alone, and it reported "no key".
  if (!SidecarFiles::moveProtection(oldPath, newPath)) {
    LOG_ERR("BKR", "The key or licence of %s did not follow it to %s", oldPath.c_str(), newPath.c_str());
  }

  const bool cacheIsOfNoUse = becomesAnotherText(oldPath, newPath);
  if (cacheIsOfNoUse) GLOBAL_BOOKMARKS.removeBySourcePath(oldPath);
  // A folder is not there only where the card says so. Left behind for a lookup that failed, the book's place and
  // bookmarks were lost with it: the move is tried, and finds out itself.
  if (Storage.lookUp(oldCache.c_str()) != HalStorage::Found::No) {
    // Whatever sits under the new path's key belonged to a book deleted from that path, or replaced there by this one.
    if (Storage.lookUp(newCache.c_str()) != HalStorage::Found::No) Storage.removeDir(newCache.c_str());
    if (cacheIsOfNoUse) {
      Storage.removeDir(oldCache.c_str());
    } else if (!Storage.rename(oldCache.c_str(), newCache.c_str())) {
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
